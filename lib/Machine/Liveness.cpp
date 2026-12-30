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
  if (v.id + 1 >= blocks_begin.size())
    return false;
  return std::binary_search(blocks_of.begin() + blocks_begin[v.id], blocks_of.begin() + blocks_begin[v.id + 1],
                            2 * b.number + out);
}

// A use propagates backwards through the predecessors to the definition, each
// boundary of a value once. The uses are taken value by value, which needs one
// mark per boundary, and what they find is then put into the order of a walk
// up the function: the live values of a boundary are in the order in which
// that walk meets a use that makes them live there.
Liveness::Liveness(const MIFunction &f) {
  struct Use {
    Value *v;
    Block *b;
    bool at_end;
  };
  std::vector<Use> uses;
  unsigned num_values = f.getNumValueIds();
  unsigned num_blocks = f.getNumBlockNumbers();
  std::vector<unsigned> uses_begin(num_values + 1);
  auto add_use = [&](Value *v, Block *b, bool at_end) {
    if (!v || (!at_end && v->getBlock() == b) || isArbitrary(v))
      return;
    uses.push_back({v, b, at_end});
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
  std::vector<unsigned> by_value(uses.size());
  {
    std::vector<unsigned> next(uses_begin.begin(), uses_begin.end() - 1);
    for (unsigned i = 0, e = uses.size(); i != e; ++i)
      by_value[next[uses[i].v->id]++] = i;
  }

  // Per use, the boundaries that it makes its value live at, as in begin.
  std::vector<unsigned> found;
  std::vector<unsigned> found_begin(uses.size()), found_end(uses.size());
  // The last value, above 0, found live at each boundary.
  std::vector<unsigned> marks(2 * num_blocks);
  begin.assign(2 * num_blocks + 1, 0);
  SmallVector<Block *, 16> pending;
  for (unsigned id = 0; id != num_values; ++id)
    for (unsigned index : ArrayRef<unsigned>(by_value).slice(uses_begin[id], uses_begin[id + 1] - uses_begin[id])) {
      const Use &u = uses[index];
      Block *definition = u.v->getBlock();
      auto mark = [&](Block *b, bool out) {
        unsigned at = 2 * b->number + out;
        if (marks[at] == id + 1)
          return false;
        marks[at] = id + 1;
        ++begin[at + 1];
        found.push_back(at);
        return true;
      };
      auto add_predecessors = [&](Block *b) {
        for (BlockEdge *edge : b->ins)
          pending.push_back(edge->source);
      };
      found_begin[index] = found.size();
      if (u.at_end)
        pending.push_back(u.b);
      else if (mark(u.b, false))
        add_predecessors(u.b);
      while (!pending.empty()) {
        Block *current = pending.pop_back_val();
        if (mark(current, true) && current != definition && mark(current, false))
          add_predecessors(current);
      }
      found_end[index] = found.size();
    }

  // By boundary, in the order of the uses.
  for (unsigned i = 0; i != 2 * num_blocks; ++i)
    begin[i + 1] += begin[i];
  values.resize(found.size());
  std::vector<unsigned> next(begin.begin(), begin.end() - 1);
  for (unsigned i = 0, e = uses.size(); i != e; ++i)
    for (unsigned at = found_begin[i]; at != found_end[i]; ++at)
      values[next[found[at]]++] = uses[i].v;

  // By value, in the order of the blocks.
  blocks_begin.assign(num_values + 1, 0);
  for (const Value *v : values)
    ++blocks_begin[v->id + 1];
  for (unsigned i = 0; i != num_values; ++i)
    blocks_begin[i + 1] += blocks_begin[i];
  blocks_of.resize(values.size());
  next.assign(blocks_begin.begin(), blocks_begin.end() - 1);
  for (unsigned i = 0; i != 2 * num_blocks; ++i)
    for (const Value *v : get(i))
      blocks_of[next[v->id]++] = i;
}
