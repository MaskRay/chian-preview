//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Allocation gives each value that it spills a slot of its own, except for
// those that edges pass on. It goes through the blocks once, so that a value
// stays in its slot although the function saves a register for a later one,
// which is free here. Such contents move to the register. Then slots whose
// contents are never live together become one, which keeps the frame small and
// its offsets short.
//
//===----------------------------------------------------------------------===//

#include "Machine/IdMap.h"
#include "Machine/Passes.h"
#include "Machine/TargetRegAlloc.h"
#include <numeric>

namespace lamvil::mir {
namespace {
struct SpillSlots {
  struct Access {
    Operation *op;
    unsigned slot;
    bool writes;
    // All of the slot is written and nothing of it read.
    bool fills;
  };
  MIFunction &f;
  const RegisterMoves &moves;
  Temp &temp;
  Vec<StackObject *> slots;
  DenseMap<const StackObject *, unsigned> numbers;
  Vec<unsigned> num_accesses;
  // By block number: the accesses, the slots live into the block, those read before the block fills them, and those
  // it fills.
  Vec<Access> accesses;
  Vec<Slice> accesses_of;
  BitMatrix live_in, reads, fills;
  // Per slot, those that must not be in the same place.
  BitMatrix conflicts;
  // Per slot: its only store, if the others only load it into general purpose registers, or null.
  Vec<Operation *> only_store;
  // Per slot with an only store: the registers that are written or live while the slot is.
  Vec<RegUnits> busy;

  SpillSlots(MIFunction &f, const RegisterMoves &moves) : f(f), moves(moves), temp(f.alloc.temp) {}
  void find();
  void collect();
  void solve();
  void findConflicts();
  bool findOnlyStores();
  void findBusy(ArrayRef<RegUnits> live_registers);
  void moveToRegisters(RegUnits registers);
  void merge();
};
} // namespace

static Property *getStackAddress(Operation &op) {
  for (Property &p : std::span(op.props, op.name->fields.size()))
    if (p.address.has_address && p.address.address.object)
      return &p;
  return nullptr;
}

// Number the slots that allocation made.
void SpillSlots::find() {
  for (Block *b : f.blocks)
    for (Operation *op : b->operations)
      if (const Property *p = getStackAddress(*op))
        if (StackObject *slot = p->address.address.object;
            slot && slot->is_spill_slot && numbers.try_emplace(slot, slots.size()).second)
          slots.push(temp, slot);
}

void SpillSlots::collect() {
  const unsigned num_blocks = f.getNumBlockNumbers();
  num_accesses.assign(temp, slots.size(), 0);
  accesses_of.assign(temp, num_blocks, {});
  for (BitMatrix *sets : {&live_in, &reads, &fills})
    sets->init(temp, num_blocks, slots.size());
  for (Block *b : f.blocks) {
    const unsigned begin = accesses.size();
    for (Operation *op : b->operations) {
      const Property *p = getStackAddress(*op);
      if (!p)
        continue;
      auto it = numbers.find(p->address.address.object);
      if (it == numbers.end())
        continue;
      unsigned slot = it->second;
      ++num_accesses[slot];
      bool is_fill = getStoredBytes(moves, *op) == slots[slot]->size;
      accesses.push(temp, {op, slot, op->hasTrait(Trait::MayStore), is_fill});
      if (is_fill)
        setBit(fills[b->number], slot);
      else if (!testBit(fills[b->number], slot))
        setBit(reads[b->number], slot);
    }
    accesses_of[b->number] = {begin, accesses.size() - begin};
  }
}

// Which slots are live into each block: something may read what they hold.
void SpillSlots::solve() {
  const unsigned num_words = live_in.num_words;
  // Whether a successor has changed since the last visit.
  Vec<bool> is_pending;
  is_pending.assign(temp, f.getNumBlockNumbers(), true);
  Vec<Word> live;
  bool changed;
  do {
    changed = false;
    for (Block *b : reverse(f.blocks)) {
      if (!std::exchange(is_pending[b->number], false))
        continue;
      live.assign(temp, num_words, 0);
      for (BlockEdge *edge : b->outs)
        unite(live.begin(), live_in[edge->dest->number], num_words);
      Word *in = live_in[b->number], difference = 0;
      const Word *read = reads[b->number], *filled = fills[b->number];
      for (unsigned i = 0; i != num_words; ++i) {
        const Word word = (live[i] & ~filled[i]) | read[i];
        difference |= word ^ in[i];
        in[i] = word;
      }
      if (!difference)
        continue;
      changed = true;
      for (BlockEdge *edge : b->ins)
        is_pending[edge->source->number] = true;
    }
  } while (changed);
}

void SpillSlots::findConflicts() {
  const unsigned num_words = live_in.num_words;
  conflicts.init(temp, slots.size(), slots.size());
  Vec<Word> live;
  for (Block *b : f.blocks) {
    live.assign(temp, num_words, 0);
    for (BlockEdge *edge : b->outs)
      unite(live.begin(), live_in[edge->dest->number], num_words);
    for (const Access &a : reverse(accesses.slice(accesses_of[b->number]))) {
      // What is written must not be where something is that is still read.
      if (a.writes)
        unite(conflicts[a.slot], live.begin(), num_words);
      if (a.fills)
        resetBit(live.begin(), a.slot);
      else
        setBit(live.begin(), a.slot);
    }
  }
  for (unsigned i = 0, e = slots.size(); i != e; ++i)
    forEachBit(conflicts[i], num_words, [&](unsigned j) { setBit(conflicts[j], i); });
}

static RegUnits unitsOf(const Value &v) {
  const unsigned reg = v.type.assignedReg();
  return reg ? getUnits(reg) : RegUnits();
}

// Returns whether there are any.
bool SpillSlots::findOnlyStores() {
  only_store.assign(temp, slots.size(), nullptr);
  Vec<bool> is_unsuitable;
  is_unsuitable.assign(temp, slots.size(), false);
  for (const Access &a : accesses) {
    const auto access = find_if(moves.accesses, [&](const RegisterMoves::Access &x) {
      return !x.is_vector && a.op->name->opcode == (a.writes ? x.store : x.load);
    });
    if (access == moves.accesses.end() || access->size != slots[a.slot]->size || !getSpillSlot(*a.op) ||
        (a.writes && only_store[a.slot]))
      is_unsuitable[a.slot] = true;
    else if (a.writes)
      only_store[a.slot] = a.op;
  }
  bool has_any = false;
  for (unsigned i = 0; i != slots.size(); ++i)
    if (is_unsuitable[i] || testBit(live_in[f.getEntry().number], i))
      only_store[i] = nullptr;
    else
      has_any |= only_store[i] != nullptr;
  return has_any;
}

void SpillSlots::findBusy(ArrayRef<RegUnits> live_registers) {
  busy.assign(temp, slots.size(), {});
  Vec<Word> live_slots;
  for (Block *b : f.blocks) {
    live_slots.assign(temp, live_in.num_words, 0);
    RegUnits live;
    for (const BlockEdge *edge : b->outs) {
      unite(live_slots.begin(), live_in[edge->dest->number], live_in.num_words);
      live |= live_registers[edge->dest->number];
      for (const Operand *o : edge->operands)
        live |= unitsOf(*o->get());
    }
    // What is written or live behind the current operation, since the live slots last changed.
    RegUnits seen = live;
    auto flush = [&] { forEachBit(live_slots.begin(), live_in.num_words, [&](unsigned slot) { busy[slot] |= seen; }); };
    const std::span<const Access> in_block = accesses.slice(accesses_of[b->number]);
    size_t num_left = in_block.size();
    for (const Operation *op : reverse(b->operations)) {
      for (const Value *r : op->results)
        seen |= unitsOf(*r), live &= ~unitsOf(*r);
      if (op->hasTrait(Trait::Clobbers))
        seen |= getClobberMask(*op), live &= ~getClobberMask(*op);
      for (const Operand *o : op->operands)
        live |= unitsOf(*o->get());
      if (num_left && in_block[num_left - 1].op == op) {
        const Access &a = in_block[--num_left];
        flush();
        if (a.fills)
          resetBit(live_slots.begin(), a.slot);
        else
          setBit(live_slots.begin(), a.slot);
        seen = {};
      }
      seen |= live;
    }
    for (const Value *argument : b->arguments)
      seen |= unitsOf(*argument);
    flush();
  }
}

// Move what the slots with an only store have to a register of `registers` that is free all the time.
void SpillSlots::moveToRegisters(RegUnits registers) {
  Vec<unsigned> order;
  for (unsigned i = 0; i != slots.size(); ++i)
    if (only_store[i])
      order.push(temp, i);
  sort(order, [&](unsigned a, unsigned b) { return std::pair(num_accesses[b], a) < std::pair(num_accesses[a], b); });
  Vec<Value *> values;
  values.assign(temp, slots.size(), nullptr);
  // Returns the value in the register, which a copy in the place of op puts there if it is in another one.
  auto replace = [&](Operation &op, Value &v, unsigned reg) -> Value & {
    Value &result = v.type.reg == reg ? v : copyInto(f, moves, op, v, reg);
    if (&result != &v)
      takePlace(*result.getDefiningOperation(), op);
    return result;
  };
  for (unsigned i : order) {
    const RegUnits free = registers & ~busy[i];
    if (!free.any())
      continue;
    const unsigned reg = std::countr_zero(free.bits);
    Operation &store = *only_store[i];
    const Operand *const stored =
        *find_if(store.operands, [](const Operand *o) { return o->get()->type.isRegister(); });
    values[i] = &replace(store, *stored->get(), reg);
    removeOperation(store);
    forEachBit(conflicts[i], conflicts.num_words, [&](unsigned j) { busy[j] |= getUnits(reg); });
  }
  for (const Access &a : accesses)
    if (Value *v = values[a.slot]; v && !a.writes) {
      Value &loaded = *a.op->results[a.op->name->findSpec(OperandSpec::WriteRegister)->index];
      loaded.replaceAllUsesWith(replace(*a.op, *v, loaded.type.reg));
      removeOperation(*a.op);
    }
}

// Put each slot where the first one is that it can share with, the larger
// slots first, so that none has to grow, and of those the ones used most.
void SpillSlots::merge() {
  Vec<unsigned> order;
  order.extend(temp, slots.size());
  std::iota(order.begin(), order.end(), 0);
  sort(order, [&](unsigned a, unsigned b) {
    return std::tuple(slots[b]->size, num_accesses[b], a) < std::tuple(slots[a]->size, num_accesses[a], b);
  });
  // The slots that keep their place, with the conflicts of those that share it.
  Vec<unsigned> places;
  Vec<StackObject *> place_of;
  place_of.extend(temp, slots.size());
  for (unsigned i : order) {
    auto it = find_if(places, [&](unsigned place) {
      return !testBit(conflicts[place], i) && slots[place]->alignment >= slots[i]->alignment;
    });
    if (it == places.end()) {
      places.push(temp, i);
      place_of[i] = slots[i];
    } else {
      unite(conflicts[*it], conflicts[i], conflicts.num_words);
      place_of[i] = slots[*it];
    }
  }
  if (places.size() == slots.size())
    return;
  for (Block *b : f.blocks)
    for (Operation *op : b->operations)
      if (Property *p = getStackAddress(*op))
        if (auto it = numbers.find(p->address.address.object); it != numbers.end())
          p->address.address.object = place_of[it->second];
}

void assignSpillSlots(MIFunction &f, const RegisterMoves &moves, ArrayRef<RegUnits> live_registers,
                      RegUnits callee_saved) {
  SpillSlots s(f, moves);
  s.find();
  if (!s.slots.empty()) {
    RegUnits written;
    for (const Block *b : f.blocks)
      for (const Operation *op : b->operations)
        for (const Value *r : op->results)
          written |= unitsOf(*r);
    s.collect();
    s.solve();
    s.findConflicts();
    if (const RegUnits saved = written & callee_saved & getClassUnits(moves.general_class);
        saved.any() && s.findOnlyStores()) {
      s.findBusy(live_registers);
      s.moveToRegisters(saved);
    }
    if (s.slots.size() > 1)
      s.merge();
  }
  f.alloc.temp.reset();
}
} // namespace lamvil::mir
