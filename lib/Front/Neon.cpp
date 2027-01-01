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
  // The element that the last argument of a function names, if `has_code`.
  QualType element = {};
  bool is_signed = false, is_poly = false, has_code = false;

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
  // Element `n` of `v`.
  NodeId lane(NodeId v, unsigned n) const {
    return u.nodes.rvalue(cx, u.nodes.subscript(cx, v, u.nodes.constant(cx, n, u.types.intType(), loc), loc));
  }
  NodeId zero(QualType vector) const {
    return u.nodes.splat(cx, u.nodes.constant(cx, 0, u.types.intType(), loc), vector, loc);
  }
  // A vector of `size` bytes with copies of element `n` of `v`.
  NodeId splatLane(NodeId v, unsigned n, unsigned size) const {
    const QualType type = cx.typeOf(v).unqualified();
    SmallVector<NodeId> list{v, zero(type)};
    for (unsigned i = 0; i != size / sizeOf(type.element()); ++i)
      list.push_back(u.nodes.constant(cx, n, u.types.intType(), loc));
    return u.builtins.shuffleVector(cx, list, loc);
  }
  // `v` with element `n` replaced.
  NodeId withLane(NodeId v, unsigned n, NodeId value) const {
    const QualType type = cx.typeOf(v).unqualified();
    SmallVector<NodeId> list{v, u.nodes.splat(cx, value, type, loc)};
    for (unsigned i = 0; i != type->count; ++i)
      list.push_back(u.nodes.constant(cx, i == n ? type->count : i, u.types.intType(), loc));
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
  NodeId typedLane(QualType result);
  NodeId compareElements();
  // The result of the instruction `word`, whose registers are 0.
  NodeId instruction(uint64_t word, QualType type, std::span<const NodeId> sources) const;
  NodeId singleInstruction(QualType result);
  NodeId reduce(QualType result);
  NodeId access(QualType result);
  NodeId lookUp(QualType result);
};

enum : uint8_t {
  // Elements without a sign set bit 29.
  Sign = 1,
  // The first source is also the destination.
  Tied = 2,
  // The last argument of the builtin names elements of twice the size.
  Long = 4,
  // The form for integers has no field for the size of the elements.
  Sizeless = 8,
  // Floating-point scalars have no form with this encoding.
  VectorOnly = 16,
  // A shift by an immediate operand.
  Left = 32,
  Right = 64,
  Swapped = 128,
};
struct InstructionInfo {
  std::string_view name;
  // The encodings for vectors of 64 bits with the smallest elements, or 0.
  uint32_t integer, floating;
  uint8_t flags;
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

// The builtins that are one instruction, without q, lanes and types in their names. Scalars use the same encodings with
// bits 28 and 30.
constexpr InstructionInfo instructions[] = {
    {"vabd", 0x0e207400, 0x2ea0d400, Sign},
    {"vabs", 0x0e20b800, 0x0ea0f800, VectorOnly},
    {"vaesd", 0x4e285800, 0, Tied | Sizeless},
    {"vaese", 0x4e284800, 0, Tied | Sizeless},
    {"vaesimc", 0x4e287800, 0, Sizeless},
    {"vaesmc", 0x4e286800, 0, Sizeless},
    {"vbsl", 0x2e601c00, 0, Tied | Sizeless},
    {"vcadd", 0, 0x2e80e400, 0},
    {"vcage", 0, 0x2e20ec00, 0},
    {"vcagt", 0, 0x2ea0ec00, 0},
    {"vcale", 0, 0x2e20ec00, Swapped},
    {"vcalt", 0, 0x2ea0ec00, Swapped},
    {"vcls", 0x0e204800, 0, 0},
    {"vclz", 0x2e204800, 0, 0},
    {"vcmla", 0, 0x2e80c400, Tied},
    {"vcnt", 0x0e205800, 0, Sizeless},
    {"vdot", 0x0e809400, 0, Sign | Tied | Sizeless},
    {"vfma", 0, 0x0e20cc00, Tied | VectorOnly},
    {"vhadd", 0x0e200400, 0, Sign},
    {"vhsub", 0x0e202400, 0, Sign},
    {"vmax", 0x0e206400, 0x0e20f400, Sign | VectorOnly},
    {"vmaxnm", 0, 0x0e20c400, VectorOnly},
    {"vmin", 0x0e206c00, 0x0ea0f400, Sign | VectorOnly},
    {"vminnm", 0, 0x0ea0c400, VectorOnly},
    {"vmul", 0x2e209c00, 0, 0},
    {"vmulx", 0, 0x0e20dc00, 0},
    {"vpadal", 0x0e206800, 0, Sign | Tied | Long},
    {"vpadd", 0x0e20bc00, 0x2e20d400, 0},
    {"vpaddl", 0x0e202800, 0, Sign | Long},
    {"vpmax", 0x0e20a400, 0x2e20f400, Sign},
    {"vpmaxnm", 0, 0x2e20c400, 0},
    {"vpmin", 0x0e20ac00, 0x2ea0f400, Sign},
    {"vpminnm", 0, 0x2ea0c400, 0},
    {"vqabs", 0x0e207800, 0, 0},
    {"vqadd", 0x0e200c00, 0, Sign},
    {"vqdmlal", 0x0e209000, 0, Tied | Long},
    {"vqdmlsl", 0x0e20b000, 0, Tied | Long},
    {"vqdmulh", 0x0e20b400, 0, 0},
    {"vqdmull", 0x0e20d000, 0, Long},
    {"vqmovn", 0x0e214800, 0, Sign},
    {"vqmovun", 0x2e212800, 0, 0},
    {"vqneg", 0x2e207800, 0, 0},
    {"vqrdmlah", 0x2e008400, 0, Tied},
    {"vqrdmlsh", 0x2e008c00, 0, Tied},
    {"vqrdmulh", 0x2e20b400, 0, 0},
    {"vqrshl", 0x0e205c00, 0, Sign},
    {"vqrshrn", 0x0f009c00, 0, Sign | Right},
    {"vqrshrun", 0x2f008c00, 0, Right},
    {"vqshl", 0x0e204c00, 0, Sign},
    {"vqshl", 0x0f007400, 0, Sign | Left},
    {"vqshlu", 0x2f006400, 0, Left},
    {"vqshrn", 0x0f009400, 0, Sign | Right},
    {"vqshrun", 0x2f008400, 0, Right},
    {"vqsub", 0x0e202c00, 0, Sign},
    {"vrax1", 0xce608c00, 0, Sizeless},
    {"vrbit", 0x2e605800, 0, Sizeless},
    {"vrecpe", 0x0ea1c800, 0x0ea1d800, Sizeless},
    {"vrecps", 0, 0x0e20fc00, 0},
    {"vrecpx", 0, 0x0ea1f800, 0},
    {"vrhadd", 0x0e201400, 0, Sign},
    {"vrnd", 0, 0x0ea19800, VectorOnly},
    {"vrnd32x", 0, 0x2e21e800, VectorOnly},
    {"vrnd32z", 0, 0x0e21e800, VectorOnly},
    {"vrnd64x", 0, 0x2e21f800, VectorOnly},
    {"vrnd64z", 0, 0x0e21f800, VectorOnly},
    {"vrnda", 0, 0x2e218800, VectorOnly},
    {"vrndi", 0, 0x2ea19800, VectorOnly},
    {"vrndm", 0, 0x0e219800, VectorOnly},
    {"vrndn", 0, 0x0e218800, VectorOnly},
    {"vrndp", 0, 0x0ea18800, VectorOnly},
    {"vrndx", 0, 0x2e219800, VectorOnly},
    {"vrshl", 0x0e205400, 0, Sign},
    {"vrshr", 0x0f002400, 0, Sign | Right},
    {"vrsqrte", 0x2ea1c800, 0x2ea1d800, Sizeless},
    {"vrsqrts", 0, 0x0ea0fc00, 0},
    {"vrsra", 0x0f003400, 0, Sign | Tied | Right},
    {"vsha1c", 0x5e000000, 0, Tied | Sizeless},
    {"vsha1m", 0x5e002000, 0, Tied | Sizeless},
    {"vsha1p", 0x5e001000, 0, Tied | Sizeless},
    {"vsha1su0", 0x5e003000, 0, Tied | Sizeless},
    {"vsha1su1", 0x5e281800, 0, Tied | Sizeless},
    {"vsha256h", 0x5e004000, 0, Tied | Sizeless},
    {"vsha256h2", 0x5e005000, 0, Tied | Sizeless},
    {"vsha256su0", 0x5e282800, 0, Tied | Sizeless},
    {"vsha256su1", 0x5e006000, 0, Tied | Sizeless},
    {"vsha512h", 0xce608000, 0, Tied | Sizeless},
    {"vsha512h2", 0xce608400, 0, Tied | Sizeless},
    {"vsha512su0", 0xcec08000, 0, Tied | Sizeless},
    {"vsha512su1", 0xce608800, 0, Tied | Sizeless},
    {"vshl", 0x0e204400, 0, Sign},
    {"vsqadd", 0x2e203800, 0, Tied},
    {"vsqrt", 0, 0x2ea1f800, VectorOnly},
    {"vuqadd", 0x0e203800, 0, Tied},
};

NodeId Neon::instruction(uint64_t word, QualType type, std::span<const NodeId> sources) const {
  SmallVector<NodeId> list{u.nodes.constant(cx, word, u.types.integer(8, false), loc)};
  for (const NodeId e : sources) {
    if (e == Bad)
      return Bad;
    list.push_back(e);
  }
  return u.builtins.builtinNode(cx, Builtin::NeonInstruction, type, list, loc);
}

// A builtin of the table, or a conversion.
NodeId Neon::singleInstruction(QualType result) {
  const bool is_scalar = !result->isVector();
  std::string_view op = name.substr(name.find("_v") + 1);
  const bool has_lane = op.find("_lane") != op.npos, has_shift = op.find("_n_") != op.npos;
  // Conversions have the letter of the rounding mode and types in their names.
  const bool is_conversion = op.starts_with("vcvt");
  op = op.substr(0, op.find('_'));
  if (is_scalar || op.ends_with('q'))
    op.remove_suffix(1);
  const size_t count = args.size() - has_code - has_lane - has_shift;
  unsigned bits = is_scalar ? 8 * sizeOf(result) : width(), size = sizeOf(result);
  for (const NodeId e : args.first(count - has_lane)) {
    size = std::min<unsigned>(size, sizeOf(cx.typeOf(e)));
    if (is_scalar)
      bits = std::min<unsigned>(bits, 8 * sizeOf(cx.typeOf(e)));
  }
  InstructionInfo info = {};
  bool is_float = element->isFloat();
  if (is_conversion) {
    const bool to_float = is_scalar ? result->isFloat() : name.find("_f") != name.npos;
    if (is_scalar && !to_float)
      is_signed = isSigned(result);
    const char mode = op.size() == 5 ? op[4] : 0;
    info.integer = has_shift     ? to_float ? 0x0f00e400 : 0x0f00fc00
                   : to_float    ? 0x0e21d800
                   : mode == 'a' ? 0x0e21c800
                   : mode == 'n' ? 0x0e21a800
                   : mode == 'm' ? 0x0e21b800
                   : mode == 'p' ? 0x0ea1a800
                                 : 0x0ea1b800;
    info.flags = Sign | Sizeless | (has_shift ? Right : 0);
    if (bits == 64 && !has_shift)
      info.integer |= 1 << 22;
    is_float = false;
  } else {
    for (const InstructionInfo &i : instructions)
      if (i.name == op && bool(i.flags & (Left | Right)) == has_shift)
        info = i;
  }
  const uint8_t flags = info.flags;
  if (!info.integer || !info.floating)
    is_float = !info.integer;
  uint64_t word = is_float ? info.floating : info.integer;
  if (!word)
    return cx.unsupported(loc, "'" + std::string(name) + "'");
  if (flags & Long && !is_scalar)
    bits /= 2;
  if (flags & (Left | Right)) {
    unsigned n;
    if (!number(count, flags & Right ? 1 : 0, flags & Right ? bits : bits - 1, n))
      return Bad;
    word |= (flags & Right ? 2 * bits - n : bits + n) << 16;
  } else if (is_float) {
    word |= uint32_t(bits == 64) << 22;
  } else if (!(flags & Sizeless)) {
    word |= uint32_t(std::countr_zero(bits / 8)) << 22;
  }
  if (flags & Sign && !is_float && !is_signed)
    word |= 1 << 29;
  // The angle that a factor is rotated by, in multiples of 90 degrees: FCADD has 1 and 3.
  if (const size_t at = name.find("_rot"); at != name.npos) {
    const unsigned turns = name[at + 4] == '9' ? 1 : name[at + 4] == '1' ? 2 : 3;
    word |= op == "vcadd" ? (turns == 3) << 12 : turns << 11;
  }
  if (flags & Tied)
    word |= 1ull << 32;
  // The saturating instructions set FPSR.QC.
  if (op == "vuqadd" || op == "vsqadd" || op.starts_with("vq"))
    word |= 1ull << 33;

  // A single element, which is also what a vector of one has.
  const bool is_one = is_scalar || (size == 8 && bits == 64 && (is_float || is_conversion || !(flags & Sizeless)));
  // Without an instruction for it, vectors with copies of it, so that the other elements raise no exceptions.
  const bool has_copies = is_one && is_float && flags & VectorOnly;
  if (is_one && !has_copies)
    word |= 5 << 28;
  else if (has_copies ? bits == 64 : size == 16)
    word |= 1 << 30;
  const unsigned scalar_size = has_copies && bits == 64 ? 16 : 8;
  SmallVector<NodeId> sources;
  for (size_t i = 0; i != count; ++i) {
    NodeId e = args[i];
    const QualType type = cx.typeOf(e).unqualified();
    if (has_lane && i == count - 1) {
      const QualType part = is_scalar ? type.element() : element;
      unsigned n;
      e = vector(e, part);
      if (!number(count, 0, cx.typeOf(e)->count - 1, n))
        return Bad;
      e = splatLane(e, n, is_one ? scalar_size : sizeOf(result));
    } else if (!type->isVector()) {
      e = u.nodes.splat(cx, e, u.types.vectorOf(type, scalar_size / sizeOf(type)), loc);
    } else if (has_copies) {
      e = splatLane(vector(e, element), 0, 16);
    }
    sources.push_back(e);
  }
  if (flags & Swapped)
    std::swap(sources[0], sources[1]);
  const QualType part = is_scalar ? result : element;
  const unsigned bytes = is_one ? scalar_size : sizeOf(result);
  const NodeId r = instruction(word, u.types.vectorOf(part, bytes / sizeOf(part)), sources);
  if (is_scalar)
    return lane(r, 0);
  return has_copies ? splatLane(r, 0, 8) : r;
}

// vaddv, vmaxv and the like of a vector, and vpadd and the like of two elements, which are instructions with a scalar
// result.
NodeId Neon::reduce(QualType result) {
  const QualType type = cx.typeOf(args[0]).unqualified();
  element = type.element(), is_signed = isSigned(element);
  const unsigned bits = width();
  const bool is_float = element->isFloat(), is_two = type->count == 2;
  const std::string_view op = name.substr(name.find("_v") + 2);
  const bool is_add = op.find("add") != op.npos, is_max = op.find("max") != op.npos, is_long = op.starts_with("addl");
  const uint32_t size = is_float ? uint32_t(bits == 64) << 22 : uint32_t(std::countr_zero(bits / 8)) << 22;
  const uint32_t whole = uint32_t(sizeOf(type) == 16) << 30;
  // The name has its type: vaddv_u8.
  const uint32_t sign = name[name.rfind('_') + 1] == 'u' ? 1 << 29 : 0;
  NodeId v = args[0];
  uint32_t word;
  if (is_float) {
    const bool is_number = op.find("nm") != op.npos;
    const uint32_t code = is_add ? 0xd800 : is_number ? 0xc800 : 0xf800, min = is_add || is_max ? 0 : 1 << 23;
    if (is_add && !is_two) {
      const NodeId sources[] = {v, zero(type)};
      v = instruction(0x6e20d400, type, sources);
    }
    word = (is_two || is_add ? 0x7e300000 : 0x6e300000) | code | min | size;
  } else if (is_long) {
    word = (is_two ? 0x0e202800 : 0x0e303800) | sign | size | whole;
  } else if (is_add && bits == 64) {
    word = 0x5ef1b800;
  } else if (is_two) {
    const NodeId sources[] = {v, zero(type)};
    word = is_add ? 0x0e20bc00 : (is_max ? 0x0e20a400 : 0x0e20ac00) | sign;
    return lane(instruction(word | size, type, sources), 0);
  } else {
    word = (is_add ? 0x0e31b800 : (is_max ? 0x0e30a800 : 0x0e31a800) | sign) | size | whole;
  }
  const QualType part = result.unqualified();
  return lane(instruction(word, u.types.vectorOf(part, 8 / sizeOf(part)), {&v, 1}), 0);
}

// vld2 to vld4 and vst2 to vst4, and the forms with _x2 to _x4 of vld1 and vst1.
NodeId Neon::access(QualType result) {
  const bool is_load = name.find("_vld") != name.npos, is_whole = name.find("q_") != name.npos;
  const QualType type = u.types.vectorOf(element, (is_whole ? 16 : 8) / sizeOf(element));
  unsigned form = hir::NeonWhole, lane = 0, count = name[name.find("_v") + 4] - '0';
  if (const size_t at = name.find("_x"); at != name.npos)
    form = hir::NeonConsecutive, count = name[at + 2] - '0';
  else if (name.find("_dup") != name.npos)
    form = hir::NeonCopies;
  else if (name.find("_lane") != name.npos)
    form = hir::NeonLane;
  if (form == hir::NeonLane && !number(args.size() - 2, 0, type->count - 1, lane))
    return Bad;
  SmallVector<NodeId> list;
  for (const unsigned i : {form, lane, count})
    list.push_back(u.nodes.constant(cx, i, u.types.intType(), loc));
  list.push_back(u.nodes.cast(cx, args[0], u.types.pointerTo(type)));
  if (is_load)
    list.push_back(args[1]);
  if (!is_load || form == hir::NeonLane)
    for (unsigned i = 0; i != count; ++i)
      list.push_back(vector(args[i + 1 + is_load], element));
  return u.builtins.builtinNode(cx, is_load ? Builtin::NeonLoad : Builtin::NeonStore, result, list, loc);
}

// vtbl, vtbx, vqtbl and vqtbx.
NodeId Neon::lookUp(QualType result) {
  const bool keeps = name.find("tbx") != name.npos;
  SmallVector<NodeId> list{u.nodes.constant(cx, keeps, u.types.intType(), loc)};
  for (const NodeId e : args.first(args.size() - 1))
    list.push_back(e);
  return u.builtins.builtinNode(cx, Builtin::NeonTable, result, list, loc);
}

// vget_lane, vset_lane and vdup_lane, whose names end with the type of the element.
NodeId Neon::typedLane(QualType result) {
  const bool sets = result->isVector();
  unsigned n;
  if (!number(args.size() - 1, 0, cx.typeOf(args[sets])->count - 1, n))
    return Bad;
  return sets ? withLane(args[1], n, args[0]) : lane(args[0], n);
}

// vceq, vcge, vcgt, vcle and vclt of scalars, and of vectors and scalars with 0: all bits of an element are set if it
// holds.
NodeId Neon::compareElements() {
  using enum NodeKind;
  const std::string_view op = name.substr(name.find("_vc") + 3);
  const NodeKind kind = op.starts_with("eq")   ? Equal
                        : op.starts_with("ge") ? GreaterEqual
                        : op.starts_with("gt") ? Greater
                        : op.starts_with("le") ? LessEqual
                                               : Less;
  const NodeId a = vector(args[0], element);
  if (op[2] != 'z')
    return u.nodes.vectorBinary(cx, kind, a, vector(args[1], element), loc);
  return u.nodes.vectorBinary(cx, kind, a, zero(cx.typeOf(a)), loc);
}

NodeId Neon::make(Builtin id, QualType result) {
  using enum Builtin;
  unsigned n = 0;
  if (!name.ends_with("_v") && name.find("_lane") != name.npos &&
      (name.find("_vget") != name.npos || name.find("_vset") != name.npos || name.find("_vdup") != name.npos))
    return typedLane(result);
  has_code = name.ends_with("_v") || (result->isVector() && cx.typeOf(args.back())->isInteger());
  if (!has_code) {
    if (args.size() == 1 && cx.typeOf(args[0])->isVector() && !result->isVector())
      return reduce(result);
    // A scalar is a vector of one element.
    element = cx.typeOf(args[0]).unqualified();
    if (element->isVector())
      element = element.element();
    is_signed = element->isInteger() && isSigned(element);
  } else if (!number(args.size() - 1, 0, 63, n) || !readElement(n)) {
    return Bad;
  }
  const unsigned bits = width();
  switch (id) {
  case __builtin_neon_vld1_v:
  case __builtin_neon_vld1q_v:
    return u.nodes.rvalue(cx, memory(result));
  case __builtin_neon_vld1_dup_v:
  case __builtin_neon_vld1q_dup_v:
    return u.nodes.splat(cx, u.nodes.rvalue(cx, memory(element)),
                         u.types.vectorOf(element, sizeOf(result) / sizeOf(element)), loc);
  case __builtin_neon_splat_lane_v:
  case __builtin_neon_splat_laneq_v:
  case __builtin_neon_splatq_lane_v:
  case __builtin_neon_splatq_laneq_v: {
    const NodeId v = vector(args[0], element);
    return number(1, 0, cx.typeOf(v)->count - 1, n) ? splatLane(v, n, sizeOf(result)) : Bad;
  }
  case __builtin_neon_vld1_lane_v:
  case __builtin_neon_vld1q_lane_v: {
    const NodeId v = vector(args[1], element);
    return number(2, 0, cx.typeOf(v)->count - 1, n) ? withLane(v, n, u.nodes.rvalue(cx, memory(element))) : Bad;
  }
  case __builtin_neon_vst1_lane_v:
  case __builtin_neon_vst1q_lane_v: {
    const NodeId v = vector(args[1], element);
    return number(2, 0, cx.typeOf(v)->count - 1, n) ? store(lane(v, n)) : Bad;
  }
  case __builtin_neon_vst1_v:
  case __builtin_neon_vst1q_v:
    return store(args[1]);
  case __builtin_neon_vshl_n_v:
  case __builtin_neon_vshlq_n_v:
  case __builtin_neon_vshld_n_s64:
  case __builtin_neon_vshld_n_u64:
    return number(1, 0, bits - 1, n) ? with(NodeKind::Shl, vector(args[0], element), n) : Bad;
  case __builtin_neon_vshr_n_v:
  case __builtin_neon_vshrq_n_v:
  case __builtin_neon_vshrd_n_s64:
  case __builtin_neon_vshrd_n_u64:
    return number(1, 1, bits, n) ? shiftRight(vector(args[0], element), n) : Bad;
  case __builtin_neon_vsra_n_v:
  case __builtin_neon_vsraq_n_v:
  case __builtin_neon_vsrad_n_s64:
  case __builtin_neon_vsrad_n_u64:
    if (!number(2, 1, bits, n))
      return Bad;
    return u.nodes.vectorBinary(cx, NodeKind::Add, vector(args[0], element), shiftRight(vector(args[1], element), n),
                                loc);
  // Bits of the first operand stay where the shift moves none to.
  case __builtin_neon_vsli_n_v:
  case __builtin_neon_vsliq_n_v:
  case __builtin_neon_vslid_n_s64:
  case __builtin_neon_vslid_n_u64:
  case __builtin_neon_vsri_n_v:
  case __builtin_neon_vsriq_n_v:
  case __builtin_neon_vsrid_n_s64:
  case __builtin_neon_vsrid_n_u64: {
    const bool is_left = name.find("_vsli") != name.npos;
    if (!number(2, !is_left, bits - is_left, n))
      return Bad;
    const QualType type = u.types.integer(bits / 8, false);
    const NodeId old = vector(args[0], type), moved = vector(args[1], type);
    const uint64_t all = ~0ull >> (64 - bits), written = is_left ? all << n : n == bits ? 0 : all >> n;
    return u.nodes.vectorBinary(cx, NodeKind::Or, with(NodeKind::And, old, all & ~written),
                                is_left ? with(NodeKind::Shl, moved, n) : shiftRight(moved, n), loc);
  }
  // The high halves of sums and differences, and of elements that are shifted. The forms with r round.
  case __builtin_neon_vaddhn_v:
  case __builtin_neon_vraddhn_v:
  case __builtin_neon_vsubhn_v:
  case __builtin_neon_vrsubhn_v:
  case __builtin_neon_vshrn_n_v:
  case __builtin_neon_vrshrn_n_v: {
    const bool is_shift = id == __builtin_neon_vshrn_n_v || id == __builtin_neon_vrshrn_n_v;
    const bool is_sum = id == __builtin_neon_vaddhn_v || id == __builtin_neon_vraddhn_v;
    n = bits;
    if (is_shift && !number(1, 1, bits, n))
      return Bad;
    const QualType type = u.types.integer(bits / 4, false);
    NodeId v = vector(args[0], type);
    if (!is_shift)
      v = u.nodes.vectorBinary(cx, is_sum ? NodeKind::Add : NodeKind::Sub, v, vector(args[1], type), loc);
    if (name.find("_vr") != name.npos)
      v = with(NodeKind::Add, v, 1ull << (n - 1));
    return converted(with(NodeKind::Shr, v, n), element);
  }
  case __builtin_neon_vaddd_s64:
  case __builtin_neon_vaddd_u64:
  case __builtin_neon_vsubd_s64:
  case __builtin_neon_vsubd_u64: {
    const bool is_sum = id == __builtin_neon_vaddd_s64 || id == __builtin_neon_vaddd_u64;
    const QualType type = u.types.integer(8, false);
    return u.nodes.vectorBinary(cx, is_sum ? NodeKind::Add : NodeKind::Sub, vector(args[0], type),
                                vector(args[1], type), loc);
  }
  case __builtin_neon_vnegd_s64: {
    const QualType type = u.types.vectorOf(u.types.integer(8, false), 1);
    return u.nodes.vectorBinary(cx, NodeKind::Sub, zero(type), vector(args[0], type.element()), loc);
  }
  // Sums of polynomials.
  case __builtin_neon_vadd_v:
  case __builtin_neon_vaddq_v:
    return u.nodes.vectorBinary(cx, NodeKind::Xor, args[0], args[1], loc);
  case __builtin_neon_vaddq_p128:
    return u.nodes.binary(cx, NodeKind::Xor, args[0], args[1], loc);
  case __builtin_neon_vldrq_p128:
    return u.nodes.rvalue(cx, memory(result));
  case __builtin_neon_vstrq_p128:
    return store(args[1]);
  case __builtin_neon_vmull_p64: {
    const QualType half = u.types.integer(8, false);
    const NodeId sources[] = {vector(args[0], half), vector(args[1], half)};
    return lane(vector(instruction(0x0ee0e000, u.types.vectorOf(half, 2), sources), result), 0);
  }
  case __builtin_neon_vxarq_u64: {
    if (!number(2, 0, 63, n))
      return Bad;
    return instruction(0xce800000 | n << 10, u.types.vectorOf(element, 2), args.first(2));
  }
  case __builtin_neon_vmovn_v:
    return converted(vector(args[0], wide()), element);
  // These name the elements of the result.
  case __builtin_neon_vshll_n_v:
  case __builtin_neon_vmovl_v:
  case __builtin_neon_vmull_v: {
    if (is_poly && bits != 16)
      return cx.unsupported(loc, "a product of polynomials");
    if (is_poly)
      return instruction(0x0e20e000, u.types.vectorOf(element, 8), args.first(2));
    const QualType narrow = u.types.integer(bits / 16, is_signed);
    const NodeId a = converted(vector(args[0], narrow), element);
    if (id == __builtin_neon_vmovl_v)
      return a;
    if (id == __builtin_neon_vmull_v)
      return u.nodes.vectorBinary(cx, NodeKind::Mul, a, converted(vector(args[1], narrow), element), loc);
    return number(1, 0, bits / 2, n) ? with(NodeKind::Shl, a, n) : Bad;
  }
  case __builtin_neon_vtst_v:
  case __builtin_neon_vtstq_v:
  case __builtin_neon_vtstd_s64:
  case __builtin_neon_vtstd_u64:
    return u.nodes.compareWithZero(
        cx, NodeKind::NotEqual,
        u.nodes.vectorBinary(cx, NodeKind::And, vector(args[0], element), vector(args[1], element), loc), loc);
  // Of 64 to 32 bits, those that round to odd, and of 32 to 64 bits.
  case __builtin_neon_vcvt_f32_f64:
    return instruction(0x0e616800, u.types.vectorOf(u.types.get(TypeKind::Float), 2), args.first(1));
  case __builtin_neon_vcvtx_f32_v:
    return instruction(0x2e616800, u.types.vectorOf(u.types.get(TypeKind::Float), 2), args.first(1));
  case __builtin_neon_vcvt_f64_f32:
    return instruction(0x0e617800, u.types.vectorOf(u.types.get(TypeKind::Double), 2), args.first(1));
  default:
    break;
  }
  // a ^ b ^ c and a ^ (b & ~c)
  if (const bool is_xor = name.find("_veor3") != name.npos; is_xor || name.find("_vbcax") != name.npos) {
    const NodeId c = is_xor ? args[2] : with(NodeKind::Xor, args[2], -1);
    return u.nodes.vectorBinary(cx, NodeKind::Xor, args[0],
                                u.nodes.vectorBinary(cx, is_xor ? NodeKind::Xor : NodeKind::And, args[1], c, loc), loc);
  }
  if (const size_t at = name.find("_vc"); at != name.npos)
    for (const std::string_view op : {"eq", "ge", "gt", "le", "lt"})
      if (name.substr(at + 3).starts_with(op))
        return compareElements();
  switch (id) {
  case __builtin_neon_vext_v:
  case __builtin_neon_vextq_v:
  case __builtin_neon_vzip_v:
  case __builtin_neon_vzipq_v:
  case __builtin_neon_vuzp_v:
  case __builtin_neon_vuzpq_v:
  case __builtin_neon_vtrn_v:
  case __builtin_neon_vtrnq_v:
    break;
  case __builtin_neon_vmul_lane_v:
  case __builtin_neon_vmul_laneq_v: {
    const NodeId v = vector(args[1], element);
    if (!number(2, 0, cx.typeOf(v)->count - 1, n))
      return Bad;
    return u.nodes.vectorBinary(cx, NodeKind::Mul, vector(args[0], element), splatLane(v, n, sizeOf(result)), loc);
  }
  case __builtin_neon_vmul_n_f64:
    return u.nodes.vectorBinary(cx, NodeKind::Mul, args[0], u.nodes.splat(cx, args[1], cx.typeOf(args[0]), loc), loc);
  case __builtin_neon_vsha1h_u32: {
    const QualType type = u.types.vectorOf(element, 2);
    const NodeId v = u.nodes.splat(cx, args[0], type, loc);
    return lane(instruction(0x5e280800, type, {&v, 1}), 0);
  }
  case __builtin_neon_vcvtxd_f32_f64: {
    const NodeId v = u.nodes.splat(cx, args[0], u.types.vectorOf(cx.typeOf(args[0]).unqualified(), 1), loc);
    return lane(instruction(0x7e616800, u.types.vectorOf(result, 2), {&v, 1}), 0);
  }
  default:
    if (name.find("_vld") != name.npos || name.find("_vst") != name.npos)
      return access(result);
    return name.find("tb") != name.npos ? lookUp(result) : singleInstruction(result);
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
