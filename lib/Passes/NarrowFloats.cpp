//===- NarrowFloats.cpp - Compute in float instead of double --------------===//
#include "Passes/OwnPasses.h"
#include "Passes/Simplify.h"
#include <array>
#include <cmath>

namespace lamvil {
bool NarrowFloats::isExtended(const Func &f, OpId v) const {
  return f[v].opc == Opcode::FPExt && m.types[f[f.operand(v, 0)].type].kind == TypeKind::Float;
}

// `v` as a value of type `t`, None if that has another value.
OpId NarrowFloats::narrow(Func &f, OpId v, TypeId t) const {
  if (isExtended(f, v))
    return f[f.operand(v, 0)].type == t ? f.operand(v, 0) : OpId::None;
  if (f[v].opc != Opcode::ConstFP || m.types[f[v].type].bits != 64 || m.types[t].bits != 32)
    return OpId::None;
  const double c = std::bit_cast<double>(f.constBits(v));
  const float n = float(c);
  return n == c && std::fpclassify(n) != FP_SUBNORMAL ? f.getConst(Opcode::ConstFP, t, std::bit_cast<uint32_t>(n))
                                                      : OpId::None;
}

// `op`: an FPTrunc.
bool NarrowFloats::narrowResult(Func &f, OpId op) {
  const OpId x = f.operand(op, 0);
  const Op def = f[op], inner = f[x];
  if (m.types[def.type].kind != TypeKind::Float || !f.hasOneUse(x))
    return false;
  // The second rounding to float changes nothing if the first has more than twice as many digits. x87 has too few for
  // double.
  const bool is_float = m.types[def.type].bits == 32;
  if (inner.opc == Opcode::Call) {
    const CallInfo &info = m.calls[inner.extra];
    const bool is_exact =
        info.kind == Intrinsic::Floor || info.kind == Intrinsic::Ceil || info.kind == Intrinsic::FTrunc;
    if ((!is_exact && !(is_float && info.kind == Intrinsic::Sqrt)) || info.writes)
      return false;
    const OpId from = narrow(f, f.operand(x, 0), def.type);
    if (from == OpId::None)
      return false;
    // The last operand is the callee.
    f.change(op, Opcode::Call, inner.flags, std::array{from, f.operand(x, 1)}, inner.extra);
    return true;
  }
  if (!is_float || (inner.opc != Opcode::FAdd && inner.opc != Opcode::FSub && inner.opc != Opcode::FMul &&
                    inner.opc != Opcode::FDiv))
    return false;
  const OpId a = narrow(f, f.operand(x, 0), def.type), b = narrow(f, f.operand(x, 1), def.type);
  if (a == OpId::None || b == OpId::None)
    return false;
  // More values are infinite in float.
  f.change(op, inner.opc, inner.flags & def.flags, std::array{a, b}, 0);
  return true;
}

bool NarrowFloats::narrowComparison(Func &f, OpId op) {
  const OpId x = f.operand(op, 0), y = f.operand(op, 1);
  if (!isExtended(f, x) && !isExtended(f, y))
    return false;
  const TypeId t = f[f.operand(isExtended(f, x) ? x : y, 0)].type;
  const OpId a = narrow(f, x, t), b = narrow(f, y, t);
  if (a == OpId::None || b == OpId::None)
    return false;
  f.change(op, Opcode::FCmp, f[op].flags, std::array{a, b}, 0);
  return true;
}

// `op`: an FNeg or a call of fabs. The sign changes before the extension.
bool NarrowFloats::narrowSign(Func &f, OpId op) {
  const OpId x = f.operand(op, 0);
  if (!isExtended(f, x))
    return false;
  const Op def = f[op];
  const OpId from = f.operand(x, 0);
  const OpId v = def.opc == Opcode::FNeg
                     ? f.insert(op, Opcode::FNeg, f[from].type, def.flags, {from})
                     : f.insert(op, Opcode::Call, f[from].type, def.flags, {from, f.operand(op, 1)}, def.extra);
  f.change(op, Opcode::FPExt, 0, std::array{v}, 0);
  return true;
}

bool NarrowFloats::run(Func &f) {
  bool has_extension = false;
  for (uint32_t i = f.num_args; i != f.numOps() && !has_extension; ++i)
    has_extension = f[OpId(i)].opc == Opcode::FPExt;
  if (!has_extension)
    return false;
  dt.require(f);
  bool changed = false;
  for (BlockId b : dt.rpo)
    for (OpId op : f.ops(b))
      switch (f[op].opc) {
      case Opcode::FPTrunc:
        // The operand may be an extension now.
        if (const OpId v = simplify(f, m, op); v != OpId::None)
          f.replaceAllUses(op, v), changed = true;
        else
          changed |= narrowResult(f, op);
        break;
      case Opcode::FCmp:
        changed |= narrowComparison(f, op);
        break;
      case Opcode::Call:
        if (m.calls[f[op].extra].kind != Intrinsic::FAbs)
          break;
        [[fallthrough]];
      case Opcode::FNeg:
        changed |= narrowSign(f, op);
        break;
      default:
        break;
      }
  if (changed)
    f.removeDead(m);
  return changed;
}
} // namespace lamvil
