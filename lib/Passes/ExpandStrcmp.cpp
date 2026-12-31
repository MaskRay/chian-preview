//===- ExpandStrcmp.cpp - Compare with short strings without a call -------===//
#include "Passes/OwnPasses.h"
#include "Passes/Simplify.h"

namespace lamvil {
// How many bytes decide whether the other argument of `call` is `string`. 0 if
// it is no constant.
uint64_t ExpandStrcmp::numBytes(const Func &f, OpId call, OpId string) const {
  const std::optional<uint64_t> length = stringLength(f, m, string);
  if (!length)
    return 0;
  if (m.calls[f[call].extra].kind == Intrinsic::Strcmp)
    return *length + 1;
  const OpId limit = f.operand(call, 2);
  return f[limit].opc == Opcode::ConstInt ? std::min(*length + 1, f.constBits(limit)) : 0;
}

// Each byte is read after the ones before it were equal, as `x` may be shorter.
void ExpandStrcmp::expand(Func &f, OpId call, OpId x, OpId string, uint64_t num_bytes) {
  const uint32_t loc = f.attachments[call].loc;
  const TypeId i8 = m.getIntType(8), i1 = m.getIntType(1);
  const OpId yes = f.getConst(Opcode::ConstInt, i1, 1);
  auto add = [&](BlockId to, Opcode opc, TypeId type, unsigned flags, std::initializer_list<OpId> operands,
                 uint32_t extra = 0) {
    const OpId op = f.create(opc, type, flags, {operands.begin(), operands.size()}, extra);
    f.attachments[op].loc = loc;
    f.append(to, op);
    return op;
  };
  const uint8_t *bytes = constantData(f, m, string).data();
  BlockId b = f[call].block;
  const BlockId rest = f.splitBlock(call);
  // Whether the strings differ.
  const OpId phi = f.createPhi(i1, 0, num_bytes);
  f.attachments[phi].loc = loc;
  f.insertBefore(call, phi);
  while (f.hasUses(call)) {
    const OpId test = (*f.uses(call).begin()).user;
    if (getPred(f[test]) == Pred::EQ) {
      const OpId operands[] = {phi, yes};
      f.change(test, Opcode::Xor, 0, operands, 0);
    } else {
      f.replaceAllUses(test, phi);
      f.erase(test);
    }
  }
  f.erase(call);
  Edge edges[max_bytes];
  for (uint64_t i = 0; i != num_bytes; ++i) {
    OpId from = x;
    if (i)
      from = add(b, Opcode::GEP, f[x].type, InBounds, {x, f.getConst(Opcode::ConstInt, m.getIntType(64), i)}, 1);
    const OpId byte = add(b, Opcode::Load, i8, 0, {from});
    const OpId differs =
        add(b, Opcode::ICmp, i1, predFlags(Pred::NE), {byte, f.getConst(Opcode::ConstInt, i8, bytes[i])});
    edges[i] = {b, 0};
    if (i + 1 == num_bytes) {
      f.initOperand(phi, i, differs);
      add(b, Opcode::Br, void_type, 0, {});
      f.setSuccs(b, {&rest, 1});
      break;
    }
    f.initOperand(phi, i, yes);
    add(b, Opcode::CondBr, void_type, 0, {differs});
    const BlockId next = f.addBlock(), targets[] = {rest, next};
    const Edge to_next = {b, 1};
    f.setSuccs(b, targets);
    f.setPreds(next, {&to_next, 1});
    b = next;
  }
  f.setPreds(rest, {edges, num_bytes});
}

bool ExpandStrcmp::run(Func &f) {
  for (uint32_t b = 0; b != f.numBlocks(); ++b)
    for (OpId op : f.ops(BlockId(b)))
      if (f[op].opc == Opcode::Call)
        if (const Intrinsic kind = m.calls[f[op].extra].kind; kind == Intrinsic::Strcmp || kind == Intrinsic::Strncmp)
          calls.push(temp, op);
  bool changed = false;
  for (OpId call : calls) {
    OpId x = f.operand(call, 0), string = f.operand(call, 1);
    uint64_t n = numBytes(f, call, string);
    if (!n)
      std::swap(x, string), n = numBytes(f, call, string);
    if (!n || n > max_bytes || !isTestedForZero(f, call))
      continue;
    expand(f, call, x, string, n);
    changed = true;
  }
  if (changed)
    dt.of = nullptr;
  return changed;
}
} // namespace lamvil
