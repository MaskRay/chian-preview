//===- StrictFloats.cpp - Lower arithmetic with #pragma STDC FENV_ACCESS --===//
//
// The passes may remove, merge and move operations on floating-point numbers, as if rounding were fixed and nothing
// read the exception flags. In a body with Body::is_strict_fp, each operation is an inline asm instead, which has side
// effects and may access memory. So the order of operations and calls like fesetround() and fetestexcept() remains.
//
//===----------------------------------------------------------------------===//
#include "Lower/AsmConstraints.h"
#include "Lower/FunctionLowering.h"

namespace lamvil::hir {
using Operand = InlineAsm::Operand;

// Runs `text`, which reads `inputs` and writes `outputs`, and then returns the values of the outputs. The first input
// is in the register of the first output if that is_read.
SmallVector<OpId> FunctionLowering::strictAssembly(std::string_view text, std::vector<Operand> operands,
                                                   std::span<const OpId> inputs, std::span<const TypeId> outputs) {
  InlineAsm a;
  a.text = text, a.has_operands = true, a.save_size = asmSaveSize(m.target);
  const OpId block = newAsmBlock(operands.size(), a.save_size, true);
  auto slot = [&](size_t i) { return materialize({block, int64_t(16 * i)}); };
  size_t num_inputs = 0;
  for (size_t i = 0; i != operands.size(); ++i)
    if (operands[i].is_read)
      storeValue(inputs[num_inputs++], slot(i), 16);
  a.operands = std::move(operands);
  intrinsic(Intrinsic::InlineAsm, l.void_type, {block}, true, {}, m.assembly.size());
  m.assembly.push_back(std::move(a));
  SmallVector<OpId> results;
  for (size_t i = 0; i != outputs.size(); ++i)
    results.push_back(loadValue(outputs[i], slot(i), 16));
  return results;
}

// Returns false and fails if the operands are not float or double of x86-64.
bool FunctionLowering::hasStrict(TypeId type) {
  if (!m.target.isAArch64() && (type == l.f32 || type == l.f64))
    return true;
  l.fail("#pragma STDC FENV_ACCESS with this type or target");
  return false;
}

// `is_signaling`: a quiet NaN raises FE_INVALID, too.
OpId FunctionLowering::strictCompare(unsigned predicate, OpId a, OpId b, bool is_signaling) {
  if (!hasStrict(f[a].type))
    return undefined(l.i1);
  // ucomisd sets CF if a < b, ZF if a == b, and CF, ZF and PF if one is a NaN.
  const bool swaps = predicate == OLT || predicate == OLE || predicate == UGT || predicate == UGE;
  if (swaps)
    std::swap(a, b);
  const bool is_equal = predicate == OEQ, is_unequal = predicate == UNE;
  const char *const flag = predicate == OGT || predicate == OLT   ? "a"
                           : predicate == OGE || predicate == OLE ? "ae"
                           : predicate == ULT || predicate == UGT ? "b"
                           : predicate == ULE || predicate == UGE ? "be"
                           : is_equal || predicate == UEQ         ? "e"
                           : is_unequal || predicate == ONE       ? "ne"
                           : predicate == UNO                     ? "p"
                                                                  : "np";
  const bool is_double = f[a].type == l.f64;
  const uint32_t size = is_double ? 8 : 4;
  std::vector<Operand> operands{{.kind = Operand::Flag, .is_written = true, .size = 1, .name = flag}};
  SmallVector<TypeId, 2> types;
  types.push_back(l.i8);
  if (is_equal || is_unequal) {
    operands.push_back({.kind = Operand::Flag, .is_written = true, .size = 1, .name = is_equal ? "np" : "p"});
    types.push_back(l.i8);
  }
  const std::string first = std::to_string(operands.size()), second = std::to_string(operands.size() + 1);
  operands.insert(operands.end(), 2, {.kind = Operand::Vector, .is_read = true, .size = size});
  const std::string text =
      std::string(is_signaling ? "comis" : "ucomis") + (is_double ? "d %" : "s %") + second + ", %" + first;
  const OpId inputs[] = {a, b};
  const SmallVector<OpId> flags = strictAssembly(text, std::move(operands), inputs, types);
  const OpId r = flags.size() == 1 ? flags[0] : append(is_equal ? Opcode::And : Opcode::Or, l.i8, 0, flags);
  return append(Opcode::Trunc, l.i1, 0, {r});
}

// The operation `opc` on `v`, as append() would add it.
OpId FunctionLowering::strictFloat(Opcode opc, TypeId type, std::span<const OpId> v) {
  const TypeId from = f[v[0]].type;
  auto is_number = [&](TypeId t) { return m.types[t].kind == lamvil::TypeKind::Int; };
  auto run = [&](std::string_view text, TypeId to, OpId input, Operand::KindTy input_kind, Operand::KindTy kind) {
    const std::vector<Operand> operands{
        {.kind = kind, .is_written = true, .size = uint32_t(m.types[to].size)},
        {.kind = input_kind, .is_read = true, .size = uint32_t(m.types[f[input].type].size)}};
    return strictAssembly(text, operands, {&input, 1}, {&to, 1})[0];
  };
  switch (opc) {
  case Opcode::FAdd:
  case Opcode::FSub:
  case Opcode::FMul:
  case Opcode::FDiv: {
    if (!hasStrict(type))
      return undefined(type);
    const std::string name = opc == Opcode::FAdd   ? "adds"
                             : opc == Opcode::FSub ? "subs"
                             : opc == Opcode::FMul ? "muls"
                                                   : "divs";
    const uint32_t size = m.types[type].size;
    return strictAssembly(name + (type == l.f64 ? "d" : "s") + " %1, %0",
                          {{.kind = Operand::Vector, .is_read = true, .is_written = true, .size = size},
                           {.kind = Operand::Vector, .is_read = true, .size = size}},
                          v, {&type, 1})[0];
  }
  case Opcode::FPExt:
  case Opcode::FPTrunc:
    if (!hasStrict(type) || !hasStrict(from))
      return undefined(type);
    return run(opc == Opcode::FPExt ? "cvtss2sd %1, %0" : "cvtsd2ss %1, %0", type, v[0], Operand::Vector,
               Operand::Vector);
  case Opcode::SIToFP:
  case Opcode::UIToFP: {
    const unsigned width = m.types[from].bits;
    const bool is_signed = opc == Opcode::SIToFP;
    if (!hasStrict(type))
      return undefined(type);
    if (!is_number(from) || (width == 64 && !is_signed))
      break;
    OpId x = v[0];
    const TypeId wide = width < 32 || (width == 32 && is_signed) ? l.i32 : l.i64;
    if (wide != from)
      x = append(is_signed ? Opcode::SExt : Opcode::ZExt, wide, 0, {x});
    return run(type == l.f64 ? "cvtsi2sd %1, %0" : "cvtsi2ss %1, %0", type, x, Operand::General, Operand::Vector);
  }
  case Opcode::FPToSI:
  case Opcode::FPToUI: {
    const unsigned width = m.types[type].bits;
    const bool is_signed = opc == Opcode::FPToSI;
    if (!hasStrict(from))
      return undefined(type);
    if (!is_number(type) || (width == 64 && !is_signed))
      break;
    const TypeId wide = width < 32 || (width == 32 && is_signed) ? l.i32 : l.i64;
    const OpId x =
        run(from == l.f64 ? "cvttsd2si %1, %0" : "cvttss2si %1, %0", wide, v[0], Operand::Vector, Operand::General);
    return wide == type ? x : append(Opcode::Trunc, type, 0, {x});
  }
  default:
    break;
  }
  return fail("#pragma STDC FENV_ACCESS with this operation", type);
}
} // namespace lamvil::hir
