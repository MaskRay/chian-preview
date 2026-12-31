//===- Neon.cpp - The builtin functions behind arm_neon.h -----------------===//
#include "Front/Unit.h"

namespace lamvil::front {
namespace {
// Makes the vector operations that a builtin stands for.
struct Neon {
  Unit &u;
  const Cx &cx;
  std::string_view name;
  std::span<const NodeId> args;
  SourceLoc loc;
  // The element that the last argument of a function names.
  QualType element = {};
  bool is_signed = false, is_poly = false;

  bool readElement(__int128 code);
  // The constant args[i].
  bool number(size_t i, __int128 low, __int128 high, unsigned &value);

  unsigned width() const { return 8 * sizeOf(element); }
  QualType wide() const { return u.types.integer(2 * sizeOf(element), is_signed); }
  NodeId vector(NodeId e, QualType of) const {
    return u.nodes.cast(cx, e, u.types.vectorOf(of, sizeOf(cx.typeOf(e)) / sizeOf(of)));
  }
  NodeId with(NodeKind op, NodeId v, unsigned __int128 n) const {
    return u.nodes.vectorBinary(
        cx, op, v, u.nodes.splat(cx, u.nodes.constant(cx, n, cx.typeOf(v).element(), loc), cx.typeOf(v), loc), loc);
  }
  // By up to the width of the elements.
  NodeId shiftRight(NodeId v, unsigned n) const {
    if (n != 8 * sizeOf(cx.typeOf(v).element()))
      return with(NodeKind::Shr, v, n);
    return with(NodeKind::Shr, with(NodeKind::Shr, v, n - 1), isSigned(cx.typeOf(v).element()) ? 0 : 1);
  }
  NodeId converted(NodeId v, QualType to) const {
    return u.builtins.builtinNode(cx, Builtin::ConvertVector, u.types.vectorOf(to, cx.typeOf(v)->count), {&v, 1}, loc);
  }
  // args[from] and the next one as `count` elements: element i is number at(i) of both.
  template <class F> NodeId shuffled(size_t from, unsigned count, F at) const {
    SmallVector<NodeId> list{vector(args[from], element), vector(args[from + 1], element)};
    for (unsigned i = 0; i != count; ++i)
      list.push_back(u.nodes.constant(cx, at(i), u.types.intType(), loc));
    return u.builtins.shuffleVector(cx, list, loc);
  }
  // What args[0] points to, at any address.
  NodeId memory(QualType type) const {
    const QualType pointer = u.types.pointerTo(u.types.attributed(type, 1, /*may_alias=*/true));
    return u.nodes.dereference(cx, u.nodes.cast(cx, args[0], pointer), loc);
  }
  NodeId store(NodeId value) const {
    if (value == Bad)
      return Bad;
    return u.nodes.toVoid(cx, u.nodes.assign(cx, memory(cx.typeOf(value).unqualified()), value, loc));
  }
  NodeId make(Builtin id, QualType result);
};
} // namespace

bool Neon::readElement(__int128 code) {
  using enum TypeKind;
  static constexpr TypeKind kinds[] = {SChar, Short, Int, LongLong, UChar, UShort, ULongLong};
  const unsigned kind = unsigned(code) & 15;
  if (kind == 9 || kind == 10)
    element = u.types.get(kind == 9 ? Float : Double);
  else if (kind < std::size(kinds))
    element = u.types.get(TypeKind(unsigned(kinds[kind]) + (code & 16 && kind < 4)));
  else
    return cx.unsupported(loc, "this element of a NEON vector"), false;
  is_signed = isSigned(element), is_poly = kind >= 4 && kind < 8;
  return true;
}

bool Neon::number(size_t i, __int128 low, __int128 high, unsigned &value) {
  __int128 v;
  if (!u.constants.constantInteger(cx, args[i], v))
    return cx.failTo(loc, "argument to '" + std::string(name) + "' must be a constant integer");
  if (v < low || v > high)
    return cx.failTo(loc, "argument value " + std::to_string(int64_t(v)) + " is outside the valid range [" +
                              std::to_string(int64_t(low)) + ", " + std::to_string(int64_t(high)) + "]");
  value = unsigned(v);
  return true;
}

NodeId Neon::make(Builtin id, QualType result) {
  using enum Builtin;
  unsigned n = 0;
  if (name.find("_lane_") != name.npos) {
    const bool sets = result->isVector();
    const NodeId v = args[sets];
    const unsigned count = cx.typeOf(v)->count;
    if (!number(args.size() - 1, 0, count - 1, n))
      return Bad;
    if (!sets)
      return u.nodes.rvalue(cx, u.nodes.subscript(cx, v, u.nodes.constant(cx, n, u.types.intType(), loc), loc));
    SmallVector<NodeId> list{v, u.nodes.splat(cx, args[0], result, loc)};
    for (unsigned i = 0; i != count; ++i)
      list.push_back(u.nodes.constant(cx, i == n ? count : i, u.types.intType(), loc));
    return u.builtins.shuffleVector(cx, list, loc);
  }
  if (!number(args.size() - 1, 0, 63, n) || !readElement(n))
    return Bad;
  const unsigned bits = width();
  switch (id) {
  case __builtin_neon_vld1_v:
  case __builtin_neon_vld1q_v:
    return u.nodes.rvalue(cx, memory(result));
  case __builtin_neon_vld1_dup_v:
  case __builtin_neon_vld1q_dup_v:
    return u.nodes.splat(cx, u.nodes.rvalue(cx, memory(element)),
                         u.types.vectorOf(element, sizeOf(result) / sizeOf(element)), loc);
  case __builtin_neon_vst1_v:
  case __builtin_neon_vst1q_v:
    return store(args[1]);
  case __builtin_neon_vshl_n_v:
  case __builtin_neon_vshlq_n_v:
    return number(1, 0, bits - 1, n) ? with(NodeKind::Shl, vector(args[0], element), n) : Bad;
  case __builtin_neon_vshr_n_v:
  case __builtin_neon_vshrq_n_v:
    return number(1, 1, bits, n) ? shiftRight(vector(args[0], element), n) : Bad;
  case __builtin_neon_vsra_n_v:
  case __builtin_neon_vsraq_n_v:
    if (!number(2, 1, bits, n))
      return Bad;
    return u.nodes.vectorBinary(cx, NodeKind::Add, vector(args[0], element), shiftRight(vector(args[1], element), n),
                                loc);
  // Bits of the first operand stay where the shift moves none to.
  case __builtin_neon_vsli_n_v:
  case __builtin_neon_vsliq_n_v:
  case __builtin_neon_vsri_n_v:
  case __builtin_neon_vsriq_n_v: {
    const bool is_left = id == __builtin_neon_vsli_n_v || id == __builtin_neon_vsliq_n_v;
    if (!number(2, !is_left, bits - is_left, n))
      return Bad;
    const QualType type = u.types.integer(bits / 8, false);
    const NodeId old = vector(args[0], type), moved = vector(args[1], type);
    const uint64_t all = ~0ull >> (64 - bits), written = is_left ? all << n : n == bits ? 0 : all >> n;
    return u.nodes.vectorBinary(cx, NodeKind::Or, with(NodeKind::And, old, all & ~written),
                                is_left ? with(NodeKind::Shl, moved, n) : shiftRight(moved, n), loc);
  }
  case __builtin_neon_vshrn_n_v:
    return number(1, 1, bits, n) ? converted(shiftRight(vector(args[0], wide()), n), element) : Bad;
  case __builtin_neon_vmovn_v:
    return converted(vector(args[0], wide()), element);
  // These name the elements of the result.
  case __builtin_neon_vshll_n_v:
  case __builtin_neon_vmovl_v:
  case __builtin_neon_vmull_v: {
    if (is_poly)
      return cx.unsupported(loc, "a product of polynomials");
    const QualType narrow = u.types.integer(bits / 16, is_signed);
    const NodeId a = converted(vector(args[0], narrow), element);
    if (id == __builtin_neon_vmovl_v)
      return a;
    if (id == __builtin_neon_vmull_v)
      return u.nodes.vectorBinary(cx, NodeKind::Mul, a, converted(vector(args[1], narrow), element), loc);
    return number(1, 0, bits / 2 - 1, n) ? with(NodeKind::Shl, a, n) : Bad;
  }
  case __builtin_neon_vtst_v:
  case __builtin_neon_vtstq_v:
    return u.nodes.compareWithZero(
        cx, NodeKind::NotEqual,
        u.nodes.vectorBinary(cx, NodeKind::And, vector(args[0], element), vector(args[1], element), loc), loc);
  default:
    break;
  }
  const unsigned count = sizeOf(cx.typeOf(args[1])) / sizeOf(element);
  switch (id) {
  case __builtin_neon_vext_v:
  case __builtin_neon_vextq_v:
    return number(2, 0, count - 1, n) ? shuffled(0, count, [&](unsigned i) { return i + n; }) : Bad;
  // Both vectors of the result as one.
  case __builtin_neon_vzip_v:
  case __builtin_neon_vzipq_v:
    return store(shuffled(1, 2 * count, [&](unsigned i) { return i / 2 + i % 2 * count; }));
  case __builtin_neon_vuzp_v:
  case __builtin_neon_vuzpq_v:
    return store(shuffled(1, 2 * count, [&](unsigned i) { return i % count * 2 + i / count; }));
  default:
    return store(shuffled(1, 2 * count, [&](unsigned i) { return i % count / 2 * 2 + i / count + i % 2 * count; }));
  }
}

NodeId Builtins::neon(const Cx &cx, Builtin id, std::span<const NodeId> args, QualType result, SourceLoc loc) {
  const std::string_view name = builtinInfo(uint16_t(id)).name;
  if (!u.options.target.isAArch64())
    return cx.fail(loc, "'" + std::string(name) + "' needs target feature neon");
  const NodeId r = Neon{u, cx, name, args, loc}.make(id, result);
  return r == Bad || result->isVoid() ? r : u.nodes.cast(cx, r, result);
}
} // namespace lamvil::front
