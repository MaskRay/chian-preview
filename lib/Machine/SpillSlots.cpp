//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Allocation gives each value that it spills a slot of its own, except for
// those that edges pass on. Here slots whose contents are never live together
// become one, which keeps the frame small and its offsets short.
//
//===----------------------------------------------------------------------===//

#include "Machine/IdMap.h"
#include "Machine/Passes.h"
#include <numeric>

namespace lamvil::mir {
namespace {
struct SpillSlots {
  struct Access {
    unsigned slot;
    bool writes;
    // All of the slot is written and nothing of it read.
    bool fills;
  };
  MIFunction &f;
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

  SpillSlots(MIFunction &f) : f(f), temp(f.alloc.temp) {}
  void find();
  void collect(function_ref<unsigned(const Operation &)> get_stored_bytes);
  void solve();
  void findConflicts();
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

void SpillSlots::collect(function_ref<unsigned(const Operation &)> get_stored_bytes) {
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
      bool is_fill = get_stored_bytes(*op) == slots[slot]->size;
      accesses.push(temp, {slot, op->hasTrait(Trait::MayStore), is_fill});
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

void shareSpillSlots(MIFunction &f, function_ref<unsigned(const Operation &)> get_stored_bytes) {
  SpillSlots s(f);
  s.find();
  if (s.slots.size() > 1) {
    s.collect(get_stored_bytes);
    s.solve();
    s.findConflicts();
    s.merge();
  }
  f.alloc.temp.reset();
}
} // namespace lamvil::mir
