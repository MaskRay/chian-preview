//===- StackColoring.h - Stack slots that share memory ----------*- C++ -*-===//
#pragma once

#include "IR/IR.h"
#include "Support/BitSets.h"

namespace lamvil {
// Makes one slot of those whose lifetimes, as the markers say, do not overlap. What runs after it must not use types to
// tell accesses apart.
class StackColoring {
  enum class Event : uint8_t { Start, End, Use };
  struct SlotEvent {
    uint32_t slot;
    Event kind;
  };

  const ModuleInfo &m;
  Temp temp;
  Vec<OpId> slots;
  Vec<uint64_t> sizes;
  // The index in `slots` of an op, or ~0.
  Vec<uint32_t, OpId> number;
  Vec<BlockId> rpo;
  // By index in `rpo`: the events, and the slots whose lifetime may have begun and not ended.
  Vec<SlotEvent> events;
  Vec<Slice> events_of;
  // By block.
  BitMatrix live_out;
  // Per slot, those that must not be in the same place.
  BitMatrix conflicts;

  void find(const Func &f);
  uint32_t slotOf(const Func &f, OpId ptr) const;
  void collect(const Func &f);
  void enter(const Func &f, BlockId b, Vec<Word> &live);
  void solve(const Func &f);
  void findConflicts(const Func &f);
  void merge(Func &f);

public:
  explicit StackColoring(const ModuleInfo &m) : m(m) {}
  void run(Func &f);
};
} // namespace lamvil
