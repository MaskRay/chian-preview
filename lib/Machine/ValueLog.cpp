//===- ValueLog.cpp - Which values the code has where ---------------------===//
#include "Machine/ValueLog.h"

namespace lamvil::mir {
void ValueLog::start(const MFunction &in) {
  is_active = f.tracks_values;
  if (!is_active)
    return;
  source = in.source;
  block_of.resize(f.getNumOperationIds(), ~0u);
  names.resize(f.getNumValueIds());
  slices.resize(f.getNumBlockNumbers());
  leaders.assign(in.source->numOps(), OpId::None);
  for (const RecordPlace &x : f.records) {
    if (x.value == ~0u)
      continue;
    const DebugRecord &r = in.source->allRecords()[x.record];
    const uint32_t bytes = bytesOfValue(*in.source, *in.module, r);
    Name &name = names[f.leaderOf(x.value)];
    if (name.op == OpId::None)
      name.op = r.value;
    leaders[r.value] = name.op;
    name.bytes = std::max<uint32_t>(name.bytes, bytes);
    name.is_wide |= bytes > 4 && !x.is_zero_extended;
  }
  auto add_block = [&](const Block *b, ArrayRef<Value *> values) {
    for (const Value *v : values)
      if (Name &name = names[f.leaderOf(v->id)]; name.op != OpId::None) {
        block_links.push_back({b, name.first_block});
        name.first_block = block_links.size() - 1;
      }
  };
  for (const Block *b : f.blocks) {
    add_block(b, b->arguments);
    for (const Operation *op : b->operations)
      add_block(b, op->results);
  }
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
    const bool is_whole = name && (!name->is_wide || v->type.sub_reg == sub_none);
    add(offset, ValueEvent::Register, r, is_whole ? name->op : OpId::None);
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
    pending.push_back({x, source->allRecords()[x->record].instance});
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
    // An operation that is gone or in another block says nothing about the place.
    if (p.is_done || is_ahead(p.place->after) || is_ahead(p.place->after_effect))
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
  // The function that is called may change them at once: a debugger asks for the byte in front of the return address. At
  // the call itself they are still right. An asm can be empty.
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
  block_of[op.id] = ~0u;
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

uint32_t ValueLog::split(const Block &b, uint32_t offset, uint32_t n) {
  const std::span<const ValueEvent> all = eventsOf(b);
  size_t i = 0;
  for (; i != all.size() && all[i].offset <= offset; ++i)
    events.push(all[i]);
  jump(n, offset);
  without_code.push({offset, ValueEvent::Label, OpId::None, int32_t(n)});
  for (; i != all.size(); ++i)
    without_code.push(all[i]);
  return all.back().offset;
}

void ValueLog::forget(const Block &b, uint32_t offset, uint32_t at) {
  for (ValueEvent x : eventsOf(b)) {
    if (x.offset <= offset || x.kind == ValueEvent::Label || x.kind == ValueEvent::Jump || x.kind == ValueEvent::End)
      continue;
    x.offset = at;
    if (x.kind == ValueEvent::Record)
      x.place = x.place < 0 ? x.place : ~x.place;
    else
      x.value = OpId::None;
    events.push(x);
  }
}

void ValueLog::finish(uint32_t size) {
  for (ValueEvent x : without_code) {
    x.offset = size;
    events.push(x);
  }
}
} // namespace lamvil::mir
