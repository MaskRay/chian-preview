//===- StackColoring.cpp - Stack slots that share memory ------------------===//
#include "CodeGen/StackColoring.h"
#include <algorithm>

namespace lamvil {
// The slots of a known size that have markers.
void StackColoring::find(const Func &f) {
  for (OpId op : f.ops(BlockId(0))) {
    const Op &def = f[op];
    if (def.opc != Opcode::Alloca || (def.numOperands() && f[f.operand(op, 0)].opc != Opcode::ConstInt))
      continue;
    for (UseRef u : f.uses(op))
      if (f[u.user].opc == Opcode::Call && isLifetimeMarker(m.calls[f[u.user].extra].kind)) {
        slots.push(temp, op);
        sizes.push(temp, (def.numOperands() ? f.constBits(f.operand(op, 0)) : 1) * m.types[TypeId(def.extra)].size);
        break;
      }
  }
}

uint32_t StackColoring::slotOf(const Func &f, OpId ptr) const {
  while (f[ptr].opc == Opcode::GEP)
    ptr = f.operand(ptr, 0);
  return number[ptr];
}

// What only computes with an address is no use.
void StackColoring::collect(const Func &f) {
  for (BlockId b : rpo) {
    const uint32_t begin = events.size();
    for (OpId op : f.ops(b)) {
      const Op &def = f[op];
      Event kind = Event::Use;
      if (def.opc == Opcode::Call) {
        if (Intrinsic i = m.calls[def.extra].kind; isLifetimeMarker(i))
          kind = i == Intrinsic::LifetimeStart ? Event::Start : Event::End;
      } else if (def.opc == Opcode::GEP || def.opc == Opcode::ICmp || def.opc == Opcode::PtrToInt ||
                 def.opc == Opcode::Phi) {
        continue;
      }
      for (OpId v : f.operands(op))
        if (uint32_t slot = slotOf(f, v); slot != ~0u)
          events.push(temp, {slot, kind});
    }
    events_of.push(temp, {begin, events.size() - begin});
  }
}

void StackColoring::enter(const Func &f, BlockId b, Vec<Word> &live) {
  live.assign(temp, live_out.num_words, 0);
  for (BlockId p : f.preds(b))
    unite(live.begin(), live_out[uint32_t(p)], live_out.num_words);
}

void StackColoring::solve(const Func &f) {
  live_out.init(temp, f.numBlocks(), slots.size());
  Vec<Word> live;
  bool changed;
  do {
    changed = false;
    for (uint32_t i = 0; i != rpo.size(); ++i) {
      enter(f, rpo[i], live);
      for (const SlotEvent &e : events.slice(events_of[i]))
        if (e.kind == Event::Start)
          setBit(live.begin(), e.slot);
        else if (e.kind == Event::End)
          resetBit(live.begin(), e.slot);
      Word *out = live_out[uint32_t(rpo[i])];
      changed |= !std::equal(live.begin(), live.end(), out);
      std::copy(live.begin(), live.end(), out);
    }
  } while (changed);
}

void StackColoring::findConflicts(const Func &f) {
  const uint32_t num_words = live_out.num_words;
  conflicts.init(temp, slots.size(), slots.size());
  Vec<Word> live;
  for (uint32_t i = 0; i != rpo.size(); ++i) {
    enter(f, rpo[i], live);
    for (const SlotEvent &e : events.slice(events_of[i])) {
      if (e.kind == Event::Start) {
        // Two that are only live on different ways to here have no conflict.
        unite(conflicts[e.slot], live.begin(), num_words);
        setBit(live.begin(), e.slot);
      } else if (e.kind == Event::End) {
        resetBit(live.begin(), e.slot);
      } else if (!testBit(live.begin(), e.slot)) {
        // A pass moved the use, or a jump went past the marker.
        std::fill_n(conflicts[e.slot], num_words, ~Word(0));
      }
    }
  }
  for (uint32_t i = 0; i != slots.size(); ++i)
    forEachBit(conflicts[i], num_words, [&](uint32_t j) {
      if (j < slots.size())
        setBit(conflicts[j], i);
    });
}

// Puts each slot where the first one is that it can share with, the larger ones first, so that none has to grow.
void StackColoring::merge(Func &f) {
  Vec<uint32_t> order, places;
  for (uint32_t i = 0; i != slots.size(); ++i)
    order.push(temp, i);
  std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return sizes[a] > sizes[b]; });
  for (uint32_t i : order) {
    uint32_t *place = std::find_if(places.begin(), places.end(), [&](uint32_t j) { return !testBit(conflicts[j], i); });
    if (place == places.end()) {
      places.push(temp, i);
      continue;
    }
    unite(conflicts[*place], conflicts[i], conflicts.num_words);
    const OpId slot = slots[*place], other = slots[i];
    const uint32_t align = std::max(f[slot].flags & AlignMask, f[other].flags & AlignMask);
    f[slot].flags = (f[slot].flags & ~AlignMask) | align | (f[other].flags & (HasArray | MayOverflow));
    if (OpId first = f.first(BlockId(0)); first != slot)
      f.moveBefore(first, slot);
    f.replaceAllUses(other, slot);
    f.erase(other);
  }
}

void StackColoring::run(Func &f) {
  if (f.numAllocas() < 2)
    return;
  temp.reset();
  slots = {}, sizes = {}, number = {}, rpo = {}, events = {}, events_of = {}, live_out = {}, conflicts = {};
  find(f);
  if (slots.size() < 2)
    return;
  number.assign(temp, f.numOps(), ~0u);
  for (uint32_t i = 0; i != slots.size(); ++i)
    number[slots[i]] = i;
  computeRPO(f, temp, rpo);
  collect(f);
  solve(f);
  findConflicts(f);
  merge(f);
}
} // namespace lamvil
