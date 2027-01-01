//===- ValueLog.cpp - Which values the code has where ---------------------===//
#include "Machine/ValueLog.h"

namespace lamvil::mir {
// Gives the results of copies the names of what they copy.
void ValueLog::findCopies() {
  // By Value::id of leaders: whether a record of more than 32 bits needs the zeros above them.
  std::vector<bool> needs_zeros(f.getNumValueIds());
  for (const RecordPlace &x : f.records)
    if (x.value != ~0u && x.is_zero_extended && bytesOfRecord(x) > 4)
      needs_zeros[f.leaderOf(x.value)] = true;
  for (const Block *b : f.blocks)
    for (const Operation *op : b->operations)
      if (isRegisterCopy(moves, *op))
        // The caller may leave anything above the 32 bits of an argument: movl %edi, %eax clears that.
        if (const Value &from = *op->operands[0]->get(), &to = *op->results[0];
            !needs_zeros[f.leaderOf(to.id)] || clearsUpperHalf(from))
          f.addTwin(to, from);
}

void ValueLog::start(const MFunction &in) {
  is_active = f.tracks_values;
  if (!is_active)
    return;
  source = in.source, module = in.module;
  findCopies();
  block_of.assign(f.getNumOperationIds(), no_block);
  names.resize(f.getNumValueIds());
  slices.resize(f.getNumBlockNumbers());
  history.leaders.assign(in.source->numOps(), OpId::None);
  for (const RecordPlace &x : f.records) {
    if (x.value == ~0u)
      continue;
    const DebugRecord &r = in.source->allRecords()[x.record];
    const uint32_t bytes = bytesOfRecord(x);
    Name &name = names[f.leaderOf(x.value)];
    if (name.op == OpId::None)
      name.op = r.value;
    history.leaders[r.value] = name.op;
    name.bytes = std::max<uint32_t>(name.bytes, bytes);
    name.is_wide |= bytes > 4 && !x.is_zero_extended;
  }
  history.num_values = in.source->numOps();
  auto need = [&](const Value &v, uint8_t bytes, bool is_wide) -> const Name & {
    Name &name = names[f.leaderOf(v.id)];
    // What records need decides which registers and slots count.
    const bool is_new = name.op == OpId::None;
    if (is_new)
      name.op = OpId(history.num_values++);
    if (is_new || uint32_t(name.op) >= in.source->numOps() || bytes <= 4)
      name.bytes = std::max(name.bytes, bytes), name.is_wide |= is_wide;
    return name;
  };
  SmallVector<Passed, 8> passed;
  std::vector<bool> is_passed(f.getNumValueIds());
  for (const Block *b : f.blocks)
    for (const Operation *op : b->operations) {
      findPassed(*op, passed);
      for (const Passed &x : passed)
        need(*x.value, x.bytes, x.is_wide), is_passed[f.leaderOf(x.value->id)] = true;
    }
  for (const Block *b : f.blocks)
    for (const Operation *op : b->operations) {
      int64_t addend;
      if (op->results.empty() || !is_passed[f.leaderOf(op->results[0]->id)])
        continue;
      const Operand *base = get_base(*op, addend);
      if (!base)
        continue;
      const bool is_wide = op->results[0]->type.sub_reg == sub_none;
      const Name sum = names[f.leaderOf(op->results[0]->id)];
      if (sum.bytes > 4 && !is_wide)
        continue;
      if (const Name &name = need(*base->get(), sum.bytes, is_wide && sum.bytes > 4);
          name.bytes >= sum.bytes && (name.is_wide || sum.bytes <= 4))
        history.sums.push({sum.op, name.op, addend});
    }
  auto add_block = [&](const Block *b, ArrayRef<Value *> values) {
    for (const Value *v : values)
      if (Name &name = names[f.leaderOf(v->id)]; name.op != OpId::None) {
        const Operation *def = v->getDefiningOperation();
        if (def && isWhole(name, *v) &&
            std::ranges::none_of(def->operands, [](const Operand *o) { return o->get()->type.isRegister(); }))
          name.definition = def;
        block_links.push_back({b, name.first_block});
        name.first_block = block_links.size() - 1;
      }
  };
  for (const Block *b : f.blocks) {
    add_block(b, b->arguments);
    for (const Operation *op : b->operations)
      add_block(b, op->results);
  }
  for (const Value *v : f.getEntry().arguments)
    if (const Name *name = nameOf(*v); name && v->type.isRegister() && v->type.reg && isWhole(*name, *v))
      history.known.push({name->op, {ValuePlace::EntryValue, false, number(v->type.reg), 0}});
}

unsigned ValueLog::scalarBits(const Value &v) const {
  const Operation *def = v.getDefiningOperation();
  if (v.scalar_bits || !def)
    return v.scalar_bits;
  if (isRegisterCopy(moves, *def))
    return scalarBits(*def->operands[0]->get());
  for (const OperandSpec &spec : def->name->specs)
    if (spec.kind == OperandSpec::WriteRegister && def->results[spec.index] == &v && !spec.is_fixed_reg)
      return spec.reg_or_class == moves.scalar_classes[0] ? 32 : spec.reg_or_class == moves.scalar_classes[1] ? 64 : 0;
  return 0;
}

void ValueLog::findPassed(const Operation &op, SmallVector<Passed, 8> &passed) const {
  passed.clear();
  const bool is_tail = op.name->shape == ControlFlow::Exit && op.name->opcode != MOpcode::RET;
  // An asm names its registers itself.
  if (!is_tail && (!op.hasTrait(Trait::Call) || op.hasTrait(Trait::SideEffects)))
    return;
  auto pass = [&](const Operand &o, bool is_target) {
    const Value &v = *o.get();
    if (!v.type.isRegister() || !v.type.reg)
      return;
    const Reg r = number(v.type.reg);
    if (r == NoReg || o.c.sub_reg == sub_8bit)
      return;
    const unsigned bits = isFP(r) ? scalarBits(v) : o.c.sub_reg == sub_32bit ? 32 : 64;
    if (bits)
      passed.push_back({&v, r, uint8_t(bits / 8), !isFP(r) && bits == 64 && !clearsUpperHalf(v), is_target});
  };
  const OperandSpec *callee = op.name->findSpec(OperandSpec::ReadRegister);
  if (callee && !callee->is_fixed_reg)
    pass(*op.operands[callee->index], true);
  for (const Operand *o : op.operands)
    if (o->c.kind == Constraint::FixedReg)
      pass(*o, false);
}

void ValueLog::call(const Operation &op, uint32_t offset) {
  if (!is_active)
    return;
  ValueEvent lost{};
  ValueHistory::Call call{
      CallSite::no_symbol, op.name->shape == ControlFlow::Exit, false, history.registers.size(), 0, 0};
  if (!call.is_tail)
    lost = log.pop(), call.kept = lost.place;
  if (const OperandSpec *spec = op.name->findSpec(OperandSpec::CallTarget))
    call.symbol = op.props[spec->field].address.address.symbol;
  else if (const OperandSpec *spec = op.name->findSpec(OperandSpec::Address))
    if (const ConstantAddress &a = op.props[spec->field].address.address;
        a.relocation == Reloc::GOTPCRELX && a.symbol_kind == ConstantAddress::Global)
      call.symbol = a.symbol;
  SmallVector<Passed, 8> passed;
  findPassed(op, passed);
  for (const Passed &x : passed)
    if (const Name *name = nameOf(*x.value); name && x.bytes <= name->bytes && (name->is_wide || !x.is_wide)) {
      call.has_target |= x.is_target;
      history.registers.push(x.reg);
    }
  call.num_registers = history.registers.size() - call.first_register;
  add(offset - 1, ValueEvent::Call, history.calls.push(call));
  if (!call.is_tail)
    add(offset - 1, lost.kind, lost.place);
}

const ValueLog::Name *ValueLog::nameOf(const Value &v) const {
  const Name &name = names[f.leaderOf(v.id)];
  return name.op != OpId::None ? &name : nullptr;
}

// Whether the code so far has computed the value: the scheduler may have moved it behind.
bool ValueLog::isComputed(const Name &name) const {
  if (name.seen_in == current->number)
    return true;
  for (uint32_t i = name.first_block; i != ~0u; i = block_links[i].next)
    if (cfg.dominators.properlyDominates(block_links[i].block, current))
      return true;
  return false;
}

void ValueLog::define(ArrayRef<Value *> values, uint32_t offset) {
  for (const Value *v : values)
    if (nameOf(*v))
      names[f.leaderOf(v->id)].seen_in = current->number;
  for (const Value *v : values) {
    if (!v->type.isRegister() || !v->type.reg)
      continue;
    const Reg r = number(v->type.reg);
    if (r == NoReg)
      continue;
    const Name *name = nameOf(*v);
    add(offset, ValueEvent::Register, r, name && isWhole(*name, *v) ? name->op : OpId::None);
  }
}

void ValueLog::findPending() {
  pending.clear();
  const ArrayRef<Operation *> operations = current->operations;
  while (next_operation != operations.size() && !operations[next_operation]->records)
    ++next_operation;
  if (next_operation == operations.size())
    return;
  for (const RecordPlace *x = &f.records[operations[next_operation++]->records - 1];; ++x) {
    // Without it, a record that needs no register would hold from the start of the block:
    //   x = p[0]; n = m - 1; => n is m - 1 in front of the load, if the operation between them went to another block
    uint32_t after = x->after;
    auto is_here = [&](uint32_t id) { return block_of[id] == current->number || block_of[id] == ~current->number; };
    while (after != ~0u && !is_here(after))
      after = after > x->first ? after - 1 : ~0u;
    pending.push_back({x, source->allRecords()[x->record].instance, after});
    if (x->is_last)
      return;
  }
}

void ValueLog::addRecord(const RecordPlace &x, uint32_t offset) {
  const std::span<const DebugRecord> records = source->allRecords();
  erase_if(late, [&](const RecordPlace *y) { return records[y->record].overlaps(records[x.record]); });
  const bool is_computed = isComputed(x);
  if (!is_computed)
    late.push_back(&x);
  add(offset, ValueEvent::Record, is_computed ? x.record : ~x.record);
}

void ValueLog::addRecords(uint32_t offset) {
  for (size_t i = 0; i != late.size();)
    if (const RecordPlace *x = late[i]; isComputed(*x))
      addRecord(*x, offset);
    else
      ++i;
  for (size_t i = 0; i != pending.size(); ++i) {
    Pending &p = pending[i];
    auto is_ahead = [&](uint32_t id) { return id != ~0u && block_of[id] == current->number; };
    if (p.is_done || is_ahead(p.after) || is_ahead(p.place->after_effect))
      continue;
    // Those of one variable stay in order.
    p.is_done = isComputed(*p.place) && std::none_of(pending.begin(), pending.begin() + i, [&](const Pending &q) {
                  return !q.is_done && q.instance == p.instance;
                });
    if (p.is_done)
      addRecord(*p.place, offset);
  }
}

void ValueLog::begin(const Block &b, uint32_t offset) {
  if (!is_active)
    return;
  current = &b;
  slices[b.number].begin = log.size();
  label(b.number, offset);
  define(b.arguments, offset);
  for (const Operation *op : b.operations)
    block_of[op->id] = b.number;
  next_operation = 0;
  late.clear();
  findPending();
  addRecords(offset);
}

void ValueLog::before(const Operation &op, uint32_t offset) {
  if (!is_active)
    return;
  if (op.records) {
    for (const Pending &p : pending)
      if (!p.is_done)
        addRecord(*p.place, offset);
    findPending();
  }
  // The function that is called may change them at once: a debugger asks for the byte in front of the return address.
  // At the call itself they are still right. An asm can be empty.
  if (const RegUnits lost = getClobberMask(op); lost.any()) {
    uint32_t kept = 0;
    // Unit 0 is no register.
    forEachUnit(~(lost | RegUnits(1)), [&](unsigned r) {
      if (const Reg n = number(r); n < 32)
        kept |= 1u << n;
    });
    add(offset + !op.hasTrait(Trait::SideEffects), ValueEvent::Clobber, int32_t(kept));
  }
}

void ValueLog::after(const Operation &op, uint32_t offset) {
  if (!is_active)
    return;
  const OperandSpec *address = op.name->findSpec(OperandSpec::Address);
  if (address && frame_offsets && op.name->findSpec(OperandSpec::WriteState)) {
    const StackObject *slot = op.props[address->field].address.address.object;
    if (slot && slot->is_spill_slot) {
      const Name *name = nullptr;
      const unsigned bytes = getStoredBytes(moves, op);
      if (const OperandSpec *source = op.name->findSpec(OperandSpec::ReadRegister); source && bytes)
        name = nameOf(*op.operands[source->index]->get());
      add(offset, ValueEvent::Frame, frame_begin + (*frame_offsets)[slot->id],
          name && name->bytes <= bytes ? name->op : OpId::None);
    }
  }
  define(op.results, offset);
  block_of[op.id] = ~current->number;
  if (!pending.empty() || !late.empty())
    addRecords(offset);
}

// The caller gets its registers back, and an epilogue of x86 may load rcx, which is number 1.
void ValueLog::leaveFrame(uint32_t offset) {
  if (!is_active)
    return;
  uint32_t lost = 1 << 1;
  forEachUnit(callee_saved, [&](unsigned r) {
    if (const Reg n = number(r); n < 32)
      lost |= 1u << n;
  });
  add(offset, ValueEvent::Clobber, int32_t(~lost));
}

void ValueLog::end(const Block &b, uint32_t offset) {
  if (!is_active)
    return;
  for (const BlockEdge *out : b.outs)
    if (out->dest != &f.getExit())
      jump(out->dest->number, offset);
  add(offset, ValueEvent::End);
  slices[b.number].size = log.size() - slices[b.number].begin;
  current = nullptr;
}

void ValueLog::addWithoutCode(const Block &b, uint32_t offset) {
  begin(b, offset);
  for (const Operation *op : b.operations)
    before(*op, offset), after(*op, offset);
  end(b, offset);
  for (const ValueEvent &x : eventsOf(b))
    without_code.push(x);
}

void ValueLog::keepCalls(const Block &b, uint32_t from, uint32_t to) {
  for (const ValueEvent &x : eventsOf(b))
    if (x.kind == ValueEvent::Call && x.offset > from && x.offset < to)
      history.events.push(x);
}

uint32_t ValueLog::split(const Block &b, uint32_t offset, uint32_t n) {
  const std::span<const ValueEvent> all = eventsOf(b);
  size_t i = 0;
  for (; i != all.size() && all[i].offset <= offset; ++i)
    history.events.push(all[i]);
  jump(n, offset);
  without_code.push({offset, ValueEvent::Label, OpId::None, int32_t(n)});
  for (; i != all.size(); ++i)
    if (all[i].kind != ValueEvent::Call)
      without_code.push(all[i]);
  return all.back().offset;
}

void ValueLog::forget(const Block &b, uint32_t offset, uint32_t at) {
  for (ValueEvent x : eventsOf(b)) {
    if (x.offset <= offset || x.kind == ValueEvent::Label || x.kind == ValueEvent::Jump || x.kind == ValueEvent::End ||
        x.kind == ValueEvent::Call)
      continue;
    x.offset = at;
    if (x.kind == ValueEvent::Record)
      x.place = x.place < 0 ? x.place : ~x.place;
    else
      x.value = OpId::None;
    history.events.push(x);
  }
}

void ValueLog::finish(uint32_t size) {
  for (ValueEvent x : without_code) {
    x.offset = size;
    history.events.push(x);
  }
}
} // namespace lamvil::mir
