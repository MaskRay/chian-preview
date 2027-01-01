//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "Machine/Passes.h"

using namespace lamvil;
using namespace lamvil::mir;

bool Liveness::isLive(const Block &b, const Value &v, bool out) const {
  const unsigned at = 2 * b.number + out;
  if (v.id + 1 >= blocks_begin.size() || at + 1 >= begin.size())
    return false;
  // The shorter list, as either can have thousands of elements.
  ArrayRef<Value *> live = get(at);
  ArrayRef<unsigned> boundaries = getBoundaries(v);
  return live.size() < boundaries.size() ? is_contained(live, &v) : is_contained(boundaries, at);
}

// A use propagates backwards through the predecessors to the definition, each
// boundary of a value once. The uses are taken value by value, which needs one
// mark per boundary, and what they find is then put into the order of a walk
// up the function: the live values of a boundary are in the order in which
// that walk meets a use that makes them live there.
Liveness::Liveness(const MIFunction &f, size_t max_size) {
  struct Use {
    Value *v;
    Block *b;
    bool at_end;
  };
  OwnedVec<Use> uses;
  unsigned num_values = f.getNumValueIds();
  unsigned num_blocks = f.getNumBlockNumbers();
  OwnedVec<unsigned> uses_begin;
  uses_begin.assign(num_values + 1, 0);
  auto add_use = [&](Value *v, Block *b, bool at_end) {
    if (!v || (!at_end && v->getBlock() == b) || isArbitrary(v))
      return;
    uses.push({v, b, at_end});
    ++uses_begin[v->id + 1];
  };
  // Every block: traps, closed cycles and disconnected parts too.
  for (Block *b : reverse(f.blocks)) {
    for (BlockEdge *edge : b->outs)
      for (Operand *o : edge->operands)
        add_use(o->get(), b, /*at_end=*/true);
    for (Operation *op : reverse(b->operations))
      for (Operand *o : op->operands)
        add_use(o->get(), b, /*at_end=*/false);
  }
  for (unsigned i = 0; i != num_values; ++i)
    uses_begin[i + 1] += uses_begin[i];
  OwnedVec<unsigned> by_value;
  by_value.extend(uses.size());
  {
    OwnedVec<unsigned> next;
    next.append({uses_begin.begin(), num_values});
    for (unsigned i = 0, e = uses.size(); i != e; ++i)
      by_value[next[uses[i].v->id]++] = i;
  }

  // Per use, the boundaries that it makes its value live at, as in begin.
  OwnedVec<unsigned> &found = blocks_of;
  blocks_begin.assign(num_values + 1, 0);
  OwnedVec<unsigned> found_begin, found_end;
  found_begin.extend(uses.size()), found_end.extend(uses.size());
  // The last value, above 0, found live at each boundary.
  OwnedVec<unsigned> marks;
  marks.assign(2 * num_blocks, 0);
  begin.assign(2 * num_blocks + 1, 0);
  SmallVector<Block *, 16> pending;
  for (unsigned id = 0; id != num_values; ++id) {
    for (unsigned index : ArrayRef<unsigned>(by_value).slice(uses_begin[id], uses_begin[id + 1] - uses_begin[id])) {
      const Use &u = uses[index];
      Block *definition = u.v->getBlock();
      // Inlined by force: a call for each boundary costs 1% of the time at -O2.
      auto mark = [&](Block *b, bool out) __attribute__((always_inline)) {
        unsigned at = 2 * b->number + out;
        if (marks[at] == id + 1)
          return false;
        marks[at] = id + 1;
        ++begin[at + 1];
        found.push(at);
        return true;
      };
      auto leave = [&](Block *b) __attribute__((always_inline)) {
        if (mark(b, true) && b != definition && mark(b, false))
          pending.push_back(b);
      };
      found_begin[index] = found.size();
      if (u.at_end)
        leave(u.b);
      else if (mark(u.b, false))
        pending.push_back(u.b);
      while (!pending.empty())
        for (BlockEdge *edge : pending.pop_back_val()->ins)
          leave(edge->source);
      found_end[index] = found.size();
    }
    if (found.size() > max_size)
      return;
    blocks_begin[id + 1] = found.size();
  }

  // By boundary, in the order of the uses.
  for (unsigned i = 0; i != 2 * num_blocks; ++i)
    begin[i + 1] += begin[i];
  values.extend(found.size());
  OwnedVec<unsigned> next;
  next.append({begin.begin(), 2 * num_blocks});
  for (unsigned i = 0, e = uses.size(); i != e; ++i)
    for (unsigned at = found_begin[i]; at != found_end[i]; ++at)
      values[next[found[at]]++] = uses[i].v;
}
