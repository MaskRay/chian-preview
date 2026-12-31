//===- LowerExpect.cpp - __builtin_expect to flags of branches ------------===//
#include "Passes/OwnPasses.h"

using namespace lamvil;

void LowerExpect::setLikely(Func &f, OpId branch, bool is_true) {
  if (f[branch].opc == Opcode::CondBr)
    f[branch].flags = is_true ? LikelyTrue : LikelyFalse;
}

// For `a && b`, which is false if the block that tests a says so: an edge
// that brings another constant than the expected one is not likely.
void LowerExpect::markPhi(Func &f, OpId phi, uint64_t expected) {
  BlockId b = f[phi].block;
  for (uint32_t i = 0; i != f[phi].numOperands(); ++i) {
    OpId x = f.operand(phi, i);
    if (f[x].opc != Opcode::ConstInt || f.constBits(x) == expected)
      continue;
    BlockId pred = f.preds(b)[i];
    if (f.numSuccs(pred) == 2 && f.succs(pred)[0] != f.succs(pred)[1])
      setLikely(f, f.last(pred), f.succs(pred)[1] == b);
  }
}

void LowerExpect::run(Func &f) {
  for (uint32_t b = 0; b != f.numBlocks(); ++b)
    for (OpId op = f.first(BlockId(b)), next; op != OpId::None; op = next) {
      next = f.next(op);
      if (f[op].opc != Opcode::Call)
        continue;
      Intrinsic kind = m.calls[f[op].extra].kind;
      if (kind != Intrinsic::Expect && kind != Intrinsic::ExpectWithProbability)
        continue;
      OpId value = f.operand(op, 0);
      if (OpId c = f.operand(op, 1); f[c].opc == Opcode::ConstInt) {
        uint64_t expected = f.constBits(c);
        for (auto [user, k] : f.uses(op)) {
          if (f[user].opc == Opcode::CondBr)
            setLikely(f, user, expected & 1);
          if (f[user].opc != Opcode::ICmp || k || f[f.operand(user, 1)].opc != Opcode::ConstInt)
            continue;
          Pred p = getPred(f[user]);
          if (p != Pred::EQ && p != Pred::NE)
            continue;
          bool is_true = (expected == f.constBits(f.operand(user, 1))) == (p == Pred::EQ);
          for (auto [branch, _] : f.uses(user))
            setLikely(f, branch, is_true);
        }
        OpId x = value;
        while (f[x].opc == Opcode::ZExt || f[x].opc == Opcode::SExt)
          x = f.operand(x, 0);
        if (f[x].opc == Opcode::Phi)
          markPhi(f, x, expected & ((uint64_t(2) << (m.types[f[x].type].bits - 1)) - 1));
      }
      f.replaceAllUses(op, value);
      f.erase(op);
    }
}
