//===- EvaluateBuiltin.cpp - The values of calls that the compiler knows --===//
#include "HIR/Evaluate.h"
#include <bit>

namespace lamvil::hir {
using Int = unsigned __int128;

unsigned classOf(FloatFormat format, Int v) {
  const SoftFloat f(format);
  if (f.isNaN(v))
    return v >> (format.precision - 2) & 1 ? QuietNaN : SignalingNaN;
  const unsigned classes = f.isInfinite(v) ? AnyInfinity
                           : f.isZero(v)   ? AnyZero
                           : f.isNormal(v) ? AnyNormal
                                           : AnySubnormal;
  return classes & (f.isNegative(v) ? AnyNegative : ~AnyNegative);
}

// `v`: of a type of `width` bits, without the bits above.
static bool foldInteger(Builtin id, Int v, unsigned width, Int second, Int &out) {
  const Int mask = width == 128 ? ~Int(0) : (Int(1) << width) - 1;
  auto leading = [&](Int x) {
    return (x >> 64 ? std::countl_zero(uint64_t(x >> 64)) : 64 + std::countl_zero(uint64_t(x))) - (128 - width);
  };
  auto trailing = [&] {
    return uint64_t(v) ? std::countr_zero(uint64_t(v)) : 64 + std::countr_zero(uint64_t(v >> 64));
  };
  auto ones = [&] { return std::popcount(uint64_t(v)) + std::popcount(uint64_t(v >> 64)); };
  auto rotate = [&](unsigned count) {
    count %= width;
    return count ? (v << count | v >> (width - count)) & mask : v;
  };
  const bool is_negative = v >> (width - 1) & 1;
  switch (id) {
  case Builtin::clz:
  case Builtin::clzl:
  case Builtin::clzll:
  case Builtin::clzs:
    out = leading(v);
    return v != 0;
  case Builtin::clzg:
    out = v ? leading(v) : second;
    return true;
  case Builtin::ctzg:
    out = v ? trailing() : second;
    return true;
  case Builtin::ctz:
  case Builtin::ctzl:
  case Builtin::ctzll:
  case Builtin::ctzs:
    out = trailing();
    return v != 0;
  case Builtin::ffs:
  case Builtin::ffsl:
  case Builtin::ffsll:
    out = v ? trailing() + 1 : 0;
    return true;
  case Builtin::clrsb:
  case Builtin::clrsbl:
  case Builtin::clrsbll: {
    const Int x = (is_negative ? ~v : v) & mask;
    out = (x ? leading(x) : width) - 1;
    return true;
  }
  case Builtin::popcount:
  case Builtin::popcountl:
  case Builtin::popcountll:
    out = ones();
    return true;
  case Builtin::parity:
  case Builtin::parityl:
  case Builtin::parityll:
    out = ones() & 1;
    return true;
  case Builtin::bswap16:
  case Builtin::bswap32:
  case Builtin::bswap64:
    out = __builtin_bswap64(uint64_t(v)) >> (64 - width);
    return true;
  case Builtin::bitreverse8:
  case Builtin::bitreverse16:
  case Builtin::bitreverse32:
  case Builtin::bitreverse64:
    out = 0;
    for (unsigned i = 0; i != width; ++i)
      out |= (v >> i & 1) << (width - 1 - i);
    return true;
  case Builtin::rotateleft8:
  case Builtin::rotateleft16:
  case Builtin::rotateleft32:
  case Builtin::rotateleft64:
    out = rotate(unsigned(second % width));
    return true;
  case Builtin::rotateright8:
  case Builtin::rotateright16:
  case Builtin::rotateright32:
  case Builtin::rotateright64:
    out = rotate(width - unsigned(second % width));
    return true;
  case Builtin::abs:
  case Builtin::labs:
  case Builtin::llabs:
    out = is_negative ? -v & mask : v;
    return true;
  case Builtin::isdigit:
    out = v >= '0' && v <= '9';
    return true;
  default:
    return false;
  }
}

static bool foldFloat(Builtin id, std::span<const ConstantValue> args, FloatFormat format, ConstantValue &out) {
  const SoftFloat f(format);
  const Int v = args[0].bits;
  switch (id) {
  case Builtin::fabs:
  case Builtin::fabsf:
  case Builtin::fabsl:
  case Builtin::fabsf128:
    out = {.kind = ConstantValue::Float, .bits = f.absolute(v)};
    return true;
  case Builtin::copysign:
  case Builtin::copysignf:
  case Builtin::copysignl:
    out = {.kind = ConstantValue::Float, .bits = f.absolute(v)};
    if (f.isNegative(args[1].bits))
      out.bits = f.negate(out.bits);
    return true;
  case Builtin::fmax:
  case Builtin::fmaxf:
  case Builtin::fmaxl:
  case Builtin::fmin:
  case Builtin::fminf:
  case Builtin::fminl: {
    const bool is_max = id == Builtin::fmax || id == Builtin::fmaxf || id == Builtin::fmaxl;
    const int order = f.compare(v, args[1].bits);
    // +0 is greater than -0.
    const bool is_second = order == 2 ? f.isNaN(v) : !order ? f.isNegative(v) == is_max : order == (is_max ? -1 : 1);
    out = {.kind = ConstantValue::Float, .bits = is_second ? args[1].bits : v};
    return true;
  }
  case Builtin::IsFPClass:
    out = {.bits = (classOf(format, v) & unsigned(args[1].bits)) != 0};
    return true;
  case Builtin::isunordered:
  case Builtin::islessgreater: {
    const int order = f.compare(v, args[1].bits);
    out = {.bits = id == Builtin::isunordered ? order == 2 : order == 1 || order == -1};
    return true;
  }
  case Builtin::signbit:
  case Builtin::signbitf:
  case Builtin::signbitl:
    out = {.bits = f.isNegative(v)};
    return true;
  case Builtin::isinf_sign:
    out = {.bits = !f.isInfinite(v) ? 0 : f.isNegative(v) ? ~Int(0) : 1};
    return true;
  default:
    return false;
  }
}

// The functions on elements for one integer of `type`.
static bool foldElementwise(Builtin id, std::span<const ConstantValue> args, QualType type, Int &out) {
  const bool is_signed = isSigned(type);
  const unsigned width = widthOf(type);
  const Int a = args[0].bits;
  if (id == Builtin::elementwise_abs) {
    out = is_signed && __int128(a) < 0 ? wrap(-a, type) : a;
    return true;
  }
  if (args.size() != 2)
    return false;
  const Int b = args[1].bits;
  const bool is_less = is_signed ? __int128(a) < __int128(b) : a < b, is_add = id == Builtin::elementwise_add_sat;
  switch (id) {
  case Builtin::elementwise_max:
    out = is_less ? b : a;
    return true;
  case Builtin::elementwise_min:
    out = is_less ? a : b;
    return true;
  case Builtin::elementwise_add_sat:
  case Builtin::elementwise_sub_sat: {
    out = wrap(is_add ? a + b : a - b, type);
    const Int max = ~Int(0) >> (128 - width + is_signed), min = is_signed ? ~max : 0;
    // The result is on the other side of `a` than `b` says.
    const bool is_up = is_signed && __int128(b) < 0 ? !is_add : is_add;
    const bool is_lower = is_signed ? __int128(out) < __int128(a) : out < a;
    if (b && is_lower == is_up)
      out = is_up ? max : min;
    return true;
  }
  default:
    return false;
  }
}

bool foldCall(Builtin id, std::span<const ConstantValue> args, std::span<const QualType> types, QualType result,
              ConstantValue &out) {
  if (args.empty())
    return false;
  for (const ConstantValue &a : args)
    if (a.kind != ConstantValue::Int && a.kind != ConstantValue::Float)
      return false;
  if (id == Builtin::fpclassify) {
    if (args.size() != 6 || args[5].kind != ConstantValue::Float)
      return false;
    const unsigned c = classOf(formatOf(types[5]), args[5].bits);
    out = args[c & AnyNaN ? 0 : c & AnyInfinity ? 1 : c & AnyNormal ? 2 : c & AnySubnormal ? 3 : 4];
    return true;
  }
  if (args[0].kind == ConstantValue::Float)
    return foldFloat(id, args, formatOf(types[0]), out);
  if (!types[0]->isInteger())
    return false;
  const unsigned width = widthOf(types[0]);
  const Int v = width == 128 ? args[0].bits : args[0].bits & ((Int(1) << width) - 1);
  out = {};
  if (foldElementwise(id, args, types[0], out.bits))
    return true;
  if (!foldInteger(id, v, width, args.size() > 1 ? args[1].bits : 0, out.bits))
    return false;
  out.bits = wrap(out.bits, result);
  return true;
}
} // namespace lamvil::hir
