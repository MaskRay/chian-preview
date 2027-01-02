//===- Emit.cpp - From allocated MIR to code ------------------------------===//
// The frame, from the higher addresses down:
//   arguments, saved registers, objects, arguments of calls
// Only the blocks that one block, which saves the registers, dominates have it.
#include "Machine/Emit.h"
#include "CodeGen/ABI.h"

namespace lamvil::mir {
//===----------------------------------------------------------------------===//
// Frame
//===----------------------------------------------------------------------===//

void Emitter::findFrameUses() {
  uses_frame.assign(f.getNumBlockNumbers(), false), uses_objects.assign(f.getNumBlockNumbers(), false);
  has_live_out_flags.assign(f.getNumBlockNumbers(), false);
  objects.assign(f.num_stack_objects, nullptr), object_uses.assign(f.num_stack_objects, 0);
  RegUnits used;
  for (Block *b : f.blocks) {
    double weight = cfg.frequencies.get(*b);
    for (Operation *op : b->operations) {
      for (const Value *v : op->results)
        if (v->type.isRegister())
          used_registers.set(v->type.reg);
      for (const Operand *o : op->operands)
        if (const Value *v = o->get(); v->type.isRegister())
          used_registers.set(v->type.reg);
      if (!op->hasTrait(Trait::Call) || !isCall(*op))
        used_registers |= getClobberMask(*op);
      for (Value *v : op->results)
        if (v->type.isRegister() && traits.callee_saved.test(v->type.reg))
          used |= getUnits(v->type.reg), uses_frame[b->number] = true;
      for (Operand *o : op->operands)
        if (Value *v = o->get(); v->type.isRegister()) {
          uses_frame[b->number] = uses_frame[b->number] || traits.callee_saved.test(v->type.reg);
          // Flags are only live into blocks with a single predecessor.
          if (v->type.reg == traits.flags)
            for (const Block *p = b; p != v->getBlock();) {
              p = p->ins[0]->source;
              flags_live_across_blocks = has_live_out_flags[p->number] = true;
            }
        }
      if (op->hasTrait(Trait::Call)) {
        // Inline assembly and calls of preserve_none also change callee-saved registers.
        const RegUnits saved = getClobberMask(*op) & traits.callee_saved;
        used |= saved;
        const bool needs_alignment = isCall(*op);
        has_calls |= needs_alignment, may_push = true;
        uses_frame[b->number] = uses_frame[b->number] || needs_alignment || saved.any();
      }
      const OperandSpec *spec = op->name->findSpec(OperandSpec::Address);
      if (!spec)
        continue;
      StackObject *object = op->props[spec->field].address.address.object;
      if (!object || object->has_incoming_offset)
        continue;
      if (object->has_outgoing_offset) {
        outgoing_size = std::max<uint32_t>(outgoing_size, alignTo(object->size, 16));
        continue;
      }
      uses_objects[b->number] = true;
      objects[object->id] = object;
      object_uses[object->id] += weight;
    }
  }
  has_frame_pointer = f.hasProperty(FunctionProperty::FramePointer);
  above = chooseSaved(used);
}

// The most used ones for their size get the shortest addresses.
void Emitter::placeObjects() {
  Vec<StackObject *> sorted;
  for (StackObject *x : objects)
    if (x)
      sorted.push(f.alloc.temp, x);
  std::stable_sort(sorted.begin(), sorted.end(), [&](StackObject *a, StackObject *b) {
    if (a->rank != b->rank)
      return a->rank < b->rank;
    return object_uses[a->id] * std::max<uint64_t>(b->size, 1) > object_uses[b->id] * std::max<uint64_t>(a->size, 1);
  });
  object_offsets.assign(objects.size(), 0);
  // What aligning an object left free.
  SmallVector<std::pair<uint64_t, uint64_t>, 8> gaps;
  uint64_t end = 0;
  for (StackObject *x : sorted) {
    frame_align = std::max<uint32_t>(frame_align, x->alignment);
    auto fits = [&](const std::pair<uint64_t, uint64_t> &gap) {
      return alignTo(gap.first, x->alignment) + x->size <= gap.second;
    };
    if (auto gap = std::find_if(gaps.begin(), gaps.end(), fits); gap != gaps.end() && !x->rank) {
      uint64_t begin = alignTo(gap->first, x->alignment);
      object_offsets[x->id] = begin;
      gap->first = begin + x->size;
      continue;
    }
    uint64_t begin = alignTo(end, x->alignment);
    if (begin != end)
      gaps.push_back({end, begin});
    object_offsets[x->id] = begin;
    end = begin + x->size;
    if (end > INT32_MAX / 2) {
      failure = "size of the frame";
      return;
    }
  }
  // An empty object has no uses: it is there for the alignment of arguments on the stack.
  for (const auto &x : in.frame)
    if (!x.size)
      frame_align = std::max(frame_align, 1u << x.align);
  const uint32_t entry_align = in.module->stack_align;
  if (has_calls)
    frame_align = std::max(frame_align, entry_align);
  if (in.has_dynamic_stack)
    outgoing_size = 0;
  if (frame_align > entry_align)
    outgoing_size = alignTo(outgoing_size, frame_align);
  const uint32_t total = end + outgoing_size;
  frame_size = alignTo(above + total, std::min(frame_align, entry_align)) - above;
  if (frame_align > entry_align)
    frame_size = alignTo(frame_size, frame_align);
}

// Where all blocks that need the frame are below, and outside of loops.
void Emitter::findSaveBlock() {
  has_red_zone = !may_push && !has_frame_pointer && !outgoing_size && frame_size <= 128 && !info.no_red_zone;
  if (has_red_zone && !saves_registers)
    return;
  const DomTree &tree = cfg.dominators;
  for (Block *b : f.blocks) {
    if (!uses_frame[b->number] && !uses_objects[b->number])
      continue;
    if (!tree.getNode(b))
      continue;
    save_block = !save_block ? b : tree.findNearestCommonDominator(save_block, b);
  }
  // Probing the stack changes the flags and a register.
  if (has_frame_pointer || (in.module->probes_stack && frame_size + outgoing_size >= 4096))
    save_block = &f.getEntry();
  if (!save_block)
    return;
  for (const Loop *l = cfg.loops.getLoopFor(*save_block); l && l->depth; l = cfg.loops.getLoopFor(*save_block))
    save_block = tree.getNode(l->getHeader())->getIDom()->getBlock();
}

// Whether the code of `b`, which has the frame, ends without it.
bool Emitter::leavesFrame(const Block &b) const {
  if (b.operations.back()->name->shape == ControlFlow::Exit)
    return true;
  return b.outs.size() == 1 && !hasFrame(*b.outs[0]->dest);
}

// With allocas, the arguments of each call are made room for on their own:
// what the last call of `b`, which ends it, has.
uint32_t Emitter::outgoingSize(const Block &b) const {
  uint32_t size = 0;
  for (Operation *op : b.operations) {
    if (op->hasTrait(Trait::Call) && !op->hasTrait(Trait::Terminator))
      size = 0;
    if (const OperandSpec *spec = op->name->findSpec(OperandSpec::Address))
      if (StackObject *x = op->props[spec->field].address.address.object; x && x->has_outgoing_offset)
        size = alignTo(x->size, 16);
  }
  return size;
}

uint32_t Emitter::tableSymbol(const Block &b) {
  uint32_t &table = table_of[b.number];
  if (table == ~0u) {
    table = tables.push(&b);
  }
  return first_table_symbol + table;
}

void Emitter::makeOutgoing(const Operation &op) {
  if (!in.has_dynamic_stack || outgoing)
    return;
  if (const OperandSpec *spec = op.name->findSpec(OperandSpec::Address))
    if (const StackObject *x = op.props[spec->field].address.address.object; x && x->has_outgoing_offset)
      moveStackPointer(-int64_t(outgoing = alignTo(x->size, 16)));
}

//===----------------------------------------------------------------------===//
// Blocks
//===----------------------------------------------------------------------===//

// Blocks without code but for a jump.
void Emitter::findForwards() {
  forwards.assign(f.getNumBlockNumbers(), nullptr);
  for (Block *b : f.blocks)
    forwards[b->number] = b;
  auto is_empty = [&](Block &b) {
    return &b != &f.getEntry() && &b != save_block && b.outs.size() == 1 && !outgoing_before[b.number] &&
           b.operations.back()->name->shape == ControlFlow::Jump &&
           std::all_of(
               b.operations.begin(), b.operations.end() - 1,
               [](Operation *op) { return op->name->opcode == MOpcode::NONE || op->hasTrait(Trait::NoCode); }) &&
           (!hasFrame(b) || !leavesFrame(b));
  };
  for (Block *b : f.blocks) {
    Block *to = b;
    // A loop of empty blocks keeps one.
    for (size_t i = 0; i != f.blocks.size() && !to->outs.empty() && is_empty(*to); ++i)
      to = forwards[to->outs[0]->dest->number];
    if (to != b && (to->outs.empty() || !is_empty(*to)))
      forwards[b->number] = to;
  }
}

// The number in out.pads of the landing pad `pad`, which begins where a jump
// to it leads.
uint32_t Emitter::padFor(const Block &pad) {
  auto &pads = pads_at[forwards[pad.number]->number];
  for (auto [number, n] : pads)
    if (number == pad.props.pad_number)
      return n;
  pads.push_back({pad.props.pad_number, out.pads.size()});
  out.pads.push(in.pads[pad.props.pad_number]);
  return out.pads.size() - 1;
}

void Emitter::branchTo(uint8_t condition, uint32_t label) {
  branches.push({.offset = buffer.offset(), .condition = condition, .to = label});
  buffer.code.push(0);
}

bool Emitter::onlyReturns(const Block &b) const {
  return !hasFrame(b) && !outgoing_before[b.number] && b.operations.back()->name->opcode == MOpcode::RET &&
         std::all_of(b.operations.begin(), b.operations.end() - 1,
                     [](Operation *op) { return op->name->opcode == MOpcode::NONE || op->hasTrait(Trait::NoCode); });
}

// Whether nothing leads to `b`, the next block to write: it only returns, and the jumps to it are returns themselves.
bool Emitter::isUnreached(const Block &b, ArrayRef<Block *> behind) const {
  if (falls_through || !onlyReturns(b) || !pads_at[b.number].empty())
    return false;
  // A block with a frame returns behind its own epilogue.
  auto leads_here = [&](const Block *from) {
    return !hasFrame(*from) && any_of(from->outs, [&](const BlockEdge *e) { return forwards[e->dest->number] == &b; });
  };
  return none_of(branches, [&](const Branch &x) { return !x.alignment && x.to == b.number; }) &&
         none_of(asm_labels, [&](const AsmLabel &x) { return x.to == b.number; }) && none_of(tables, leads_here) &&
         none_of(behind, leads_here);
}

void Emitter::findSharedEpilogues() {
  epilogue_owner.assign(f.getNumBlockNumbers(), nullptr);
  if (!save_block)
    return;
  for (size_t i = 0; i != layout.order.size(); ++i) {
    const Block *b = layout.order[i];
    if (!hasFrame(*b) || !leavesFrame(*b) || b->operations.back()->name->shape != ControlFlow::Jump)
      continue;
    const Block *to = forwards[b->outs[0]->dest->number];
    const Block *&owner = epilogue_owner[to->number];
    if (!owner || (i + 1 != layout.order.size() && layout.order[i + 1] == to))
      owner = b;
  }
}

void Emitter::emitTerminator(Block &b, Block *next) {
  Operation &op = *b.operations.back();
  auto dest = [&](unsigned n) -> Block & { return *forwards[b.outs[n]->dest->number]; };
  if (in_frame && leavesFrame(b)) {
    bool is_jump = op.name->shape == ControlFlow::Jump;
    if (is_jump) {
      Block &to = dest(0);
      if (epilogue_owner[to.number] == &b) {
        values.label(epilogueLabel(to), buffer.offset());
        place(epilogueLabel(to));
      } else if (!onlyReturns(to) || cfg.frequencies.get(b) < cfg.frequencies.get(f.getEntry()) / 4) {
        values.jump(epilogueLabel(to), buffer.offset());
        return branchTo(always, epilogueLabel(to));
      }
    }
    values.leaveFrame(buffer.offset());
    emitEpilogue(op.name->opcode == MOpcode::RET || (is_jump && onlyReturns(dest(0))));
  }
  switch (op.name->shape) {
  case ControlFlow::Jump:
    if (op.loc)
      loc = op.loc, event(CodeEvent::Loc, loc);
    return jump(dest(0), next);
  case ControlFlow::Conditional:
    if (&dest(0) == &dest(1))
      return jump(dest(0), next);
    setLoc(op);
    return emitConditional(op, dest(0), dest(1), next);
  case ControlFlow::Exit:
    setLoc(op);
    in_frame = false;
    emitExit(op);
    if (op.name->opcode != MOpcode::RET)
      values.call(op, buffer.offset());
    return;
  case ControlFlow::Invoke:
    emit(op);
    values.jump(b.outs[1]->dest->number, buffer.offset());
    values.after(op, buffer.offset());
    return jump(dest(0), next);
  default:
    return emit(op);
  }
}

void Emitter::emitBlock(Block &b, Block *next, uint8_t alignment) {
  if (alignment != 1) {
    branches.push({.offset = buffer.offset(), .alignment = alignment});
    buffer.code.push(0);
    out.align = std::max<uint32_t>(out.align, alignment);
  }
  place(b.number);
  values.begin(b, buffer.offset());
  // The operation in front of the first one is not that of the block laid out in front.
  if (loc && &b != &f.getEntry())
    if (const auto it = find_if(b.operations, [](const Operation *op) { return op->loc != 0; });
        it != b.operations.end())
      setLoc(**it);
  for (auto it = std::ranges::lower_bound(inlined_call_entries, InlinedCallEntry{b.number, 0});
       it != inlined_call_entries.end() && it->block == b.number; ++it)
    event(CodeEvent::InlinedCallEntry, it->call);
  const size_t first_branch = branches.size(), first_unit = units.size();
  current = &b;
  for (auto [number, n] : pads_at[b.number])
    event(CodeEvent::LandingPad, n);
  in_frame = hasFrame(b);
  setCFA(in_frame && &b != save_block);
  if (&b == &f.getEntry() ? !info.is_only_called && !info.no_cf_check : !pads_at[b.number].empty())
    markJumpTarget();
  if (&b == &f.getEntry())
    emitEntry();
  if (&b == save_block)
    emitPrologue();
  if (uint32_t size = outgoing_before[b.number])
    moveStackPointer(size);
  outgoing = 0;
  prepareBlock(b);
  for (next_op = 1; next_op != b.operations.size(); ++next_op) {
    units.push(buffer.offset());
    const size_t first = next_op - 1;
    values.before(*b.operations[first], buffer.offset());
    emitNext(*b.operations[first], *b.operations[next_op]);
    values.after(*b.operations[first], buffer.offset());
    if (next_op - 1 != first)
      values.before(*b.operations[next_op - 1], buffer.offset()),
          values.after(*b.operations[next_op - 1], buffer.offset());
  }
  units.push(buffer.offset());
  values.before(*b.operations.back(), buffer.offset());
  emitTerminator(b, next);
  values.end(b, buffer.offset());
  addTail(b, next, first_branch, first_unit);
}

//===----------------------------------------------------------------------===//
// Blocks that end alike
//===----------------------------------------------------------------------===//

// `first_branch`, `first_unit`: those of the block, whose code was just written.
void Emitter::addTail(const Block &b, const Block *next, size_t first_branch, size_t first_unit) {
  const bool was_reached = falls_through;
  const bool is_jump = !branches.empty() && branches.back().condition == always && !branches.back().may_be_patched &&
                       branches.back().offset + 1 == buffer.offset();
  falls_through = !is_jump && std::any_of(b.outs.begin(), b.outs.end(),
                                          [&](const BlockEdge *out) { return forwards[out->dest->number] == next; });
  const ControlFlow shape = b.operations.back()->name->shape;
  if ((shape != ControlFlow::Jump && shape != ControlFlow::Invoke) || branches.size() - first_branch != is_jump ||
      (!is_jump && !falls_through))
    return;
  // Others jump to the epilogue of this one.
  if (labels.back() != b.number)
    return;
  const uint32_t end = buffer.offset() - is_jump;
  // Operations without code.
  units.shrink(std::unique(units.begin() + first_unit, units.end()) - units.begin());
  if (units.back() == end)
    units.pop();
  if (units.size() == first_unit) {
    if (is_jump && begins[b.number] == end && pads_at[b.number].empty())
      jump_blocks.push({.label = b.number, .branch = uint32_t(first_branch), .was_reached = was_reached});
    return;
  }
  tails.push({.block = &b,
              .to = is_jump ? branches.back().to : next->number,
              .first_unit = uint32_t(first_unit),
              .end_unit = uint32_t(units.size()),
              .end = end,
              .branch = is_jump ? uint32_t(first_branch) : ~0u,
              .is_movable = units[first_unit] == begins[b.number] && pads_at[b.number].empty(),
              .was_reached = was_reached,
              .is_cold = cfg.frequencies.get(b) <= cfg.frequencies.get(f.getEntry())});
}

// The first item of `items` at `offset` or behind.
template <class T> static const T *firstAt(const OwnedVec<T> &items, uint32_t offset) {
  return std::lower_bound(items.begin(), items.end(), offset,
                          [](const T &x, uint32_t offset) { return x.offset < offset; });
}

uint64_t Emitter::hashUnit(uint32_t begin, uint32_t end) const {
  uint64_t h = end - begin;
  auto add = [&](uint64_t x) { h = (h ^ x) * 0x9e3779b97f4a7c15, h ^= h >> 32; };
  for (uint32_t i = begin; i != end; ++i)
    add(buffer.code[i]);
  for (const Fixup *x = firstAt(buffer.fixups, begin); x != buffer.fixups.end() && x->offset < end; ++x)
    add(x->symbol), add(x->addend);
  return h;
}

// Whether the code at `a` and `b` does the same, also when it unwinds. Where one of them `starts_block`, the state of
// the frame may be set again there, for the block in front.
bool Emitter::isSameUnit(uint32_t a, uint32_t b, uint32_t size, bool starts_block) const {
  if (memcmp(&buffer.code[a], &buffer.code[b], size))
    return false;
  // Other sections can refer to the labels of inline assembly.
  const OwnedVec<uint32_t> &l = buffer.extras.labels;
  for (const uint32_t begin : {a, b})
    if (const uint32_t *x = std::lower_bound(l.begin(), l.end(), begin); x != l.end() && *x <= begin + size)
      return false;
  const Fixup *x = firstAt(buffer.fixups, a), *y = firstAt(buffer.fixups, b);
  for (;; ++x, ++y) {
    const bool is_end = x == buffer.fixups.end() || x->offset >= a + size;
    if (is_end != (y == buffer.fixups.end() || y->offset >= b + size))
      return false;
    if (is_end)
      break;
    if (x->offset - a != y->offset - b || x->symbol != y->symbol || x->addend != y->addend || x->type != y->type)
      return false;
  }
  const CodeEvent *p = firstAt(out.events, a), *q = firstAt(out.events, b);
  // Where a call ends follows from where it begins.
  auto skip_others = [&](const CodeEvent *&e, uint32_t begin) {
    while (e != out.events.end() &&
           (e->kind == CodeEvent::Loc || e->kind == CodeEvent::InlinedCallEntry || e->kind == CodeEvent::InvokeEnd ||
            (starts_block && e->offset == begin && e->kind >= CodeEvent::DefCfa && e->kind <= CodeEvent::Offset)))
      ++e;
  };
  for (;; ++p, ++q) {
    skip_others(p, a), skip_others(q, b);
    const bool is_end = p == out.events.end() || p->offset >= a + size;
    if (is_end != (q == out.events.end() || q->offset >= b + size))
      return false;
    if (is_end)
      return true;
    if (p->offset - a != q->offset - b || p->kind != q->kind || p->reg != q->reg || p->value != q->value)
      return false;
  }
}

// Of the blocks that end with the same code and go to the same place, one keeps
// it, and the others jump into it. Where that one falls through to the place,
// they execute no jump more.
void Emitter::mergeTails() {
  constexpr uint32_t min_shared = 3, max_units = 64;
  Temp &temp = f.alloc.temp;
  Vec<uint8_t> num_tails(temp, begins.size(), 0);
  for (const Tail &t : tails)
    num_tails[t.to] += num_tails[t.to] != 2;
  tails.shrink(std::remove_if(tails.begin(), tails.end(), [&](const Tail &t) { return num_tails[t.to] == 1; }) -
               tails.begin());
  if (tails.empty())
    return;
  auto end_of = [&](const Tail &t, uint32_t i) { return i + 1 == t.end_unit ? t.end : units[i + 1]; };
  // Equal units have equal numbers. The hashes themselves depend on the numbers of symbols, and the order of the tails
  // must not.
  DenseMap<uint64_t, uint32_t> number_of;
  Vec<uint32_t> numbers;
  for (Tail &t : tails) {
    t.first_number = numbers.size(), t.num_numbers = std::min(t.end_unit - t.first_unit, max_units);
    for (uint32_t i = t.end_unit; i-- != t.end_unit - t.num_numbers;)
      numbers.push(temp, number_of.try_emplace(hashUnit(units[i], end_of(t, i)), number_of.size()).first->second);
  }
  // Ends that are alike become neighbours, behind the one that falls through.
  auto numbers_of = [&](const Tail &t) { return numbers.slice(t.first_number, t.num_numbers); };
  std::sort(tails.begin(), tails.end(), [&](const Tail &a, const Tail &b) {
    if (a.to != b.to || (a.branch == ~0u) != (b.branch == ~0u))
      return a.to != b.to ? a.to < b.to : a.branch == ~0u;
    const auto x = numbers_of(a), y = numbers_of(b);
    const auto order = std::lexicographical_compare_three_way(x.begin(), x.end(), y.begin(), y.end());
    return order != 0 ? order < 0 : a.end < b.end;
  });
  auto common = [&](const Tail &a, const Tail &b) {
    uint32_t n = 0;
    for (; n != a.num_numbers && n != b.num_numbers && numbers[a.first_number + n] == numbers[b.first_number + n];
         ++n) {
      const uint32_t x = a.end_unit - 1 - n, y = b.end_unit - 1 - n;
      const uint32_t size = end_of(a, x) - units[x];
      if (size != end_of(b, y) - units[y] ||
          !isSameUnit(units[x], units[y], size, x == a.first_unit || y == b.first_unit))
        break;
    }
    return n;
  };
  const Tail *fallthrough = nullptr, *last = nullptr;
  bool is_changed = false;
  for (Tail &t : tails) {
    if (!last || last->to != t.to)
      fallthrough = last = nullptr;
    if (t.branch == ~0u) {
      fallthrough = last = &t;
      continue;
    }
    if (fallthrough)
      if (uint32_t n = common(*fallthrough, t))
        t.host = fallthrough, t.num_shared = n;
    if (last && last != fallthrough) {
      const uint32_t n = common(*last, t);
      // Jumps to a block that is the same as another go there: that costs nothing.
      const bool is_free = t.is_movable && !t.was_reached && n == t.end_unit - t.first_unit;
      const Tail *host = last;
      // The one that has this part.
      while (host->host && n <= host->num_shared)
        host = host->host;
      if (n >= t.num_shared + (is_free ? 1 : min_shared) && (is_free || t.is_cold))
        t.host = host, t.num_shared = n;
    }
    is_changed |= t.host != nullptr;
    last = &t;
  }
  if (!is_changed)
    return;

  for (const Tail &t : tails) {
    if (!t.host)
      continue;
    const uint32_t to = begins.size();
    begins.push(units[t.host->end_unit - t.num_shared]);
    labels.push(to);
    Branch &b = branches[t.branch];
    b.to = to;
    b.offset = units[t.end_unit - t.num_shared];
    b.num_replaced = t.end - b.offset;
    if (t.is_movable && t.num_shared == t.end_unit - t.first_unit)
      jump_blocks.push({.label = t.block->number, .branch = t.branch, .was_reached = t.was_reached});
  }

  if (loc)
    mergeTailLocs();
  // What the code behind relies on stays: the location and the frame.
  uint32_t num_fixups = 0, num_events = 0, i = 0;
  size_t next = 0;
  auto replacing = [&](uint32_t offset, uint32_t last) -> const Branch * {
    while (next != branches.size() && branches[next].offset + branches[next].num_replaced < offset + last)
      ++next;
    return next != branches.size() && branches[next].num_replaced && branches[next].offset <= offset ? &branches[next]
                                                                                                     : nullptr;
  };
  for (i = 0; i != buffer.fixups.size(); ++i)
    if (!replacing(buffer.fixups[i].offset, 1))
      buffer.fixups[num_fixups++] = buffer.fixups[i];
  buffer.fixups.shrink(num_fixups);
  next = 0;
  for (i = 0; i != out.events.size(); ++i) {
    CodeEvent x = out.events[i];
    if (const Branch *b = replacing(x.offset, 0)) {
      // The end of a call at the beginning is that of one in front.
      if (x.kind == CodeEvent::Throw || x.kind == CodeEvent::Invoke ||
          (x.kind == CodeEvent::InvokeEnd && x.offset != b->offset))
        continue;
      if (x.offset != b->offset)
        x.offset = b->offset + b->num_replaced + 1;
    }
    out.events[num_events++] = x;
  }
  out.events.shrink(num_events);
}

// Adds an OtherLoc to the code that mergeTails() shares between tails of different locations.
void Emitter::mergeTailLocs() {
  auto loc_at = [&](uint32_t offset) {
    for (const CodeEvent *x = firstAt(out.events, offset + 1); x != out.events.begin();)
      if ((--x)->kind == CodeEvent::Loc)
        return x->value;
    return 0;
  };
  // Returns where the last `n` units of `t` start, and for 0 where its jump is.
  auto start = [&](const Tail &t, uint32_t n) { return n ? units[t.end_unit - n] : t.end; };
  Vec<CodeEvent> added;
  auto share = [&](uint32_t begin, uint32_t end, uint32_t other) {
    const int32_t loc = loc_at(begin), other_loc = loc_at(other);
    if (loc && other_loc && loc != other_loc)
      for (const CodeEvent &x :
           {CodeEvent{begin, CodeEvent::Loc, 0, loc}, CodeEvent{begin, CodeEvent::OtherLoc, 0, other_loc},
            CodeEvent{end, CodeEvent::Loc, 0, loc_at(end)}})
        added.push(f.alloc.temp, x);
  };
  for (const Tail &t : tails) {
    const Tail *host = t.host;
    for (uint32_t n = t.num_shared; n; --n) {
      // A host can share its own end with another one.
      while (n <= host->num_shared)
        host = host->host;
      share(start(*host, n), start(*host, n - 1), start(t, n));
      // The jump of the host is behind its last unit, in place of what it shares itself.
      if (n == host->num_shared + 1 && host->branch != ~0u)
        share(start(*host, n - 1), host->end + 1, start(t, n - 1));
    }
  }
  for (const CodeEvent &x : added)
    out.events.push(x);
  std::stable_sort(out.events.begin(), out.events.end(), [](const CodeEvent &a, const CodeEvent &b) {
    return std::pair(a.offset, a.kind == CodeEvent::OtherLoc) < std::pair(b.offset, b.kind == CodeEvent::OtherLoc);
  });
}

// The first block of an inlined call dominates the others, but may be laid out behind them.
void Emitter::findInlinedCallEntries() {
  if (!in.source || in.source->inlined_calls.empty())
    return;
  const Func &source = *in.source;
  struct Entry {
    const Block *block;
    bool has_others;
  };
  Vec<Entry> entries(f.alloc.temp, source.inlined_calls.size(), {});
  for (const Block *b : cfg.dominators.getPreorder()) {
    if (forwards[b->number] != b)
      continue;
    uint32_t last = 0;
    for (const Operation *op : b->operations) {
      if (!op->loc || op->loc == last)
        continue;
      last = op->loc;
      for (uint32_t call = source.getInlinedLoc(last).call; call != ~0u;
           call = source.getInlinedLoc(source.inlined_calls[call]).call) {
        Entry &e = entries[call];
        if (e.block == b)
          break;
        e.has_others |= e.block != nullptr;
        if (!e.block)
          e.block = b;
      }
    }
  }
  for (uint32_t call = 0; call != entries.size(); ++call)
    if (entries[call].has_others)
      inlined_call_entries.push({entries[call].block->number, call});
  std::ranges::sort(inlined_call_entries);
}

// Lets what goes to a block that is only a jump go where that leads.
void Emitter::skipJumps() {
  Vec<uint32_t> jump_at(f.alloc.temp, begins.size(), ~0u);
  for (const JumpBlock &x : jump_blocks)
    jump_at[x.label] = x.branch;
  for (const JumpBlock &x : jump_blocks) {
    Branch &b = branches[x.branch];
    uint32_t to = b.to;
    for (size_t i = 0; i != jump_blocks.size() && jump_at[to] != ~0u; ++i)
      to = branches[jump_at[to]].to;
    // An endless loop stays.
    if (jump_at[to] != ~0u)
      continue;
    begins[x.label] = begins[to];
    if (x.was_reached) {
      // jcc next; jmp to; next: => jncc to; next:
      if (!x.branch)
        continue;
      Branch &front = branches[x.branch - 1];
      uint32_t next = b.offset + b.num_replaced + 1;
      if (x.branch + 1 != branches.size() && branches[x.branch + 1].alignment && branches[x.branch + 1].offset == next)
        ++next;
      if (!front.alignment && front.condition != always && front.offset + front.num_replaced + 1 == b.offset &&
          jump_at[front.to] == ~0u && begins[front.to] == next) {
        front.condition ^= 1, front.word ^= uint32_t(front.word != 0) << 24;
        front.to = to;
        b.alignment = 1;
      }
      continue;
    }
    // Nothing is left.
    b.alignment = 1;
    if (x.branch && branches[x.branch - 1].alignment && branches[x.branch - 1].offset + 1 == b.offset)
      branches[x.branch - 1].alignment = 1;
  }
}

// `addresses`: by label.
void Emitter::placeAsmLabels(std::span<const uint32_t> addresses) {
  OwnedVec<uint32_t> &places = buffer.extras.labels;
  for (const AsmLabel &x : asm_labels)
    places[x.label] = addresses[x.to];
  // The jumps of the text to them.
  const auto is_jump = [&](const Fixup &x) {
    if (x.type != Reloc::PC32 || x.symbol < first_asm_label || x.symbol >= first_asm_section)
      return false;
    const int32_t distance = places[x.symbol - first_asm_label] + x.addend - x.offset;
    memcpy(&out.bytes[x.offset], &distance, 4);
    return true;
  };
  out.fixups.shrink(std::remove_if(out.fixups.begin(), out.fixups.end(), is_jump) - out.fixups.begin());
}

// Replaces the bytes that stand for branches, by short ones where they reach.
void Emitter::finishCode() {
  std::stable_sort(labels.begin(), labels.end(), [&](uint32_t a, uint32_t b) { return begins[a] < begins[b]; });
  Vec<uint32_t> addresses(f.alloc.temp, begins.size(), 0), ends(f.alloc.temp, branches.size(), 0);
  for (bool changed = true; changed;) {
    changed = false;
    uint32_t added = 0;
    size_t n = 0;
    auto add_branches = [&](uint32_t end) {
      for (; n != branches.size() && branches[n].offset < end; ++n)
        ends[n] = branches[n].offset + branches[n].num_replaced + 1 +
                  (added += sizeAt(branches[n], branches[n].offset + added) - 1 - branches[n].num_replaced);
    };
    for (uint32_t label : labels) {
      add_branches(begins[label]);
      addresses[label] = begins[label] + added;
    }
    add_branches(~0u);
    for (n = 0; n != branches.size(); ++n) {
      if (branches[n].alignment)
        continue;
      int32_t distance = addresses[branches[n].to] - ends[n];
      if (!branches[n].is_long && !reaches(branches[n], distance))
        branches[n].is_long = changed = true;
    }
  }

  uint32_t from = 0;
  size_t next_fixup = 0, next_event = 0;
  size_t next_value_event = 0, next_label = 0;
  auto copy_until = [&](uint32_t end) {
    uint32_t shift = out.bytes.size() - from;
    for (; next_fixup != buffer.fixups.size() && buffer.fixups[next_fixup].offset < end; ++next_fixup) {
      out.fixups.push(buffer.fixups[next_fixup]);
      out.fixups.back().offset += shift;
    }
    // An event at the end is that of the branch there.
    for (; next_event != out.events.size() && out.events[next_event].offset <= end; ++next_event)
      out.events[next_event].offset += shift;
    for (; next_value_event != values.history.events.size() && values.history.events[next_value_event].offset <= end;
         ++next_value_event)
      values.history.events[next_value_event].offset += shift;
    for (OwnedVec<uint32_t> &l = buffer.extras.labels; next_label != l.size() && l[next_label] <= end; ++next_label)
      l[next_label] += shift;
    out.bytes.append(buffer.code.slice(from, end - from));
    from = end;
  };
  for (size_t i = 0; i != branches.size(); ++i) {
    const Branch &b = branches[i];
    copy_until(b.offset);
    from += b.num_replaced + 1;
    if (b.alignment) {
      appendNops(ends[i] - out.bytes.size());
      continue;
    }
    int32_t distance = addresses[b.to] - ends[i];
    writeBranch(b, distance);
    assert(out.bytes.size() == ends[i]);
  }
  copy_until(buffer.code.size());
  if (!asm_labels.empty())
    placeAsmLabels(addresses);
  out.extras = std::move(buffer.extras);

  for (const Block *b : tables) {
    out.jump_tables.push({out.table_targets.size(), uint32_t(b->props.jump_table.size())});
    for (unsigned edge : b->props.jump_table)
      out.table_targets.push(addresses[forwards[b->outs[edge]->dest->number]->number]);
  }
}

//===----------------------------------------------------------------------===//
// Where variables are
//===----------------------------------------------------------------------===//

// The offset of the object at `v` from the arguments on the stack, which are at the canonical frame address.
std::optional<int64_t> Emitter::frameAddress(OpId v) const {
  const Func &source = *in.source;
  int64_t offset = 0;
  for (; source[v].opc == Opcode::GEP && source[source.operand(v, 1)].opc == Opcode::ConstInt; v = source.operand(v, 0))
    offset += source.constBits(source.operand(v, 1)) * source[v].extra;
  const uint32_t i = in.frame_index[v];
  if (i == ~0u)
    return {};
  if (in.frame[i].is_fixed)
    return in.frame[i].offset + offset;
  // The objects of the frame come first; those that nothing uses have no place.
  if (!has_known_frame || !objects[i])
    return {};
  return values.frame_begin + object_offsets[i] + offset;
}

// The result of an operation that reads no register, if it is a number or an address.
std::optional<ValuePlace> Emitter::resultOf(const Operation &op) const {
  uint64_t number;
  if (traits.get_constant(op, number))
    return ValuePlace{ValuePlace::Constant, false, 0, int64_t(number)};
  const OperandSpec *spec = op.name->findSpec(OperandSpec::Address);
  if (!spec)
    return {};
  const AddressMode &mode = op.props[spec->field].address;
  const ConstantAddress &a = mode.address;
  if (op.name->opcode != traits.address) {
    if (a.symbol_kind != ConstantAddress::Constant ||
        std::ranges::none_of(traits.moves.accesses,
                             [&](const RegisterMoves::Access &x) { return x.load == op.name->opcode; }))
      return {};
    const MConstant &c = in.constants[a.symbol];
    return ValuePlace{ValuePlace::Constant, false, 0, int64_t(c.size == 4 ? uint32_t(c.lo) : c.lo)};
  }
  if (a.object && has_known_frame && objects[a.object->id])
    return ValuePlace{ValuePlace::FrameAddress, false,
                      int32_t(values.frame_begin + object_offsets[a.object->id] + a.offset), 0};
  if (a.symbol_kind == ConstantAddress::Global && mode.segment == Segment::None)
    return ValuePlace{ValuePlace::Symbol, false, int32_t(a.symbol), a.offset};
  return {};
}

// Blocks that jumps pass by and blocks that end like others have no code of their own, but what they say about values
// holds: it comes behind the code, between the jumps to them and from them.
void Emitter::arrangeValueEvents() {
  Vec<const Tail *> tail_of(f.alloc.temp, f.getNumBlockNumbers(), nullptr);
  // By block: those that jump into its end.
  std::vector<SmallVector<const Tail *, 2>> guests(f.getNumBlockNumbers());
  for (const Tail &t : tails)
    if (t.host)
      tail_of[t.block->number] = &t, guests[t.host->block->number].push_back(&t);
  uint32_t next_label = begins.size();
  for (const Block *b : layout.order) {
    const Tail *tail = tail_of[b->number];
    auto &jumpers = guests[b->number];
    if (!tail && jumpers.empty()) {
      values.keep(*b);
      continue;
    }
    auto label_of = [&](const Tail *t) { return branches[t->branch].to; };
    std::ranges::sort(jumpers, {}, [&](const Tail *t) { return begins[label_of(t)]; });
    const uint32_t cut = tail ? branches[tail->branch].offset : ~0u;
    const uint32_t first = std::min(cut, jumpers.empty() ? ~0u : begins[label_of(jumpers[0])]);
    const uint32_t end = values.split(*b, first, next_label++);
    uint32_t shared = first;
    for (const Tail *t : jumpers) {
      const uint32_t at = begins[label_of(t)];
      values.keepCalls(*b, std::exchange(shared, at), at);
      values.label(label_of(t), at);
      if (t == jumpers[0])
        values.forget(*b, first, at);
      values.forget(*t->block, branches[t->branch].offset, at);
    }
    if (!jumpers.empty())
      values.keepCalls(*b, shared, cut);
    if (tail)
      values.jump(label_of(tail), cut);
    values.endCode(tail ? cut : end);
  }
}

std::string Emitter::run() {
  out.clear();
  unsigned num_blocks = f.getNumBlockNumbers();
  pads_at.resize(num_blocks), outgoing_before.assign(num_blocks, 0), begins.assign(2 * num_blocks, 0);
  table_of.assign(num_blocks, ~0u);
  out.actions.append(in.actions.slice(0, in.actions.size()));
  out.catch_types.append(in.catch_types.slice(0, in.catch_types.size()));
  out.filters.append(in.filters.slice(0, in.filters.size()));
  out.constants.append(in.constants.slice(0, in.constants.size()));

  values.start(in);
  findFrameUses();
  placeObjects();
  findSaveBlock();
  if (in.has_dynamic_stack)
    for (Block *b : f.blocks)
      if (!b->operations.empty() && b->operations.back()->name->shape == ControlFlow::Invoke)
        for (BlockEdge *edge : b->outs)
          outgoing_before[edge->dest->number] = outgoingSize(*b);
  if (!failure.empty())
    return failure;
  // After aligning the stack pointer, the distance is not known.
  has_known_frame = !has_frame_pointer || frame_align <= in.module->stack_align;
  values.frame_offsets = has_known_frame ? &object_offsets : nullptr;
  values.frame_begin = -int64_t(above) - frame_size;
  findForwards();
  layout = layOutBlocks(f, cfg, forwards, in.recursive_symbol);
  findSharedEpilogues();
  findInlinedCallEntries();
  ArrayRef<Block *> order = layout.order;
  // Pads have to be known where their blocks begin.
  for (Block *b : order)
    if (b->operations.back()->name->shape == ControlFlow::Invoke)
      padFor(*b->outs[1]->dest);
  size_t num_written = 0;
  for (size_t i = 0; i != order.size(); ++i) {
    if (isUnreached(*order[i], order.drop_front(i + 1))) {
      if (values.isActive())
        values.addWithoutCode(*order[i], buffer.offset());
      continue;
    }
    layout.order[num_written++] = order[i];
    emitBlock(*order[i], i + 1 != order.size() ? order[i + 1] : nullptr,
              traits.aligns_loops && in.module->aligns_loops ? layout.alignments[i] : 1);
  }
  layout.order.shrink(num_written);
  if (values.isActive())
    for (const Block *b : f.blocks)
      if (forwards[b->number] != b)
        values.addWithoutCode(*b, buffer.offset());
  mergeTails();
  if (!jump_blocks.empty())
    skipJumps();
  if (values.isActive())
    arrangeValueEvents();
  finishCode();
  if (in.source) {
    values.finish(out.bytes.size());
    values.forEachDefinition([&](OpId v, const Operation &op) {
      if (const std::optional<ValuePlace> place = resultOf(op))
        values.history.known.push({v, *place});
    });
    out.has_cfa_places = true;
    findVariablePlaces(
        *in.source, *in.module, values.history, out.bytes.size(), [&](OpId v) { return frameAddress(v); }, out);
  }
  return failure;
}
} // namespace lamvil::mir
