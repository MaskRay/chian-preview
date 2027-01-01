//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Removing operations and block arguments whose values nothing needs: a mark
// and sweep. What has an effect is live, and so is everything it reads,
// through operands and through the edge operands that feed a live block
// argument. The rest goes, cycles of block arguments that only feed each
// other around a loop included.
//
//===----------------------------------------------------------------------===//

#include "Machine/Passes.h"

namespace lamvil::mir {
// Taking part in the state chain is a state operand other than the arbitrary
// state and the state of frame setup, a state result that is read, or only
// state results, which is a store. A reload, a load from the constant pool and
// the address of a stack slot have no effect; an ordinary load has.
bool hasEffect(const Operation &op) {
  if (op.results.empty() || op.hasTrait(Trait::Terminator | Trait::Keep | Trait::Unscheduled | Trait::Clobbers))
    return true;
  for (const Operand *o : op.operands) {
    const Value *v = o->get();
    if (!v || !v->type.isState() || isArbitrary(v))
      continue;
    if (!isFrameReady(v))
      return true;
  }
  unsigned num_states = 0;
  for (const Value *result : op.results) {
    if (!result->type.isState())
      continue;
    if (result->hasUses())
      return true;
    ++num_states;
  }
  return num_states == op.results.size();
}

bool removeDeadCode(MIFunction &f) {
  BitVector live_operations(f.getNumOperationIds());
  BitVector live_arguments(f.getNumValueIds());
  SmallVector<Value *, 32> pending;
  auto mark_operation = [&](Operation &op) {
    if (live_operations.test(op.id))
      return;
    live_operations.set(op.id);
    for (Operand *o : op.operands)
      pending.push_back(o->get());
  };
  // The arguments of the entry and the exit are the interface of the
  // function, and state arguments order blocks.
  for (Block *b : f.blocks) {
    for (Value *argument : b->arguments)
      if (b == &f.getEntry() || b == &f.getExit() || argument->type.isState())
        pending.push_back(argument);
    for (Operation *op : b->operations)
      if (hasEffect(*op))
        mark_operation(*op);
  }
  while (!pending.empty()) {
    Value *v = pending.pop_back_val();
    if (!v)
      continue;
    if (Operation *def = v->getDefiningOperation()) {
      mark_operation(*def);
      continue;
    }
    if (live_arguments.test(v->id))
      continue;
    live_arguments.set(v->id);
    for (BlockEdge *edge : cast<Block>(v->owner)->ins)
      pending.push_back(edge->operands[v->number]->get());
  }

  bool changed = false;
  SmallVector<Operation *, 16> dead;
  for (Block *b : f.blocks) {
    for (unsigned i = b->arguments.size(); i-- != 0;)
      if (!live_arguments.test(b->arguments[i]->id)) {
        removeBlockArgument(*b->arguments[i]);
        changed = true;
      }
    for (Operation *op : b->operations)
      if (!live_operations.test(op->id))
        dead.push_back(op);
  }
  // Their readers are dead too: every operand lets go before any result goes.
  for (Operation *op : dead)
    for (Operand *o : op->operands)
      o->set(nullptr);
  for (Operation *op : dead)
    removeOperation(*op);
  return changed || !dead.empty();
}
} // namespace lamvil::mir
