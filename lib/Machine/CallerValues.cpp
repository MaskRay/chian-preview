//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The caller's values of the callee-saved registers, during allocation only.
// As values that wait in their registers for the return, they make such a
// register cost what it does: a store and a reload of the caller's value.
// Without them it would look free, and a value that lives across a call which
// hardly ever runs would take one, for a push and a pop on every path.
//
// The code that saves the registers is LLVM's: prologue insertion finds out
// which of them the function writes. So what allocation did to keep the
// caller's values goes again.
//
//===----------------------------------------------------------------------===//

#include "Machine/RegAlloc.h"

namespace lamvil::mir {
void addCallerValues(MIFunction &f, ArrayRef<PhysReg> registers) {
  Block &entry = f.getEntry(), &exit = f.getExit();
  // Nothing to keep in a function that does not return.
  if (exit.ins.empty())
    return;
  RegUnits taken;
  for (const Block *b : {&entry, &exit})
    for (const Value *v : b->arguments)
      if (v->type.kind == Constraint::FixedReg)
        taken |= getUnits(v->type.reg);
  for (PhysReg reg : registers) {
    if (getUnits(reg).intersects(taken))
      continue;
    Value &v = entry.addArgument(Constraint::fixedReg(reg));
    exit.addArgument(Constraint::fixedReg(reg));
    for (BlockEdge *edge : exit.ins)
      edge->addOperand(&v);
  }
}

bool removeCallerValues(MIFunction &f, unsigned num_arguments, RegAllocTarget &target, CopyIntoRegister copy) {
  Block &entry = f.getEntry();
  // Everything that holds a caller's value: copies, slots, what is reloaded
  // from them and the arguments of joins.
  SetVector<Value *> held(entry.arguments.begin() + num_arguments, entry.arguments.end());
  if (held.empty())
    return true;
  SetVector<const StackObject *> slots;
  SetVector<Operation *> moves;
  DenseMap<const StackObject *, SmallVector<Operation *, 2>> reloads;
  ValueTransfer transfer;
  for (Block *b : f.blocks)
    for (Operation *op : b->operations)
      if (op->hasTrait(Trait::MayLoad) && target.classify(*op, transfer) && transfer.kind == ValueTransfer::SlotLoad)
        reloads[transfer.slot].push_back(op);
  for (unsigned i = 0; i != held.size(); ++i)
    for (Operand &use : held[i]->uses()) {
      if (BlockEdge *edge = use.getEdge()) {
        held.insert(edge->dest->arguments[use.number]);
        continue;
      }
      Operation &op = *use.getOperation();
      if (!target.classify(op, transfer))
        return false;
      auto move = find_if(transfer.moves, [&](std::pair<unsigned, unsigned> m) { return m.first == use.number; });
      if (move == transfer.moves.end())
        return false;
      moves.insert(&op);
      if (transfer.kind == ValueTransfer::Move)
        held.insert(op.results[move->second]);
      else if (slots.insert(transfer.slot))
        for (Operation *reload : reloads.lookup(transfer.slot)) {
          moves.insert(reload);
          held.insert(reload->results.begin(), reload->results.end());
        }
    }
  auto is_held = [&](const Value &v) { return held.contains(const_cast<Value *>(&v)); };
  // Of an exchange with another value the move of that one stays.
  for (Operation *op : moves) {
    if (!target.classify(*op, transfer) || transfer.moves.size() < 2)
      continue;
    for (auto [from, to] : transfer.moves) {
      Value &v = *op->operands[from]->get(), &moved = *op->results[to];
      if (!is_held(v))
        moved.replaceAllUsesWith(copy(*op, v, moved.type.reg));
    }
  }
  for (Block *b : f.blocks)
    removeBlockArguments(*b, is_held);
  for (Operation *op : reverse(moves))
    removeOperation(*op);
  return true;
}
} // namespace lamvil::mir
