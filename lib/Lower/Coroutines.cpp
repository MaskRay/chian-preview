//===- Coroutines.cpp - The functions of a coroutine ----------------------===//
// The function itself allocates the frame, copies the parameters to it, makes the promise and the object for the
// result, and calls f.resume, which does everything from co_await promise.initial_suspend() on. The slots of f.resume
// that outlive a suspension are in the frame, at -O0 all. It begins with a switch over twice the number of the
// suspension where the coroutine stands; f.destroy makes that odd and calls f.resume.
#include "IR/DomTree.h"
#include "Lower/FunctionLowering.h"
#include <ranges>

using namespace lamvil;
using namespace lamvil::hir;
using IK = lamvil::TypeKind;

static uint64_t roundUp(uint64_t n, uint64_t align) { return (n + align - 1) / align * align; }

//===----------------------------------------------------------------------===//
// The frame
//===----------------------------------------------------------------------===//

// The frame is aligned to 16 bytes: what needs more gets room to move.
static uint64_t roomFor(uint64_t bytes, uint32_t align) { return bytes + (align > 16 ? align - 16 : 0); }

// Of an object that needs more than the 16 bytes of alignment that the frame has, `offset` is where it can begin.
CoroutineFrame::Slot CoroutineFrame::add(uint64_t bytes, uint32_t align) {
  const uint64_t offset = roundUp(size, std::min(align, 16u));
  size = offset + roomFor(bytes, align);
  return last = {offset, align};
}

// Where the slot is, in the block.
OpId FunctionLowering::slotInFrame(CoroutineFrame::Slot slot) {
  if (slot.align <= 16)
    return pointerOffset(frame_pointer, slot.offset);
  return intrinsic(Intrinsic::PtrMask, l.ptr,
                   {pointerOffset(frame_pointer, slot.offset + slot.align - 1), longInteger(-int64_t(slot.align))});
}

// The same in the first block.
OpId FunctionLowering::addressInFrame(CoroutineFrame::Slot slot) {
  const OpId last = f.last(BlockId(0));
  const BlockId outer = std::exchange(block, BlockId(0));
  const OpId address = slotInFrame(slot);
  block = outer;
  // The switch comes last.
  if (isTerminator(f[last].opc))
    while (f.last(BlockId(0)) != last)
      f.moveBefore(last, f.next(last));
  return address;
}

OpId FunctionLowering::newFrameSlot(uint64_t bytes, uint32_t align) { return addressInFrame(frame->add(bytes, align)); }

// Moves the slots that outlive a suspension from the stack to the frame. Those that are never in use at the same time
// share their place.
void FunctionLowering::moveSlotsToFrame() {
  const uint32_t num_slots = movable_slots.size(), num_blocks = f.numBlocks();
  if (!num_slots)
    return;
  // The slot that an op is the address of, or of a part of.
  OwnedVec<uint32_t, OpId> slot_of;
  slot_of.assign(f.numOps(), ~0u);
  std::vector<OpId> addresses = movable_slots;
  for (uint32_t i = 0; i != num_slots; ++i)
    slot_of[movable_slots[i]] = i;
  for (size_t i = 0; i != addresses.size(); ++i)
    for (UseRef u : f.uses(addresses[i]))
      if (f[u.user].opc == Opcode::GEP) {
        slot_of[u.user] = slot_of[addresses[i]];
        addresses.push_back(u.user);
      }

  // Touch: neither reads nor writes all of the slot.
  enum Kind : uint8_t { Read, Write, Touch, Begin, End };
  struct Event {
    uint32_t slot;
    Kind kind;
  };
  std::vector<Event> events;
  std::vector<uint32_t> first_event;
  // Those that something else may point to.
  BitVector escaped(num_slots);
  auto classify = [&](const Op &def, OperandRange operands, uint32_t n) {
    const uint32_t slot = slot_of[operands[n]];
    const uint64_t size = m.types[TypeId(f[movable_slots[slot]].extra)].size;
    auto write = [&](uint64_t bytes) { return operands[n] == movable_slots[slot] && bytes == size ? Write : Touch; };
    if (def.opc == Opcode::GEP)
      return Touch;
    if (def.opc == Opcode::Load)
      return Read;
    if (def.opc == Opcode::Store && n == 1)
      return write(m.types[f[operands[0]].type].size);
    if (def.opc == Opcode::Call) {
      const Intrinsic kind = m.calls[def.extra].kind;
      if (isLifetimeMarker(kind))
        return kind == Intrinsic::LifetimeStart ? Begin : End;
      if (isMemIntrinsic(kind) && n == 0)
        return f[operands[2]].opc == Opcode::ConstInt ? write(f.constBits(operands[2])) : Touch;
      if (isMemIntrinsic(kind))
        return Read;
    }
    escaped.set(slot);
    return Touch;
  };
  for (uint32_t b = 0; b != num_blocks; ++b) {
    first_event.push_back(events.size());
    for (OpId op : f.ops(BlockId(b))) {
      const OperandRange operands = f.operands(op);
      // A copy reads before it writes.
      for (uint32_t n = operands.size(); n--;)
        if (slot_of[operands[n]] != ~0u)
          events.push_back({slot_of[operands[n]], classify(f[op], operands, n)});
    }
  }
  first_event.push_back(events.size());
  auto eventsOf = [&](uint32_t b) {
    return std::span(events).subspan(first_event[b], first_event[b + 1] - first_event[b]);
  };

  // Blocks are numbered about as in the source, so that a few rounds are enough.
  bool has_changed;
  auto merge = [&](BitVector &to, const BitVector &from) {
    BitVector all = to;
    all |= from;
    if (all == to)
      return;
    to = std::move(all);
    has_changed = true;
  };
  // At the beginning of each block: the slots that are read before they are written.
  std::vector<BitVector> live(num_blocks, BitVector(num_slots));
  do {
    has_changed = false;
    for (uint32_t b = num_blocks; b--;) {
      BitVector now(num_slots);
      for (BlockId s : f.succs(BlockId(b)))
        now |= live[uint32_t(s)];
      for (const Event &e : std::views::reverse(eventsOf(b)))
        if (e.kind == Read)
          now.set(e.slot);
        else if (e.kind != Touch)
          now.reset(e.slot);
      merge(live[b], now);
    }
  } while (has_changed);
  // The same for those that were used and did not end since, also across suspensions.
  std::vector<BitVector> used(num_blocks, BitVector(num_slots));
  std::vector<uint32_t> suspension_in(num_blocks, 0);
  for (uint32_t i = 1; i != suspending_blocks.size(); ++i)
    if (suspending_blocks[i] != BlockId::None)
      suspension_in[uint32_t(suspending_blocks[i])] = i;
  auto apply = [](BitVector &now, const Event &e) {
    if (e.kind == End)
      now.reset(e.slot);
    else if (e.kind != Begin)
      now.set(e.slot);
  };
  do {
    has_changed = false;
    for (uint32_t b = 0; b != num_blocks; ++b) {
      BitVector now = used[b];
      for (const Event &e : eventsOf(b))
        apply(now, e);
      if (const uint32_t i = suspension_in[b])
        for (LabelId to : {suspensions[2 * i], suspensions[2 * i + 1]})
          merge(used[uint32_t(labels[to].block)], now);
      for (BlockId s : f.succs(BlockId(b)))
        merge(used[uint32_t(s)], now);
    }
  } while (has_changed);

  // For each slot, those that are in use where it is used. Then `used` is about the ends of the blocks.
  std::vector<BitVector> others(num_slots);
  for (uint32_t b = 0; b != num_blocks; ++b)
    for (const Event &e : eventsOf(b)) {
      apply(used[b], e);
      others[e.slot] |= used[b];
    }
  // The first block goes to all places where the coroutine goes on.
  BitVector is_kept = live[0];
  is_kept.reset(escaped);
  // await_suspend() can be the first that gets the address of a slot.
  for (uint32_t b = 0; b != num_blocks; ++b)
    if (suspension_in[b])
      used[b].forEach([&](uint32_t i) {
        if (escaped[i])
          is_kept.set(i);
      });

  // The largest come first.
  struct Placed {
    uint32_t slot;
    uint64_t begin, end;
  };
  std::vector<Placed> order, placed;
  is_kept.forEach([&](uint32_t i) {
    const Op &def = f[movable_slots[i]];
    order.push_back({i, 0, roomFor(m.types[TypeId(def.extra)].size, 1u << def.flags)});
  });
  std::ranges::stable_sort(order, std::greater(), &Placed::end);
  const uint64_t base = roundUp(frame->size, 16);
  for (Placed p : order) {
    const OpId old = movable_slots[p.slot];
    const uint32_t align = 1u << f[old].flags;
    const uint64_t size = p.end;
    p.begin = base;
    // Sorted by their beginnings.
    for (const Placed &o : placed) {
      if (o.begin >= p.begin + size)
        break;
      if (o.end > p.begin && (others[p.slot][o.slot] || others[o.slot][p.slot]))
        p.begin = roundUp(o.end, std::min(align, 16u));
    }
    p.end = p.begin + size;
    placed.insert(std::ranges::upper_bound(placed, p.begin, {}, &Placed::begin), p);
    frame->size = std::max(frame->size, p.end);
    std::vector<OpId> markers;
    for (UseRef u : f.uses(old))
      if (f[u.user].opc == Opcode::Call && isLifetimeMarker(m.calls[f[u.user].extra].kind))
        markers.push_back(u.user);
    for (OpId marker : markers)
      f.erase(marker);
    f.replaceAllUses(old, addressInFrame({p.begin, align}));
    f.erase(old);
  }
}

// The signature of f.resume and f.destroy, and their first block.
void FunctionLowering::enterWithFrame() {
  frame_pointer = f.create(Opcode::Arg, l.ptr, 0, {}, 0);
  f.num_args = 1;
  const Param param{l.ptr, Extension::None, false, 0, 0};
  info.abi = info.signature = l.signatureId({&param, 1}, {l.void_type, Extension::None, false, 0, 0}, false);
  info.result = l.void_type;
  block = f.addBlock();
  edges.push({});
}

void FunctionLowering::returnNothing() {
  if (block != BlockId::None)
    append(Opcode::Ret, l.void_type, 0, {});
  block = BlockId::None;
  is_dead_block = false;
}

//===----------------------------------------------------------------------===//
// Suspension
//===----------------------------------------------------------------------===//

// Coroutines that resume each other need no stack. Exceptions go to the caller, and not through this coroutine, which
// is suspended.
void FunctionLowering::resumeInstead(OpId next) {
  const Param param{l.ptr, Extension::None, false, 0, 0};
  CallInfo call;
  call.abi = call.signature = l.signatureId({&param, 1}, {l.void_type, Extension::None, false, 0, 0}, false);
  call.may_unwind = l.options.exceptions, call.must_tail = true;
  append(Opcode::Call, l.void_type, 0, {next, loadValue(l.ptr, next, 8)}, l.callId(call));
  returnNothing();
}

// Goes on behind the point where the coroutine is suspended, unless it is ready.
void FunctionLowering::suspend(const AwaitInfo &a) {
  const LabelId wait = newLabel(), resume = newLabel(), destroy = newLabel(), end = newLabel();
  suspensions.push_back(resume), suspensions.push_back(destroy);
  suspending_blocks.push_back(BlockId::None);
  branchOn(a.ready, resume, wait);
  place(wait);
  if (block != BlockId::None) {
    storeValue(integer(l.i32, suspensions.size() - 2), pointerOffset(frame_pointer, frame->number.offset), 4);
    if (is_final_suspend)
      storeValue(f.getConst(Opcode::ConstNull, l.ptr, 0), frame_pointer, 8);
    // Behind the call the frame may be gone, so that temporaries are on the stack.
    CoroutineFrame *const outer = std::exchange(frame, nullptr);
    const QualType type = body[a.suspend].type;
    if (type->isVoid()) {
      discard(a.suspend);
    } else if (!type->isPointer()) {
      branchOn(a.suspend, end, resume);
    } else {
      const OpId next = scalar(a.suspend);
      suspending_blocks.back() = block;
      resumeInstead(next);
    }
    frame = outer;
    leaveDeadBlock();
    branch(end);
    place(end);
    if (block != BlockId::None)
      suspending_blocks.back() = block;
    returnNothing();
  }
  place(destroy, true);
  leaveScopes(0, /*is_return=*/true);
  returnNothing();
  place(resume, true);
}

// Suspends the coroutine, and calls `fn` for the result when it goes on.
template <class Fn> void FunctionLowering::await(const Node &n, Fn fn) {
  const AwaitInfo &a = body.awaits[uint32_t(n.a)];
  const OpId awaiter = scalar(a.awaiter);
  requireBlock();
  opaque_values.push_back({a.object, {awaiter}});
  suspend(a);
  if (is_initial_suspend) {
    // From here on exceptions are those of the body.
    is_initial_suspend = false;
    catchUnhandled([&] { fn(a.resume); });
    requireBlock();
  } else {
    fn(a.resume);
  }
  opaque_values.pop_back();
}

OpId FunctionLowering::awaitScalar(const Node &n) {
  OpId v = OpId::None;
  await(n, [&](NodeId e) { v = scalar(e); });
  return v;
}

ComplexValue FunctionLowering::awaitComplex(const Node &n) {
  ComplexValue v;
  await(n, [&](NodeId e) { v = complex(e); });
  return v;
}

Place FunctionLowering::awaitPlace(const Node &n) {
  Place p;
  await(n, [&](NodeId e) { p = n.isLValue() ? lvalue(e) : aggregate(e); });
  return p;
}

void FunctionLowering::awaitInto(const Node &n, const Place &to) {
  await(n, [&](NodeId e) { aggregateInto(e, to); });
}

void FunctionLowering::awaitNothing(const Node &n) {
  await(n, [&](NodeId e) { discard(e); });
}

// Values that are used behind a suspension, which their definitions do not dominate, go through the frame. Addresses in
// slots are computed again: the stack is another one then.
void FunctionLowering::spillAcrossSuspensions() {
  DomTree dom;
  dom.compute(f);
  std::vector<OpId> values;
  for (BlockId b : dom.rpo)
    for (OpId v : f.ops(b))
      if (f.hasUses(v))
        values.push_back(v);
  auto isInSlot = [&](OpId v) {
    while (f[v].opc == Opcode::GEP && f[v].block != BlockId(0))
      v = f.operands(v)[0];
    return f[v].block == BlockId(0);
  };
  std::vector<UseRef> far;
  // The last first: what is computed again uses earlier values.
  for (OpId v : std::views::reverse(values)) {
    const uint32_t home = dom.number[f[v].block];
    far.clear();
    for (UseRef u : f.uses(v)) {
      const Op &user = f[u.user];
      const uint32_t at = dom.number[user.opc == Opcode::Phi ? f.preds(user.block)[u.n] : user.block];
      if (at != DomTree::none && !dom.dominates(home, at))
        far.push_back(u);
    }
    if (far.empty())
      continue;
    const TypeId type = f[v].type;
    auto placeOf = [&](UseRef u) {
      const Op &user = f[u.user];
      return user.opc == Opcode::Phi ? f.last(f.preds(user.block)[u.n]) : u.user;
    };
    if (isInSlot(v)) {
      for (UseRef u : far) {
        const Op def = f[v];
        const OpId base = f.operands(v)[0], index = f.operands(v)[1];
        f.setOperand(u.user, u.n, f.insert(placeOf(u), Opcode::GEP, type, def.flags, {base, index}, def.extra));
      }
      continue;
    }
    const TypeInfo t = m.types[type];
    const bool is_bit = t.kind == IK::Int && t.bits == 1;
    if (!is_bit && (!t.size || t.kind == IK::Struct))
      return l.fail("value of several parts across a suspension");
    const TypeId stored = is_bit ? l.i8 : type;
    const uint32_t align = is_bit ? 1 : std::min<uint64_t>(16, std::bit_floor(t.size));
    const OpId slot = newFrameSlot(is_bit ? 1 : t.size, align);
    OpId behind = f.next(v);
    if (f[v].opc == Opcode::Invoke)
      behind = f.first(f.succs(f[v].block)[0]);
    while (f[behind].opc == Opcode::Phi)
      behind = f.next(behind);
    const unsigned log = std::countr_zero(align);
    const OpId bits = is_bit ? f.insert(behind, Opcode::ZExt, l.i8, 0, {v}) : v;
    f.insert(behind, Opcode::Store, l.void_type, log, {bits, slot});
    for (UseRef u : far) {
      const OpId before = placeOf(u);
      OpId again = f.insert(before, Opcode::Load, stored, log, {slot});
      if (is_bit)
        again = f.insert(before, Opcode::Trunc, type, 0, {again});
      f.setOperand(u.user, u.n, again);
    }
  }
}

// Before the first suspension the function that called f.resume destroys the coroutine: tells it so and goes to `end`.
// The block stays open for later.
void FunctionLowering::returnToOwner(LabelId end) {
  const LabelId first = newLabel(), later = newLabel();
  branch(compare(Pred::EQ, owner, f.getConst(Opcode::ConstNull, l.ptr, 0)), later, first);
  place(first);
  storeValue(integer(l.i8, 1), owner, 1);
  branch(end);
  place(later);
}

//===----------------------------------------------------------------------===//
// f.resume and f.destroy
//===----------------------------------------------------------------------===//

// Exceptions in `fn` go to promise.unhandled_exception(), and then the body is over.
template <class Fn> void FunctionLowering::catchUnhandled(Fn fn) {
  const NodeId handler = body.coroutine->unhandled_exception;
  if (handler == NodeId::None)
    return fn();
  // Without a node it catches everything.
  const size_t count = cleanups.size();
  Cleanup c{.kind = Cleanup::Try, .scope = scope};
  c.is_normal = false, c.is_unwinding = true;
  pushCleanup(std::move(c));
  fn();
  const LabelId next = newLabel();
  branch(next);
  c = std::move(cleanups.back());
  cleanups.pop_back();
  if (enterHandlers(c)) {
    beginCatch(loadValue(l.ptr, exception_slot, 8), /*may_unwind=*/true);
    statement(handler);
    popCleanups(count);
    jump(body_end);
  }
  place(next);
}

void FunctionLowering::runResume(CoroutineFrame &out) {
  const Coroutine &c = *body.coroutine;
  enterWithFrame();
  // __builtin_coro_promise finds the promise behind the two pointers.
  out.size = roundUp(16, alignOf(c.promise->type));
  const CoroutineFrame::Slot promise = out.add(sizeOf(c.promise->type), 1);
  out.number = out.add(4, 4);
  const OpId number = loadValue(l.i32, pointerOffset(frame_pointer, out.number.offset), 4);
  out.owner = out.add(8, 8);
  const OpId owner_place = pointerOffset(frame_pointer, out.owner.offset);
  owner = loadValue(l.ptr, owner_place, 8);
  storeValue(f.getConst(Opcode::ConstNull, l.ptr, 0), owner_place, 8);
  // Only the last line knows how large the frame is.
  const OpId size = append(Opcode::Add, l.i64, 0, {longInteger(0), longInteger(0)});
  frame = &out;
  auto keep = [&](const Variable &v) {
    slotOf(v);
    out.variables.push_back({&v, out.last});
  };
  out.variables.push_back({c.promise, promise});
  c.promise->slot = uint32_t(slotInFrame(promise));
  if (fn.this_param)
    keep(*fn.this_param);
  for (NodeId p : c.params)
    keep(*static_cast<const Variable *>(body[p].decl));

  const LabelId start = newLabel(), end = newLabel();
  suspensions = {start, end}, suspending_blocks = {BlockId::None};
  block = BlockId::None;
  place(start, true);
  limitExceptions();
  Cleanup leave{.kind = Cleanup::LeaveCoroutine, .scope = scope};
  leave.is_normal = false, leave.is_unwinding = true;
  pushCleanup(std::move(leave));
  const size_t first = cleanups.size();
  pushCleanup(freeing(*c.deallocate, c.frees_with_size * DeleteSized, frame_pointer, size, 0));
  for (NodeId p : c.params)
    if (const Variable &v = *static_cast<const Variable *>(body[p].decl); needsDestructor(v.type))
      pushDestroy(v.type, {slotOf(v), 0}, true);
  if (needsDestructor(c.promise->type))
    pushDestroy(c.promise->type, {slotOf(*c.promise), 0}, true);
  // An exception that leaves the coroutine leaves them to the function, or to f.destroy.
  for (size_t i = first; i != cleanups.size(); ++i)
    cleanups[i].is_unwinding = false;

  opaque_values.push_back({c.frame, {frame_pointer}});
  body_end = {newLabel(), uint32_t(cleanups.size())};
  is_initial_suspend = true;
  statement(c.initial_suspend);
  is_initial_suspend = false;
  catchUnhandled([&] {
    statement(body[body.root].a);
    if (c.fallthrough != NodeId::None)
      statement(c.fallthrough);
  });
  place(body_end.label);
  is_final_suspend = true;
  statement(c.final_suspend);
  place(end, true);
  const LabelId done = newLabel();
  returnToOwner(done);
  popCleanups(0);
  branch(done);
  place(done);
  returnNothing();

  std::vector<OpId> operands{number};
  for (size_t i = 1; i != suspensions.size(); ++i)
    operands.push_back(integer(l.i32, i));
  block = BlockId(0);
  append(Opcode::Switch, l.void_type, 0, operands);
  setSuccessors(suspensions);
  finishBlocks();
  if (l.unsupported.empty()) {
    moveSlotsToFrame();
    spillAcrossSuspensions();
  }
  out.size = roundUp(out.size, 16);
  f.replaceAllUses(size, longInteger(out.size));
  f.erase(size);
}

void FunctionLowering::runDestroy(const CoroutineFrame &in) {
  enterWithFrame();
  const OpId number = pointerOffset(frame_pointer, in.number.offset);
  storeValue(arithmetic(Opcode::Or, loadValue(l.i32, number, 4), integer(l.i32, 1)), number, 4);
  simpleCall(in.resume, l.void_type, {frame_pointer}, true);
  returnNothing();
  finishBlocks();
}

//===----------------------------------------------------------------------===//
// The function that the source calls
//===----------------------------------------------------------------------===//

void FunctionLowering::startCoroutine(const CoroutineFrame &in) {
  const Coroutine &c = *body.coroutine;
  const OpId size = longInteger(in.size);
  const size_t outer = cleanups.size();
  PassedArgs args;
  frame_pointer = allocate(*c.allocate, size, 0, c.placement, args);
  popCleanups(outer);
  if (c.failure != NodeId::None) {
    const LabelId failed = newLabel(), start = newLabel();
    branch(compare(Pred::EQ, frame_pointer, f.getConst(Opcode::ConstNull, l.ptr, 0)), failed, start);
    place(failed);
    statement(c.failure);
    place(start);
  }

  // Whether the coroutine is destroyed here: before f.resume is called, and if that comes back without a suspension.
  const OpId is_owner = newSlot(l.i8, 1);
  storeValue(integer(l.i8, 1), is_owner, 1);
  const size_t first = cleanups.size();
  pushCleanup(freeing(*c.deallocate, c.frees_with_size * DeleteSized, frame_pointer, size, 0));
  storeValue(is_owner, pointerOffset(frame_pointer, in.owner.offset), 8);
  storeValue(symbolAddress(in.resume), frame_pointer, 8);
  storeValue(symbolAddress(in.destroy), pointerOffset(frame_pointer, 8), 8);
  storeValue(integer(l.i32, 0), pointerOffset(frame_pointer, in.number.offset), 4);
  const OpId object = fn.this_param ? loadValue(l.ptr, slotOf(*fn.this_param), 8) : OpId::None;
  for (const auto &[variable, slot] : in.variables)
    variable->slot = uint32_t(slotInFrame(slot));
  if (fn.this_param)
    storeValue(object, slotOf(*fn.this_param), 8);
  for (NodeId p : c.params)
    statement(p);
  statement(c.promise_declaration);
  for (size_t i = first; i != cleanups.size(); ++i)
    cleanups[i].active = is_owner;

  OpId result = OpId::None;
  const size_t count = cleanups.size();
  if (c.return_object != NodeId::None) {
    statement(c.return_object);
  } else if (c.result != NodeId::None) {
    // The object is the result.
    result = evaluateResult(body[c.result].a);
    if (needsDestructor(result_type))
      pushDestroy(result_type, resultPlace().address, false);
  }
  storeValue(integer(l.i8, 0), is_owner, 1);
  simpleCall(in.resume, l.void_type, {frame_pointer}, true);
  if (c.return_object == NodeId::None && c.result != NodeId::None) {
    // The result belongs to the caller now.
    popCleanups(count);
    leaveFunction(result);
  } else if (c.result != NodeId::None) {
    statement(c.result);
  }
}

namespace lamvil::hir {
void lowerResume(Lowering &l, const Function &fn, const Body &body, CoroutineFrame &frame, FunctionInfo &info,
                 Func &out) {
  FunctionLowering(l, fn, body, Variant::Complete, info, out).runResume(frame);
}

void lowerDestroy(Lowering &l, const Function &fn, const CoroutineFrame &frame, FunctionInfo &info, Func &out) {
  FunctionLowering(l, fn, Body(), Variant::Complete, info, out).runDestroy(frame);
}
} // namespace lamvil::hir
