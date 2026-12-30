//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// What register allocation runs around its walk over the blocks: the register
// demand of each block, the split of values that live through a loop at its
// header, and the removal of spill stores into slots that hold the stored
// value already.
//
//===----------------------------------------------------------------------===//

#pragma once

#include "Machine/RegAlloc.h"

namespace lamvil::mir {
// The most registers of each bank that each block in a loop needs at once, by
// the number of the block; empty for a block outside of loops. A count may
// exceed the size of its bank.
struct RegisterPressure {
  // What the demand is counted in. They have to outlive this.
  ArrayRef<PressureBank> banks;
  std::vector<SmallVector<unsigned, 2>> blocks;
};

// Of the scheduled, unallocated f. The registers of the banks have to be
// disjoint.
RegisterPressure computeRegisterPressure(const MIFunction &f, const Liveness &live, const LoopTree &loops,
                                         ArrayRef<PressureBank> banks);

// A header argument that stands in for a value throughout a loop: v is what
// the edge into the loop passes it, the same bits.
struct CarriedValue {
  Value *v;
  const Loop *l;
};

// Give the values that a loop reads more often than it is entered a register
// of their own through the loop, as far as the demand of the loop leaves
// room: a new argument of the header that the entering edge passes the value
// and the other edges the argument, which the reads take from the header
// on. A value that is_rematerializable accepts gets a copy of its definition in
// front of the loop instead, in a loop that clobbers no register of its
// class, and where there is no room its reads in the loop take a memory form
// if the target has one. Loops with more than one entering edge
// are left alone. Pressure is that of the
// blocks in loops. Carried gets the new arguments, those of one value
// together in the order of its loops; returns whether f changed.
bool carryLoopInvariants(MIFunction &f, const Liveness &live, const RegisterPressure &pressure, const LoopTree &loops,
                         const BlockFrequencies &frequencies, RegAllocTarget &target,
                         function_ref<bool(const Value &)> is_rematerializable,
                         MapVector<Value *, CarriedValue> &carried);
} // namespace lamvil::mir
