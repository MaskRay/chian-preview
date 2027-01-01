//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// narrow values to the register classes of the operands that read them.
//
//===----------------------------------------------------------------------===//

#include "Machine/IdMap.h"
#include "Machine/Passes.h"

namespace lamvil::mir {
// Whether every register that v may get is one of Class.
static bool fitsClass(const Value &v, unsigned reg_class) {
  if (v.type.kind == Constraint::FixedReg)
    return contains(reg_class, v.type.reg);
  if (v.type.kind == Constraint::RegClass)
    return isSubClass(v.type.reg_class, reg_class);
  return true;
}

namespace {
// Where a value lives in its block, half-open, with the class it is narrowed
// to. A position is twice the index of an operation; a copy takes the odd one
// in front of its reader.
struct Range {
  int start, end;
  unsigned reg_class;
};
} // namespace

void constrainOperandClasses(MIFunction &f, MakeCopy copy, CopyRegisterClass copy_class, const RegUnits &unallocatable,
                             unsigned min_registers) {
  IdMap<int> positions(f.getNumOperationIds());
  for (Block *b : f.blocks) {
    SmallVector<Operation *, 32> operations(b->operations.begin(), b->operations.end());
    for (unsigned i = 0, e = operations.size(); i != e; ++i)
      positions[operations[i]] = 2 * i;
    int block_end = 2 * operations.size();
    SmallVector<Range, 16> ranges;

    // Where v lives in b; false if it lives beyond it.
    auto local_range = [&](const Value &v, Range &live) {
      if (v.owner == b)
        live.start = -1;
      else if (Operation *def = v.getDefiningOperation(); def && def->parent == b)
        live.start = positions.lookup(def);
      else
        return false;
      live.end = live.start + 1;
      for (Operand &use : v.uses()) {
        if (use.getReaderBlock() != b)
          return false;
        live.end = std::max(live.end, use.getOperation() ? positions.lookup(use.getOperation()) : block_end);
      }
      return true;
    };
    // The most ranges in registers of Class live at once at a position of live.
    auto most_live = [&](const Range &live, unsigned reg_class) {
      SmallVector<Range, 8> within;
      for (const Range &r : ranges)
        if (r.start < live.end && live.start < r.end && isSubClass(r.reg_class, reg_class))
          within.push_back(r);
      unsigned most = 0;
      for (const Range &r : within) {
        int position = std::max(r.start, live.start);
        most = std::max<unsigned>(
            most, count_if(within, [&](const Range &o) { return o.start <= position && position < o.end; }));
      }
      return most;
    };

    for (Operation *op : operations) {
      for (Operand *o : op->operands) {
        if (o->c.kind != Constraint::RegClass)
          continue;
        Value &v = *o->get();
        unsigned reg_class = o->c.reg_class;
        if (isArbitrary(&v) || fitsClass(v, reg_class))
          continue;
        unsigned home = copy_class(v);
        if (home == no_class || !isSubClass(reg_class, home))
          continue;
        unsigned allocatable =
            count_if(getMembers(reg_class), [&](PhysReg r) { return !getUnits(r).intersects(unallocatable); });
        Range live;
        live.reg_class = reg_class;
        if (v.type.kind == Constraint::RegClass && v.owner != f.blocks[0] && isSubClass(reg_class, v.type.reg_class) &&
            allocatable >= min_registers && local_range(v, live) && most_live(live, reg_class) < allocatable) {
          v.type.reg_class = reg_class;
          ranges.push_back(live);
          continue;
        }
        Value &fresh = copy(*op, v, reg_class);
        assert(fresh.type.kind == Constraint::RegClass && fresh.type.reg_class == reg_class &&
               "copy is not in the class asked for");
        o->set(&fresh);
        int position = positions.lookup(op);
        positions[fresh.getDefiningOperation()] = position - 1;
        ranges.push_back({position - 1, position, reg_class});
      }
    }
  }
}
} // namespace lamvil::mir
