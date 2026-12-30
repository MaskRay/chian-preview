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
  struct BlockInfo {
    std::vector<Access> accesses;
    BitVector live_in;
    // The slots read before the block fills them, and those it fills.
    BitVector reads, fills;
  };

  MIFunction &f;
  std::vector<StackObject *> slots;
  DenseMap<const StackObject *, unsigned> numbers;
  std::vector<unsigned> num_accesses;
  std::vector<BlockInfo> blocks;
  // Per slot, those that must not be in the same place.
  std::vector<BitVector> conflicts;

  SpillSlots(MIFunction &f) : f(f) {}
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
          slots.push_back(slot);
}

void SpillSlots::collect(function_ref<unsigned(const Operation &)> get_stored_bytes) {
  num_accesses.resize(slots.size());
  blocks.resize(f.getNumBlockNumbers());
  for (Block *b : f.blocks) {
    BlockInfo &info = blocks[b->number];
    for (BitVector *set : {&info.live_in, &info.reads, &info.fills})
      set->resize(slots.size());
    for (Operation *op : b->operations) {
      const Property *p = getStackAddress(*op);
      if (!p)
        continue;
      auto it = numbers.find(p->address.address.object);
      if (it == numbers.end())
        continue;
      unsigned slot = it->second;
      ++num_accesses[slot];
      bool fills = get_stored_bytes(*op) == slots[slot]->size;
      info.accesses.push_back({slot, op->hasTrait(Trait::MayStore), fills});
      if (fills)
        info.fills.set(slot);
      else if (!info.fills.test(slot))
        info.reads.set(slot);
    }
  }
}

// Which slots are live into each block: something may read what they hold.
void SpillSlots::solve() {
  bool changed;
  BitVector live;
  do {
    changed = false;
    for (Block *b : reverse(f.blocks)) {
      BlockInfo &info = blocks[b->number];
      live = info.live_in;
      for (BlockEdge *edge : b->outs)
        live |= blocks[edge->dest->number].live_in;
      live.reset(info.fills);
      live |= info.reads;
      if (live != info.live_in) {
        info.live_in = live;
        changed = true;
      }
    }
  } while (changed);
}

void SpillSlots::findConflicts() {
  conflicts.assign(slots.size(), BitVector(slots.size()));
  BitVector live(slots.size());
  for (Block *b : f.blocks) {
    live.reset();
    for (BlockEdge *edge : b->outs)
      live |= blocks[edge->dest->number].live_in;
    for (const Access &a : reverse(blocks[b->number].accesses)) {
      // What is written must not be where something is that is still read.
      if (a.writes)
        conflicts[a.slot] |= live;
      if (a.fills)
        live.reset(a.slot);
      else
        live.set(a.slot);
    }
  }
  for (unsigned i = 0, e = slots.size(); i != e; ++i)
    conflicts[i].forEach([&](unsigned j) { conflicts[j].set(i); });
}

// Put each slot where the first one is that it can share with, the larger
// slots first, so that none has to grow, and of those the ones used most.
void SpillSlots::merge() {
  std::vector<unsigned> order(slots.size());
  std::iota(order.begin(), order.end(), 0);
  stable_sort(order, [&](unsigned a, unsigned b) {
    return std::pair(slots[a]->size, num_accesses[a]) > std::pair(slots[b]->size, num_accesses[b]);
  });
  struct Place {
    StackObject *slot;
    BitVector conflicts;
  };
  std::vector<Place> places;
  std::vector<StackObject *> place_of(slots.size());
  for (unsigned i : order) {
    auto it = find_if(places,
                      [&](const Place &p) { return !p.conflicts.test(i) && p.slot->alignment >= slots[i]->alignment; });
    if (it == places.end()) {
      places.push_back({slots[i], conflicts[i]});
      place_of[i] = slots[i];
    } else {
      it->conflicts |= conflicts[i];
      place_of[i] = it->slot;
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
  if (s.slots.size() < 2)
    return;
  s.collect(get_stored_bytes);
  s.solve();
  s.findConflicts();
  s.merge();
}
} // namespace lamvil::mir
