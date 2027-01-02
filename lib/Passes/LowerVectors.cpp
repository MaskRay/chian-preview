//===- LowerVectors.cpp - Split vectors into those that a target has ------===//
// Loop vectorization makes vectors of any width and masks of i1. Here each of
// them becomes vectors of 128 bits, whose upper elements are unspecified if a
// vector is smaller, and a mask becomes integers that are 0 or -1. The vectors
// of the source have 128 bits already, but not each of their operations exists.
#include "Passes/OwnPasses.h"
#include "Support/Containers.h"
#include "Support/X86Features.h"
#include <bit>
#include <numeric>

namespace lamvil {

OpId LowerVectors::emit(Opcode opc, TypeId type, std::initializer_list<OpId> operands, unsigned flags, uint32_t extra) {
  const OpId op = f->create(opc, type, flags, {operands.begin(), operands.size()}, extra);
  f->attachments[op].loc = f->attachments[at].loc;
  f->insertBefore(at, op);
  return op;
}

TypeId LowerVectors::vectorOf(TypeId element) { return m.getVectorType(element, 128 / m.types[element].bits); }
OpId LowerVectors::getInt(TypeId type, uint64_t v) {
  return f->getConst(Opcode::ConstInt, type, v & lowBits(m.types[type].bits));
}
OpId LowerVectors::getSplat(uint32_t bits, uint64_t v) {
  return f->getConst(Opcode::ConstSplat, vectorOf(m.getIntType(bits)), v & lowBits(bits));
}
OpId LowerVectors::getPoison(TypeId type) { return f->getConst(Opcode::ConstPoison, type, 0); }

bool LowerVectors::isMask(TypeId t) const { return m.types[t].kind == TypeKind::Other; }
uint32_t LowerVectors::elementBits(TypeId t) const { return m.types[m.types[t].element].bits; }
uint32_t LowerVectors::numElements(TypeId t) const {
  return isMask(t) ? m.types[t].bits : m.types[t].bits / elementBits(t);
}
uint32_t LowerVectors::elementBitsOf(OpId v) const { return elementBits((*f)[v].type); }

// `v`, a vector of 128 bits, with elements of the type `element`.
OpId LowerVectors::cast(OpId v, TypeId element) {
  const TypeId type = vectorOf(element);
  const Op def = (*f)[v];
  if (def.type == type)
    return v;
  if (def.opc == Opcode::ConstPoison)
    return f->getConst(def.opc, type, 0);
  if (def.opc == Opcode::ConstSplat) {
    uint64_t bits = f->constBits(v);
    for (uint32_t n = elementBits(def.type); n < 64; n *= 2)
      bits |= bits << n;
    const uint32_t n = m.types[element].bits;
    if (n == 64 || std::rotr(bits, int(n)) == bits)
      return f->getConst(Opcode::ConstSplat, type, bits & lowBits(n));
  }
  if (def.opc == Opcode::BitCast && (*f)[f->operand(v, 0)].type == type)
    return f->operand(v, 0);
  return emit(Opcode::BitCast, type, {v});
}
OpId LowerVectors::castToInt(OpId v, uint32_t bits) { return cast(v, m.getIntType(bits)); }

OpId LowerVectors::shuffle(OpId a, OpId b, std::initializer_list<uint32_t> mask) {
  return emit(Opcode::ShuffleVector, m.getVectorType(m.types[(*f)[a].type].element, mask.size()), {a, b}, mask.size(),
              f->addWords({mask.begin(), mask.size()}));
}
OpId LowerVectors::shuffle(OpId a, OpId b, uint32_t count, uint32_t (*index)(uint32_t, uint32_t)) {
  uint32_t mask[16];
  for (uint32_t i = 0; i != count; ++i)
    mask[i] = index(i, count);
  return emit(Opcode::ShuffleVector, (*f)[a].type, {a, b}, count, f->addWords({mask, count}));
}
// The elements of the low or high halves of two vectors in turns, as integers of `bits`.
OpId LowerVectors::interleave(OpId a, OpId b, uint32_t bits, bool is_high) {
  auto low = [](uint32_t i, uint32_t n) { return i / 2 + i % 2 * n; };
  auto high = [](uint32_t i, uint32_t n) { return i / 2 + n / 2 + i % 2 * n; };
  a = castToInt(a, bits), b = castToInt(b, bits);
  return is_high ? shuffle(a, b, 128 / bits, high) : shuffle(a, b, 128 / bits, low);
}
// The low halves of the elements of two vectors, which have twice `bits`.
OpId LowerVectors::narrow(OpId a, OpId b, uint32_t bits) {
  return shuffle(castToInt(a, bits), castToInt(b, bits), 128 / bits, [](uint32_t i, uint32_t) { return 2 * i; });
}

OpId LowerVectors::invert(OpId mask) {
  return emit(Opcode::Xor, (*f)[mask].type, {mask, getSplat(elementBitsOf(mask), ~0ull)});
}

// The elements of `t` where `mask` is set, and those of `e` elsewhere.
OpId LowerVectors::blend(OpId mask, OpId t, OpId e) {
  const TypeId type = (*f)[t].type, element = m.types[type].element, int_type = (*f)[mask].type;
  t = castToInt(t, elementBits(int_type)), e = castToInt(e, elementBits(int_type));
  auto is_zero = [&](OpId v) { return (*f)[v].opc == Opcode::ConstSplat && !f->constBits(v); };
  if (has_sse41 && !is_zero(t) && !is_zero(e)) {
    const OpId is_set = emit(Opcode::ICmp, m.getVectorType(m.getIntType(1), 128 / elementBits(int_type)),
                             {mask, getSplat(elementBits(int_type), 0)}, predFlags(Pred::SLT));
    return cast(emit(Opcode::Select, int_type, {is_set, t, e}), element);
  }
  const OpId x = is_zero(t) ? OpId::None : emit(Opcode::And, int_type, {t, mask});
  const OpId y = is_zero(e) ? OpId::None : emit(Opcode::And, int_type, {e, invert(mask)});
  return cast(x == OpId::None   ? y == OpId::None ? t : y
              : y == OpId::None ? x
                                : emit(Opcode::Or, int_type, {x, y}),
              element);
}

//===----------------------------------------------------------------------===//
// Values
//===----------------------------------------------------------------------===//

LowerVectors::Parts LowerVectors::copy(std::span<const OpId> parts) {
  Parts r;
  r.append(temp, parts);
  return r;
}

// Not the vectors of the source, which stay.
bool LowerVectors::isLowered(OpId v) const { return uint32_t(v) < index_of.size() && index_of[v] != ~0u; }

// The vectors of 128 bits that are `v`, which is no mask.
LowerVectors::Parts LowerVectors::partsOf(OpId v) {
  const Op &def = (*f)[v];
  const TypeId element = m.types[def.type].element;
  const uint32_t bits = m.types[element].bits, count = std::max(1u, numElements(def.type) * bits / 128);
  if (!isConstant(def.opc) && !isLowered(v)) {
    Parts parts;
    parts.push(temp, v);
    return parts;
  }
  if (!isConstant(def.opc))
    return copy(values[index_of[v]].parts);
  const OpId c = def.opc == Opcode::ConstPoison ? getPoison(vectorOf(element))
                                                : f->getConst(Opcode::ConstSplat, vectorOf(element),
                                                              def.opc == Opcode::ConstNull ? 0 : f->constBits(v));
  Parts parts;
  for (uint32_t i = 0; i != count; ++i)
    parts.push(temp, c);
  return parts;
}

void LowerVectors::define(OpId op, const Parts &parts, uint32_t mask_bits, bool is_inverted) {
  if (is_source && !isMask((*f)[op].type))
    return f->replaceAllUses(op, parts[0]);
  index_of[op] = values.push(temp, {pool.append(temp, parts), mask_bits, is_inverted});
}

// The width that the mask `v` has without a conversion, or 0 if any will do.
uint32_t LowerVectors::maskBits(OpId v) const { return isConstant((*f)[v].opc) ? 0 : values[index_of[v]].mask_bits; }

// The mask `v` as integers of `bits`. If `is_inverted` is null, they are not inverted.
LowerVectors::Parts LowerVectors::maskOf(OpId v, uint32_t bits, bool *is_inverted) {
  const Op &def = (*f)[v];
  const uint32_t count = numElements(def.type);
  if (is_inverted)
    *is_inverted = false;
  if (isConstant(def.opc)) {
    const bool is_set = def.opc == Opcode::ConstSplat && f->constBits(v);
    Parts parts;
    for (uint32_t i = 0; i != std::max(1u, count * bits / 128); ++i)
      parts.push(temp, getSplat(bits, is_set ? ~0ull : 0));
    return parts;
  }
  const Value value = values[index_of[v]];
  Parts parts;
  for (const Conversion &c : conversions)
    if (c.mask == v && c.bits == bits && !is_source)
      parts = copy(c.parts);
  if (parts.empty()) {
    parts = copy(value.parts);
    for (uint32_t from = value.mask_bits; from != bits;) {
      Parts next;
      if (from > bits) {
        from /= 2;
        for (uint32_t i = 0; i < parts.size(); i += 2)
          next.push(temp, narrow(parts[i], i + 1 == parts.size() ? parts[i] : parts[i + 1], from));
      } else {
        for (uint32_t i = 0; i != std::max(1u, count * 2 * from / 128); ++i)
          next.push(temp, castToInt(interleave(parts[i / 2], parts[i / 2], from, i & 1), 2 * from));
        from *= 2;
      }
      parts = std::move(next);
    }
    conversions.push(temp, {v, bits, pool.append(temp, parts)});
  }
  if (is_inverted)
    *is_inverted = value.is_inverted;
  else if (value.is_inverted)
    for (OpId &x : parts)
      x = invert(x);
  return parts;
}

OpId LowerVectors::extract(OpId v, uint32_t i) {
  const Op &def = (*f)[v];
  const TypeId element = m.types[def.type].element;
  if (isConstant(def.opc))
    return def.opc == Opcode::ConstPoison
               ? getPoison(element)
               : f->getConst(m.types[element].kind == TypeKind::Float ? Opcode::ConstFP : Opcode::ConstInt, element,
                             def.opc == Opcode::ConstNull ? 0 : f->constBits(v));
  const Parts parts = partsOf(v);
  const uint32_t n = 128 / m.types[element].bits;
  return emit(Opcode::ExtractElement, element, {parts[i / n], getInt(int64_type, i % n)});
}

// A vector of 128 bits with copies of `v`.
OpId LowerVectors::splat(OpId v) {
  const TypeId type = (*f)[v].type;
  const uint32_t bits = m.types[type].bits;
  if ((*f)[v].opc == Opcode::ConstInt || (*f)[v].opc == Opcode::ConstFP)
    return f->getConst(Opcode::ConstSplat, vectorOf(type), f->constBits(v));
  if (bits < 32 && !has_neon) {
    const TypeId wide = m.getIntType(32);
    const OpId x = emit(Opcode::ZExt, wide, {v});
    return cast(splat(emit(Opcode::Mul, wide, {x, getInt(wide, bits == 8 ? 0x01010101 : 0x00010001)})), type);
  }
  return splatElements(v);
}
// The same in the form that shows the code generator the number.
OpId LowerVectors::splatElements(OpId v) {
  const TypeId type = vectorOf((*f)[v].type);
  const OpId poison = getPoison(type), x = emit(Opcode::InsertElement, type, {poison, v, getInt(int64_type, 0)});
  return shuffle(x, poison, numElements(type), [](uint32_t, uint32_t) { return 0u; });
}

// One vector of `elements`, of which None is unspecified, as a shuffle:
//   {a[0], a[2], b[0], b[2]} => shufflevector a, b, <0, 2, 4, 6>
//   {zext a[2], zext a[3]} => zext (shufflevector a, poison, <2, 3>)
//   {zext d[0], zext d[1]} => zext d, for a vector of 64 bits
// Returns None if they are not parts of at most two vectors of 128 bits.
OpId LowerVectors::buildByShuffle(TypeId element, std::span<const OpId> elements) {
  const uint32_t count = elements.size();
  OpId from[2] = {OpId::None, OpId::None};
  // The operation that widens the elements, or Freeze.
  Opcode ext = Opcode::Freeze;
  TypeId part = void_type;
  bool is_frozen = false, is_small = false;
  uint32_t mask[16];
  for (uint32_t i = 0; i != count; ++i) {
    OpId v = elements[i];
    mask[i] = ~0u;
    if (v == OpId::None)
      continue;
    Opcode opc = (*f)[v].opc;
    if (opc == Opcode::ZExt || opc == Opcode::SExt)
      v = f->operand(v, 0);
    else
      opc = Opcode::Freeze;
    const TypeId type = (*f)[v].type;
    if (part == void_type)
      part = type, ext = opc;
    if (type != part || opc != ext)
      return OpId::None;
    for (; (*f)[v].opc == Opcode::Freeze || (*f)[v].opc == Opcode::Trunc; v = f->operand(v, 0))
      is_frozen |= (*f)[v].opc == Opcode::Freeze;
    if ((*f)[v].opc != Opcode::ExtractElement || (*f)[f->operand(v, 1)].opc != Opcode::ConstInt)
      return OpId::None;
    OpId x = f->operand(v, 0);
    const uint32_t bits = m.types[part].bits;
    is_small |= m.types[(*f)[x].type].bits == 64;
    if (m.types[(*f)[x].type].bits != (is_small ? 64 : 128))
      return OpId::None;
    mask[i] = f->constBits(f->operand(v, 1)) * m.types[(*f)[v].type].bits / bits;
    while ((*f)[x].opc == Opcode::BitCast && m.types[(*f)[f->operand(x, 0)].type].kind == TypeKind::Vector)
      x = f->operand(x, 0);
    if (from[0] == OpId::None)
      from[0] = x;
    if (from[0] == x)
      continue;
    if (from[1] == OpId::None)
      from[1] = x;
    if (from[1] != x)
      return OpId::None;
    mask[i] += 128 / bits;
  }
  const bool is_wider = ext != Opcode::Freeze;
  if (from[0] == OpId::None || (is_wider && 2 * m.types[part].bits != m.types[element].bits))
    return OpId::None;
  auto starts_at = [&](uint32_t first) {
    for (uint32_t i = 0; i != count; ++i)
      if (mask[i] != ~0u && mask[i] != first + i)
        return false;
    return true;
  };
  if (is_small) {
    const TypeId type = (*f)[from[0]].type;
    if (!is_wider || !starts_at(0) || m.types[type].element != part)
      return OpId::None;
    return emit(ext, vectorOf(element), {is_frozen ? emit(Opcode::Freeze, type, {from[0]}) : from[0]});
  }
  OpId x[2];
  for (uint32_t i = 0; i != 2; ++i) {
    x[i] = from[i] == OpId::None ? getPoison(vectorOf(part)) : cast(from[i], part);
    if (is_frozen && from[i] != OpId::None)
      x[i] = emit(Opcode::Freeze, vectorOf(part), {x[i]});
  }
  if (is_wider && starts_at(count))
    return emit(ext, vectorOf(element), {halfOf(x[0], true)});
  const uint32_t n = 128 / m.types[part].bits;
  OpId v = x[0];
  if (!starts_at(0)) {
    std::fill(mask + count, mask + n, ~0u);
    v = emit(Opcode::ShuffleVector, vectorOf(part), {x[0], x[1]}, n, f->addWords({mask, n}));
  }
  return is_wider ? emit(ext, vectorOf(element), {halfOf(v, false)}) : v;
}

// The vectors with the elements `elements`, of which None is unspecified.
LowerVectors::Parts LowerVectors::build(TypeId element, std::span<const OpId> elements) {
  const TypeId type = vectorOf(element);
  const uint32_t bits = m.types[element].bits, n = 128 / bits;
  Parts parts;
  for (uint32_t first = 0; first < elements.size(); first += n) {
    const std::span<const OpId> x = elements.subspan(first, std::min<size_t>(n, elements.size() - first));
    auto is_const = [&](OpId v) {
      return v == OpId::None || (*f)[v].opc == Opcode::ConstInt || (*f)[v].opc == Opcode::ConstFP;
    };
    const uint32_t num_variable = x.size() - std::count_if(x.begin(), x.end(), is_const);
    const bool has_const = std::any_of(x.begin(), x.end(), [&](OpId v) { return v != OpId::None && is_const(v); });
    uint64_t halves[2] = {};
    for (uint32_t i = 0; i != x.size(); ++i)
      if (x[i] != OpId::None && is_const(x[i]))
        halves[i * bits / 64] |= f->constBits(x[i]) << i * bits % 64;
    // {1, x, 2, 3} => insertelement {1, 0, 2, 3}, x, 1
    const uint32_t max_inserted = bits == 16 || has_sse41 ? n / 2 : bits != 8;
    if (!num_variable || (!has_neon && has_const && num_variable <= max_inserted)) {
      OpId v = f->getConst(Opcode::ConstSplat, vectorOf(int64_type), halves[0]);
      if (halves[0] != halves[1]) {
        v = getPoison(vectorOf(int64_type));
        for (uint32_t i : {0, 1})
          v = emit(Opcode::InsertElement, (*f)[v].type, {v, getInt(int64_type, halves[i]), getInt(int64_type, i)});
      }
      v = cast(v, element);
      for (uint32_t i = 0; i != x.size(); ++i)
        if (!is_const(x[i]))
          v = insertElement(v, x[i], i);
      parts.push(temp, v);
      continue;
    }
    if (bits == 8 && !has_neon && has_const && num_variable <= n / 4) {
      // SSE2 has no pinsrb: join the bytes to elements of 16 bits.
      const TypeId int16 = m.getIntType(16);
      OpId pairs[8];
      for (uint32_t i = 0; i != 8; ++i) {
        uint64_t known = 0;
        OpId v = OpId::None;
        for (uint32_t j = 2 * i; j != 2 * i + 2 && j < x.size(); ++j) {
          const uint32_t amount = j % 2 * 8;
          if (x[j] == OpId::None)
            continue;
          if (is_const(x[j])) {
            known |= f->constBits(x[j]) << amount;
            continue;
          }
          OpId byte = emit(Opcode::ZExt, int16, {x[j]});
          if (amount)
            byte = emit(Opcode::Shl, int16, {byte, getInt(int16, amount)});
          v = v == OpId::None ? byte : emit(Opcode::Or, int16, {v, byte});
        }
        const OpId rest = getInt(int16, known);
        pairs[i] = v == OpId::None ? rest : known ? emit(Opcode::Or, int16, {v, rest}) : v;
      }
      parts.push(temp, castToInt(build(int16, pairs)[0], 8));
      continue;
    }
    if (x.size() == n && std::all_of(x.begin(), x.end(), [&](OpId v) { return v == x[0]; })) {
      parts.push(temp, splat(x[0]));
      continue;
    }
    if (has_neon) {
      if (const OpId v = buildByShuffle(element, x); v != OpId::None) {
        parts.push(temp, v);
        continue;
      }
      OpId v = getPoison(type);
      for (uint32_t i = 0; i != x.size(); ++i)
        v = x[i] == OpId::None ? v : emit(Opcode::InsertElement, type, {v, x[i], getInt(int64_type, i)});
      parts.push(temp, v);
      continue;
    }
    // Neighbours join until one vector has all.
    OpId v[16];
    for (uint32_t i = 0; i != n; ++i)
      v[i] = i < x.size() && x[i] != OpId::None
                 ? emit(Opcode::InsertElement, type, {getPoison(type), x[i], getInt(int64_type, 0)})
                 : OpId::None;
    // A half of constants is one constant.
    for (uint32_t i : {0, 1}) {
      const std::span<OpId> half(v + i * n / 2, n / 2);
      if (!std::all_of(half.begin(), half.end(), [&](OpId v) { return v != OpId::None && is_const(f->operand(v, 1)); }))
        continue;
      std::fill(half.begin(), half.end(), OpId::None);
      half[0] = cast(f->getConst(Opcode::ConstSplat, vectorOf(int64_type), halves[i]), element);
    }
    for (uint32_t size = bits, count = n; count != 1; size *= 2, count /= 2)
      for (uint32_t i = 0; i != count / 2; ++i) {
        const OpId a = v[2 * i], b = v[2 * i + 1];
        v[i] = b == OpId::None ? a : interleave(a == OpId::None ? getPoison(type) : a, b, size, false);
      }
    parts.push(temp, cast(v[0], element));
  }
  return parts;
}

// Computes `op` for each element on its own.
void LowerVectors::scalarize(OpId op) {
  const Op def = (*f)[op];
  const TypeId element = m.types[def.type].element;
  Vec<OpId> elements;
  for (uint32_t i = 0; i != numElements(def.type); ++i) {
    OpId operands[3];
    for (uint32_t j = 0; j != def.numOperands(); ++j)
      operands[j] = extract(f->operand(op, j), i);
    const OpId x = f->create(def.opc, element, def.flags, {operands, def.numOperands()}, def.extra);
    f->attachments[x].loc = f->attachments[op].loc;
    f->insertBefore(at, x);
    elements.push(temp, x);
  }
  define(op, build(element, {elements.begin(), elements.size()}));
}

//===----------------------------------------------------------------------===//
// Operations
//===----------------------------------------------------------------------===//

// Loads or stores a vector.
void LowerVectors::lowerAccess(OpId op) {
  const Op def = (*f)[op];
  const bool is_store = def.opc == Opcode::Store;
  const OpId address = f->operand(op, is_store);
  const TypeId type = is_store ? (*f)[f->operand(op, 0)].type : def.type, element = m.types[type].element;
  const uint32_t bits = m.types[type].bits;
  Parts parts;
  if (is_store)
    parts = partsOf(f->operand(op, 0));
  if (bits < 128) {
    // A number of the same size.
    const TypeId whole = m.getIntType(bits), wide = vectorOf(whole);
    const OpId zero = getInt(int64_type, 0);
    if (is_store) {
      const OpId x = emit(Opcode::ExtractElement, whole, {cast(parts[0], whole), zero});
      emit(Opcode::Store, def.type, {x, address}, def.flags, def.extra);
      return;
    }
    const OpId x = emit(Opcode::Load, whole, {address}, def.flags, def.extra);
    parts.push(temp, cast(emit(Opcode::InsertElement, wide, {getPoison(wide), x, zero}), element));
    return define(op, parts);
  }
  for (uint32_t i = 0; i != bits / 128; ++i) {
    const OpId p = i ? emit(Opcode::GEP, (*f)[address].type, {address, getInt(int64_type, 16 * i)}, 0, 1) : address;
    const unsigned align = std::min(def.flags & AlignMask, i ? 4 : AlignMask);
    const unsigned flags = (def.flags & ~AlignMask) | align;
    if (is_store)
      emit(Opcode::Store, def.type, {parts[i], p}, flags, def.extra);
    else
      parts.push(temp, emit(Opcode::Load, vectorOf(element), {p}, flags, def.extra));
  }
  if (!is_store)
    define(op, parts);
}

// `cond`, a mask or an i1, as a mask with `count` elements.
LowerVectors::Parts LowerVectors::operandMask(OpId cond, uint32_t bits, uint32_t count, bool *is_inverted) {
  if (isMask((*f)[cond].type))
    return maskOf(cond, bits, is_inverted);
  const OpId v = splat(emit(Opcode::SExt, m.getIntType(bits), {cond}));
  Parts parts;
  for (uint32_t i = 0; i != std::max(1u, count * bits / 128); ++i)
    parts.push(temp, v);
  return parts;
}

// The operators of the masks `op`.
void LowerVectors::lowerMaskLogic(OpId op) {
  const Op def = (*f)[op];
  uint32_t bits = 0;
  for (OpId v : f->operands(op))
    if (isMask((*f)[v].type))
      bits = std::max(bits, maskBits(v));
  bits = bits ? bits : 32;
  const TypeId type = vectorOf(m.getIntType(bits));
  Parts a = operandMask(f->operand(op, 0), bits, numElements(def.type)), b = maskOf(f->operand(op, 1), bits), c;
  bool is_inverted = false;
  if (def.opc == Opcode::Select)
    c = maskOf(f->operand(op, 2), bits);
  for (uint32_t i = 0; i != a.size(); ++i) {
    // a and not b, for a comparison.
    auto and_not = [&](OpId x, OpId y) { return emit(Opcode::And, type, {x, invert(y)}); };
    if (def.opc == Opcode::Select) {
      a[i] = blend(a[i], b[i], c[i]);
    } else if (def.opc != Opcode::ICmp) {
      a[i] = emit(def.opc == Opcode::Add || def.opc == Opcode::Sub ? Opcode::Xor
                  : def.opc == Opcode::Mul                         ? Opcode::And
                                                                   : def.opc,
                  type, {a[i], b[i]});
    } else {
      switch (getPred(def)) {
      case Pred::EQ:
      case Pred::NE:
        a[i] = emit(Opcode::Xor, type, {a[i], b[i]}), is_inverted = getPred(def) == Pred::EQ;
        break;
      case Pred::UGT:
      case Pred::SLT:
        a[i] = and_not(a[i], b[i]);
        break;
      case Pred::ULE:
      case Pred::SGE:
        a[i] = and_not(a[i], b[i]), is_inverted = true;
        break;
      case Pred::ULT:
      case Pred::SGT:
        a[i] = and_not(b[i], a[i]);
        break;
      case Pred::UGE:
      case Pred::SLE:
        a[i] = and_not(b[i], a[i]), is_inverted = true;
        break;
      }
    }
  }
  define(op, a, bits, is_inverted);
}

// The mask of a comparison that the target has.
OpId LowerVectors::compare(Opcode opc, unsigned flags, OpId a, OpId b) {
  const uint32_t bits = elementBitsOf(a);
  const OpId c = emit(opc, m.getVectorType(m.getIntType(1), 128 / bits), {a, b}, flags);
  return emit(Opcode::SExt, vectorOf(m.getIntType(bits)), {c});
}

// Whether a > b, or a == b, for signed integers.
OpId LowerVectors::compareInts(bool is_equal, OpId a, OpId b) {
  const unsigned flags = predFlags(is_equal ? Pred::EQ : Pred::SGT);
  if (elementBitsOf(a) != 64 || (is_equal ? has_sse41 : has_sse42))
    return compare(Opcode::ICmp, flags, a, b);
  // From the comparisons of the halves.
  const TypeId half = vectorOf(m.getIntType(32));
  if (is_equal) {
    const OpId x = compare(Opcode::ICmp, flags, castToInt(a, 32), castToInt(b, 32));
    return castToInt(emit(Opcode::And, half, {x, shuffle(x, getPoison(half), {1, 0, 3, 2})}), 64);
  }
  // The lower ones are unsigned.
  const OpId sign = getSplat(64, 0x80000000);
  a = castToInt(emit(Opcode::Xor, (*f)[a].type, {a, sign}), 32);
  b = castToInt(emit(Opcode::Xor, (*f)[b].type, {b, sign}), 32);
  const OpId greater = compare(Opcode::ICmp, flags, a, b), equal = compareInts(true, a, b), poison = getPoison(half);
  const OpId low =
      emit(Opcode::And, half, {shuffle(equal, poison, {1, 1, 3, 3}), shuffle(greater, poison, {0, 0, 2, 2})});
  return castToInt(emit(Opcode::Or, half, {low, shuffle(greater, poison, {1, 1, 3, 3})}), 64);
}

void LowerVectors::lowerCompare(OpId op) {
  const Op def = (*f)[op];
  if (isMask((*f)[f->operand(op, 0)].type))
    return lowerMaskLogic(op);
  Parts a = partsOf(f->operand(op, 0));
  const Parts b = partsOf(f->operand(op, 1));
  const uint32_t bits = elementBitsOf(a[0]);
  bool is_inverted = false;
  for (uint32_t i = 0; i != a.size(); ++i) {
    OpId x = a[i], y = b[i];
    if (def.opc == Opcode::FCmp) {
      const unsigned pred = def.flags >> PredShift;
      const TypeId type = vectorOf(m.getIntType(bits));
      if (pred == FFalse || pred == FTrue) {
        a[i] = getSplat(bits, pred == FTrue ? ~0ull : 0);
      } else if (pred == ONE || pred == UEQ) {
        const OpId less = compare(def.opc, OLT << PredShift, x, y), greater = compare(def.opc, OGT << PredShift, x, y);
        a[i] = emit(Opcode::Or, type, {less, greater}), is_inverted = pred == UEQ;
      } else if (has_neon && (pred == ORD || pred == UNO)) {
        const OpId less = compare(def.opc, OLT << PredShift, x, y), rest = compare(def.opc, OGE << PredShift, x, y);
        a[i] = emit(Opcode::Or, type, {less, rest}), is_inverted = pred == UNO;
      } else {
        // NEON has only comparisons that are false for unordered numbers.
        is_inverted = has_neon && pred > ORD;
        a[i] = compare(def.opc, (is_inverted ? FTrue - pred : pred) << PredShift, x, y);
      }
      continue;
    }
    const Pred p = getPred(def);
    if (has_neon) {
      is_inverted = p == Pred::NE;
      a[i] = compare(def.opc, is_inverted ? predFlags(Pred::EQ) : def.flags, x, y);
      continue;
    }
    if (p == Pred::EQ || p == Pred::NE) {
      a[i] = compareInts(true, x, y), is_inverted = p == Pred::NE;
      continue;
    }
    if (p < Pred::SGT) {
      const OpId sign = getSplat(bits, 1ull << (bits - 1));
      x = emit(Opcode::Xor, (*f)[x].type, {x, sign}), y = emit(Opcode::Xor, (*f)[y].type, {y, sign});
    }
    const bool swaps = p == Pred::ULT || p == Pred::SLT || p == Pred::UGE || p == Pred::SGE;
    a[i] = swaps ? compareInts(false, y, x) : compareInts(false, x, y);
    is_inverted = p == Pred::UGE || p == Pred::SGE || p == Pred::ULE || p == Pred::SLE;
  }
  define(op, a, bits, is_inverted);
}

// Whether `op`, a select, is the lesser or greater one by an instruction.
bool LowerVectors::lowerMinMax(OpId op) {
  const OpId cond = f->operand(op, 0);
  OpId t = f->operand(op, 1), e = f->operand(op, 2);
  const Op def = (*f)[cond];
  if (def.opc != Opcode::ICmp && def.opc != Opcode::FCmp)
    return false;
  const bool swaps = f->operand(cond, 0) == e && f->operand(cond, 1) == t;
  if (!swaps && (f->operand(cond, 0) != t || f->operand(cond, 1) != e))
    return false;
  const uint32_t bits = elementBitsOf(t);
  unsigned flags;
  if (def.opc == Opcode::FCmp) {
    // The instructions of NEON order zeros and choose a number over a NaN.
    if (has_neon)
      return false;
    unsigned pred = def.flags >> PredShift;
    // Exchanges less and greater.
    if (swaps)
      pred = (pred & 9) | (pred & 2) << 1 | (pred & 4) >> 1;
    // Unordered, the instructions give the second one.
    if (pred == ULE || pred == UGE)
      std::swap(t, e), pred = pred == ULE ? OLT : OGT;
    if (pred != OLT && pred != OGT)
      return false;
    flags = pred << PredShift;
  } else {
    const Pred p = swaps ? swapPred(getPred(def)) : getPred(def);
    const bool is_signed = p >= Pred::SGT;
    if (p == Pred::EQ || p == Pred::NE || (has_neon || has_sse41 ? bits == 64 : bits != (is_signed ? 16 : 8)))
      return false;
    const bool is_less = p == Pred::ULT || p == Pred::ULE || p == Pred::SLT || p == Pred::SLE;
    flags = predFlags(is_less ? is_signed ? Pred::SLT : Pred::ULT : is_signed ? Pred::SGT : Pred::UGT);
  }
  Parts x = partsOf(t);
  const Parts y = partsOf(e);
  for (uint32_t i = 0; i != x.size(); ++i) {
    const OpId c = emit(def.opc, m.getVectorType(m.getIntType(1), 128 / bits), {x[i], y[i]}, flags);
    x[i] = emit(Opcode::Select, (*f)[x[i]].type, {c, x[i], y[i]});
  }
  define(op, x);
  return true;
}

void LowerVectors::lowerSelect(OpId op) {
  const OpId cond = f->operand(op, 0);
  const TypeId type = (*f)[op].type;
  if (isMask(type))
    return lowerMaskLogic(op);
  if (lowerMinMax(op))
    return;
  Parts t = partsOf(f->operand(op, 1));
  const Parts e = partsOf(f->operand(op, 2));
  const uint32_t bits = elementBits(type);
  bool is_inverted = false;
  const Parts masks = operandMask(cond, bits, numElements(type), &is_inverted);
  for (uint32_t i = 0; i != t.size(); ++i)
    t[i] = is_inverted ? blend(masks[i], e[i], t[i]) : blend(masks[i], t[i], e[i]);
  define(op, t);
}

// What a signed shift gives, from what an unsigned one gives for the number and for the sign bit.
OpId LowerVectors::shiftSigned(OpId shifted, OpId sign) {
  const TypeId type = (*f)[shifted].type;
  return emit(Opcode::Sub, type, {emit(Opcode::Xor, type, {shifted, sign}), sign});
}

void LowerVectors::lowerShift(OpId op) {
  const Op def = (*f)[op];
  const OpId by = f->operand(op, 1);
  const Op by_def = (*f)[by];
  const uint32_t bits = elementBits(def.type);
  const bool is_signed = def.opc == Opcode::AShr;
  Parts x = partsOf(f->operand(op, 0));
  const TypeId type = (*f)[x[0]].type;
  if (has_neon) {
    const Parts n = partsOf(by);
    for (uint32_t i = 0; i != x.size(); ++i)
      x[i] = emit(def.opc, type, {x[i], n[i]}, def.flags);
    return define(op, x);
  }
  if (by_def.opc == Opcode::ConstSplat) {
    const uint64_t n = f->constBits(by) % bits;
    if (bits == 8) {
      // As 16 bits, without the bits of the neighbour.
      const TypeId wide = vectorOf(m.getIntType(16));
      const bool is_left = def.opc == Opcode::Shl;
      for (OpId &v : x) {
        v = emit(is_left ? Opcode::Shl : Opcode::LShr, wide, {castToInt(v, 16), getSplat(16, n)});
        v = emit(Opcode::And, type, {castToInt(v, 8), getSplat(8, is_left ? 0xff << n : 0xff >> n)});
        v = is_signed ? shiftSigned(v, getSplat(8, 0x80 >> n)) : v;
      }
    } else if (is_signed && bits == 64) {
      for (OpId &v : x)
        v = shiftSigned(emit(Opcode::LShr, type, {v, getSplat(64, n)}), getSplat(64, (1ull << 63) >> n));
    } else {
      for (OpId &v : x)
        v = emit(def.opc, type, {v, getSplat(bits, n)}, def.flags);
    }
    return define(op, x);
  }
  const OpId number = splatOf(by);
  const bool has_own_counts = number == OpId::None && has_avx2 && bits >= 32;
  if (!has_own_counts && (number == OpId::None || bits == 8))
    return scalarize(op);
  const Parts counts = has_own_counts ? partsOf(by) : Parts{};
  const OpId splat = has_own_counts ? OpId::None : splatElements(number);
  for (uint32_t i = 0; i != x.size(); ++i) {
    OpId &v = x[i];
    const OpId n = has_own_counts ? counts[i] : splat;
    if (is_signed && bits == 64)
      v = shiftSigned(emit(Opcode::LShr, type, {v, n}), emit(Opcode::LShr, type, {getSplat(64, 1ull << 63), n}));
    else
      v = emit(def.opc, type, {v, n}, def.flags);
  }
  define(op, x);
}

void LowerVectors::lowerBinary(OpId op) {
  const Op def = (*f)[op];
  if (isMask(def.type))
    return lowerMaskLogic(op);
  // The mask of a shift by a builtin, if the count turned out to be a constant.
  if (const OpId mask = f->operand(op, 1); is_source && def.opc == Opcode::And && (*f)[mask].opc == Opcode::ConstSplat)
    if (const uint64_t c = f->constBits(mask); !c || c == lowBits(elementBits(def.type)))
      return f->replaceAllUses(op, c ? f->operand(op, 0) : mask);
  if (def.opc == Opcode::Shl || def.opc == Opcode::LShr || def.opc == Opcode::AShr)
    return lowerShift(op);
  Parts x = partsOf(f->operand(op, 0));
  const Parts y = partsOf(f->operand(op, 1));
  for (uint32_t i = 0; i != x.size(); ++i) {
    const TypeId type = (*f)[x[i]].type;
    const uint32_t bits = elementBits(type);
    if (def.opc == Opcode::Mul && bits >= (has_neon ? 64 : 32) && (*f)[y[i]].opc == Opcode::ConstSplat) {
      // There is no such product.
      const uint64_t by = f->constBits(y[i]);
      const bool is_sum = std::has_single_bit(by - 1);
      if (is_sum || std::has_single_bit((by + 1) & lowBits(bits))) {
        const OpId n = getSplat(bits, std::countr_zero(is_sum ? by - 1 : by + 1));
        x[i] = emit(is_sum ? Opcode::Add : Opcode::Sub, type, {emit(Opcode::Shl, type, {x[i], n}), x[i]});
        continue;
      }
    }
    if (def.opc != Opcode::Mul || bits != 8 || has_neon) {
      x[i] = emit(def.opc, type, {x[i], y[i]}, def.flags);
      continue;
    }
    // The low halves of products of 16 bits.
    OpId halves[2];
    for (bool is_high : {false, true}) {
      const OpId a = castToInt(interleave(x[i], x[i], 8, is_high), 16);
      const OpId b = castToInt(interleave(y[i], y[i], 8, is_high), 16);
      halves[is_high] = emit(Opcode::Mul, (*f)[a].type, {a, b});
    }
    x[i] = narrow(halves[0], halves[1], 8);
  }
  define(op, x);
}

// `x`, integers of `from` bits, extended to `to` bits. The result has `count` elements.
LowerVectors::Parts LowerVectors::extend(const Parts &x, uint32_t from, uint32_t to, uint32_t count, bool is_signed) {
  Parts parts = copy({x.begin(), x.size()});
  const uint32_t first = from;
  for (; has_neon && from != to; from *= 2)
    parts = widen(is_signed ? Opcode::SExt : Opcode::ZExt, parts, count, m.getIntType(2 * from));
  while (from != to) {
    // PMOVSX and PMOVZX read the low elements. The unpacking instructions are as good for unsigned numbers of half the
    // size.
    if (has_sse41 && (is_signed || to >= 4 * from)) {
      const uint32_t next = std::min(to, 4 * from), n = 128 / next, size = n * from;
      Parts extended;
      uint32_t low[8];
      std::iota(low, low + n, 0);
      for (uint32_t i = 0; i != std::max(1u, count * next / 128); ++i) {
        OpId v = parts[i * size / 128];
        if (const uint32_t first = i * size % 128 / 32) {
          const OpId words = castToInt(v, 32);
          const uint32_t second = size == 64 ? first + 1 : first;
          v = castToInt(shuffle(words, getPoison((*f)[words].type), {first, second, first, second}), from);
        }
        const TypeId type = (*f)[v].type;
        v = emit(Opcode::ShuffleVector, m.getVectorType(m.types[type].element, n), {v, getPoison(type)}, n,
                 f->addWords({low, n}));
        extended.push(temp, emit(is_signed ? Opcode::SExt : Opcode::ZExt, vectorOf(m.getIntType(next)), {v}));
      }
      parts = std::move(extended), from = next;
      continue;
    }
    Parts next;
    for (uint32_t i = 0; i != std::max(1u, count * 2 * from / 128); ++i) {
      const OpId v = parts[i / 2];
      OpId high = getSplat(from, 0);
      // Up to 32 bits, shifting right at the end puts the sign in place.
      if (is_signed)
        high = from == 32 ? compareInts(false, high, castToInt(v, 32)) : v;
      next.push(temp, castToInt(interleave(v, high, from, i & 1), 2 * from));
    }
    from *= 2;
    parts = std::move(next);
    if (is_signed && first < 32 && from == std::min(to, 32u))
      for (OpId &v : parts)
        v = emit(Opcode::AShr, (*f)[v].type, {v, getSplat(from, from - first)});
  }
  return parts;
}

// The halves of `x`, vectors of 128 bits, by `opc` as `count` numbers of the type `element`, which are twice as wide.
LowerVectors::Parts LowerVectors::widen(Opcode opc, const Parts &x, uint32_t count, TypeId element) {
  Parts parts;
  for (uint32_t i = 0; i != std::max(1u, count * m.types[element].bits / 128); ++i)
    parts.push(temp, emit(opc, vectorOf(element), {halfOf(x[i / 2], i & 1)}));
  return parts;
}

LowerVectors::Parts LowerVectors::truncate(const Parts &x, uint32_t from, uint32_t to) {
  Parts parts = copy({x.begin(), x.size()});
  while (from != to) {
    // The instructions that pack need numbers that fit.
    if (from == 32 && to == 8 && !has_neon)
      for (OpId &v : parts)
        v = emit(Opcode::And, (*f)[v].type, {v, getSplat(32, 0xff)});
    from /= 2;
    Parts next;
    for (uint32_t i = 0; i < parts.size(); i += 2)
      next.push(temp, narrow(parts[i], i + 1 == parts.size() ? parts[i] : parts[i + 1], from));
    parts = std::move(next);
  }
  return parts;
}

// Half of the elements of `v` as a vector of 64 bits. For SSE2 they have 32 bits.
OpId LowerVectors::halfOf(OpId v, bool is_high) {
  const OpId poison = getPoison((*f)[v].type);
  if (has_neon) {
    uint32_t mask[8];
    const uint32_t n = 64 / elementBitsOf(v);
    for (uint32_t i = 0; i != n; ++i)
      mask[i] = is_high * n + i;
    return emit(Opcode::ShuffleVector, m.getVectorType(m.types[(*f)[v].type].element, n), {v, poison}, n,
                f->addWords({mask, n}));
  }
  return shuffle(is_high ? shuffle(v, poison, {2, 3, 2, 3}) : v, poison, {0, 1});
}
// The opposite. `b` may be None.
OpId LowerVectors::joinHalves(OpId a, OpId b) {
  return b == OpId::None ? shuffle(a, getPoison((*f)[a].type), {0, 1, ~0u, ~0u}) : shuffle(a, b, {0, 1, 2, 3});
}

void LowerVectors::lowerCast(OpId op) {
  const Op def = (*f)[op];
  const OpId from = f->operand(op, 0);
  const TypeId from_type = (*f)[from].type, element = m.types[def.type].element, type = vectorOf(element);
  const TypeId int32_type = m.getIntType(32);
  const uint32_t count = numElements(def.type), bits = m.types[element].bits;
  const uint32_t from_bits = isMask(from_type) ? 1 : elementBits(from_type),
                 num_parts = std::max(1u, count * bits / 128);
  Parts x;
  if (isMask(from_type)) {
    // An integer, or one on the way to a floating-point number.
    const bool to_float = def.opc == Opcode::SIToFP || def.opc == Opcode::UIToFP;
    const bool is_signed = def.opc == Opcode::SIToFP || def.opc == Opcode::SExt;
    if (def.opc != Opcode::ZExt && def.opc != Opcode::SExt && !to_float)
      return define(op, maskOf(from, 32), 32);
    const uint32_t width = to_float ? 32 : bits;
    bool is_inverted;
    x = maskOf(from, width, &is_inverted);
    for (OpId &v : x)
      if (is_signed)
        v = is_inverted ? invert(v) : v;
      else
        v = emit(is_inverted ? Opcode::Add : Opcode::And, (*f)[v].type, {v, getSplat(width, 1)});
    return to_float ? define(op, convertInts(x, count, element)) : define(op, x);
  }
  x = partsOf(from);
  switch (def.opc) {
  case Opcode::BitCast:
    for (OpId &v : x)
      v = cast(v, element);
    return define(op, x);
  case Opcode::ZExt:
  case Opcode::SExt:
    return define(op, extend(x, from_bits, bits, count, def.opc == Opcode::SExt));
  case Opcode::Trunc:
    if (isMask(def.type)) {
      for (OpId &v : x) {
        const TypeId t = (*f)[v].type;
        v = emit(Opcode::Sub, t, {getSplat(from_bits, 0), emit(Opcode::And, t, {v, getSplat(from_bits, 1)})});
      }
      return define(op, x, from_bits);
    }
    return define(op, truncate(x, from_bits, bits));
  case Opcode::SIToFP:
  case Opcode::UIToFP: {
    const bool is_signed = def.opc == Opcode::SIToFP;
    if (has_neon && from_bits == bits) {
      for (OpId &v : x)
        v = emit(def.opc, type, {v});
      return define(op, x);
    }
    if (from_bits == 64)
      return scalarize(op);
    if (from_bits < 32)
      x = extend(x, from_bits, 32, count, is_signed);
    if (is_signed || from_bits < 32)
      return define(op, convertInts(x, count, element));
    if (has_neon)
      return define(op, widen(def.opc, x, count, element));
    Parts parts;
    for (uint32_t i = 0; i != num_parts; ++i) {
      if (bits == 64) {
        // 2^52 + x, less 2^52.
        const OpId v = interleave(x[i / 2], getSplat(32, 0x43300000), 32, i & 1);
        parts.push(temp, emit(Opcode::FSub, type,
                              {cast(v, element), f->getConst(Opcode::ConstSplat, type, 0x4330000000000000)}));
        continue;
      }
      // The halves as 2^39 + x and 2^23 + x. Only the last addition rounds.
      const TypeId t = (*f)[x[i]].type;
      const OpId low =
          emit(Opcode::Or, t, {emit(Opcode::And, t, {x[i], getSplat(32, 0xffff)}), getSplat(32, 0x4b000000)});
      const OpId high =
          emit(Opcode::Or, t, {emit(Opcode::LShr, t, {x[i], getSplat(32, 16)}), getSplat(32, 0x53000000)});
      const OpId sum =
          emit(Opcode::FSub, type, {cast(high, element), f->getConst(Opcode::ConstSplat, type, 0x53000080)});
      parts.push(temp, emit(Opcode::FAdd, type, {sum, cast(low, element)}));
    }
    return define(op, parts);
  }
  case Opcode::FPToSI:
  case Opcode::FPToUI: {
    if (has_neon && bits <= from_bits) {
      // First to integers of the same size.
      for (OpId &v : x)
        v = emit(def.opc, vectorOf(m.getIntType(from_bits)), {v});
      return define(op, truncate(x, from_bits, bits));
    }
    if (bits == 64 || (bits == 32 && def.opc == Opcode::FPToUI))
      return scalarize(op);
    Parts parts;
    for (uint32_t i = 0; i < x.size(); i += from_bits / 32) {
      if (from_bits == 32) {
        parts.push(temp, emit(Opcode::FPToSI, vectorOf(int32_type), {x[i]}));
        continue;
      }
      const TypeId half = m.getVectorType(int32_type, 2);
      const OpId a = emit(Opcode::FPToSI, half, {x[i]});
      parts.push(temp, joinHalves(a, i + 1 == x.size() ? OpId::None : emit(Opcode::FPToSI, half, {x[i + 1]})));
    }
    return define(op, truncate(parts, 32, bits));
  }
  case Opcode::FPExt:
    return define(op, widen(def.opc, x, count, element));
  case Opcode::FPTrunc: {
    const TypeId half = m.getVectorType(element, 2);
    Parts parts;
    for (uint32_t i = 0; i < x.size(); i += 2) {
      const OpId a = emit(Opcode::FPTrunc, half, {x[i]});
      parts.push(temp, joinHalves(a, i + 1 == x.size() ? OpId::None : emit(Opcode::FPTrunc, half, {x[i + 1]})));
    }
    return define(op, parts);
  }
  default:
    return scalarize(op);
  }
}

// Signed integers of 32 bits as `count` numbers of the floating-point type `element`.
LowerVectors::Parts LowerVectors::convertInts(const Parts &x, uint32_t count, TypeId element) {
  const TypeId type = vectorOf(element);
  const uint32_t bits = m.types[element].bits;
  Parts parts;
  for (uint32_t i = 0; i != std::max(1u, count * bits / 128); ++i)
    parts.push(temp, emit(Opcode::SIToFP, type, {bits == 32 ? x[i] : halfOf(x[i / 2], i & 1)}));
  return parts;
}

//===----------------------------------------------------------------------===//
// Elements
//===----------------------------------------------------------------------===//

// The number that all elements of `v` copy, or None.
OpId LowerVectors::splatOf(OpId v) const {
  // In the source, <1 x i64> can be the low half of <2 x i64>, with the same mask.
  if ((*f)[v].opc != Opcode::ShuffleVector || (*f)[f->operand(v, 0)].opc != Opcode::InsertElement ||
      (is_source && m.types[(*f)[v].type].bits < 128))
    return OpId::None;
  const std::span<const uint32_t> mask = f->words(v);
  const OpId insert = f->operand(v, 0), index = f->operand(insert, 2);
  const bool is_first = (*f)[index].opc == Opcode::ConstInt && !f->constBits(index) &&
                        std::all_of(mask.begin(), mask.end(), [](uint32_t i) { return !i; });
  return is_first ? f->operand(insert, 1) : OpId::None;
}

// `v` with `x` as element `i`.
OpId LowerVectors::insertElement(OpId v, OpId x, uint32_t i) {
  const TypeId type = (*f)[v].type;
  const uint32_t bits = elementBits(type);
  auto insert = [&](OpId to, OpId element, uint32_t at) {
    return emit(Opcode::InsertElement, (*f)[to].type, {to, element, getInt(int64_type, at)});
  };
  if (has_neon || has_sse41 || bits == 64 || bits == 16 || (bits == 32 && !i))
    return insert(v, x, i);
  if (bits == 32) {
    // {x, x, n, n}, where `n` is the other element of the same half.
    const uint32_t n = 4 + (i ^ 1), a = i & 1 ? 2 : 0, b = 2 - a;
    const OpId pair = shuffle(insert(getPoison(type), x, 0), v, {0, 0, n, n});
    return i < 2 ? shuffle(pair, v, {a, b, 6, 7}) : shuffle(v, pair, {0, 1, 4 + a, 4 + b});
  }
  // SSE2 has no pinsrb: replace half of the element of 16 bits.
  const TypeId int16 = m.getIntType(16);
  const OpId wide = castToInt(v, 16);
  const OpId other = emit(Opcode::ExtractElement, int16, {wide, getInt(int64_type, i / 2)});
  x = emit(Opcode::ZExt, int16, {x});
  if (i & 1)
    x = emit(Opcode::Shl, int16, {x, getInt(int16, 8)});
  x = emit(Opcode::Or, int16, {emit(Opcode::And, int16, {other, getInt(int16, i & 1 ? 0xff : 0xff00)}), x});
  return castToInt(insert(wide, x, i / 2), 8);
}

void LowerVectors::lowerInsert(OpId op) {
  // The last one of a row does all.
  bool is_needed = false;
  for (UseRef u : f->uses(op))
    is_needed |= !((*f)[u.user].opc == Opcode::InsertElement && !u.n) && splatOf(u.user) == OpId::None;
  if (!is_needed)
    return;
  const TypeId type = (*f)[op].type, element = m.types[type].element;
  const uint32_t bits = m.types[element].bits;
  Vec<OpId> elements;
  elements.assign(temp, numElements(type), OpId::None);
  OpId base = op;
  uint32_t num_inserted = 0;
  // Up to one that is lowered, or that a lowered one was replaced by.
  for (; (*f)[base].opc == Opcode::InsertElement && uint32_t(base) < index_of.size() && index_of[base] == ~0u;
       base = f->operand(base, 0)) {
    OpId &x = elements[f->constBits(f->operand(base, 2))];
    if (x == OpId::None)
      x = f->operand(base, 1), ++num_inserted;
  }
  if (!has_neon && (*f)[base].opc == Opcode::ConstPoison) {
    // {x[0], y, x[2], x[3]} => insertelement x, y, 1
    OpId from = OpId::None;
    uint32_t num_same = 0;
    auto is_same = [&](uint32_t i) {
      const OpId x = elements[i];
      return x != OpId::None && (*f)[x].opc == Opcode::ExtractElement && f->constBits(f->operand(x, 1)) == i &&
             (*f)[f->operand(x, 0)].type == type && (from == OpId::None || f->operand(x, 0) == from);
    };
    for (uint32_t i = 0; i != elements.size(); ++i)
      if (is_same(i))
        from = f->operand(elements[i], 0), ++num_same;
    if (2 * num_same >= elements.size() && num_same != num_inserted) {
      for (uint32_t i = 0; i != elements.size(); ++i)
        if (is_same(i))
          elements[i] = OpId::None;
      base = from, num_inserted -= num_same;
    }
  }
  if ((*f)[base].opc == Opcode::ConstPoison) {
    // The elements of a vector of 64 bits again in the other half, if that makes copies or a simpler constant.
    const uint32_t half = elements.size() / 2;
    auto is_simple = [&](OpId x) {
      return x != OpId::None && (x == elements[0] || (isConstant((*f)[x].opc) && isConstant((*f)[elements[0]].opc)));
    };
    if (has_neon && is_source && num_inserted == half &&
        std::all_of(elements.begin(), elements.begin() + half, is_simple))
      std::copy_n(elements.begin(), half, elements.begin() + half);
    return define(op, build(element, {elements.begin(), elements.size()}));
  }
  if (num_inserted == 1 && elements[0] != OpId::None && (bits >= 32 || has_neon || isConstant((*f)[base].opc))) {
    // The start of a reduction.
    Parts parts = partsOf(base);
    OpId x = elements[0], v = parts[0];
    if (bits < 32 && !has_neon) {
      const TypeId wide = m.getIntType(32);
      const uint64_t rest = (f->constBits(v) * (bits == 8 ? 0x01010101 : 0x00010001)) & ~lowBits(bits);
      v = castToInt(v, 32);
      x = emit(Opcode::ZExt, wide, {x});
      x = rest & lowBits(32) ? emit(Opcode::Or, wide, {x, getInt(wide, rest)}) : x;
    }
    parts[0] = cast(emit(Opcode::InsertElement, (*f)[v].type, {v, x, getInt(int64_type, 0)}), element);
    return define(op, parts);
  }
  if (!has_neon && (*f)[base].opc == Opcode::ConstSplat && m.types[type].bits == 128) {
    const bool is_int = m.types[element].kind == TypeKind::Int;
    const OpId x = f->getConst(is_int ? Opcode::ConstInt : Opcode::ConstFP, element, f->constBits(base));
    std::replace(elements.begin(), elements.end(), OpId::None, x);
    return define(op, build(element, {elements.begin(), elements.size()}));
  }
  if (has_neon ? is_source : 2 * num_inserted <= elements.size()) {
    Parts parts = partsOf(base);
    const uint32_t n = 128 / bits;
    for (uint32_t i = 0; i != elements.size(); ++i)
      if (elements[i] != OpId::None)
        parts[i / n] = insertElement(parts[i / n], elements[i], i % n);
    return define(op, parts);
  }
  for (uint32_t i = 0; i != elements.size(); ++i)
    if (elements[i] == OpId::None)
      elements[i] = extract(base, i);
  define(op, build(element, {elements.begin(), elements.size()}));
}

// The first `count` elements of `v` in reverse order.
OpId LowerVectors::reverse(OpId v, uint32_t count) {
  const TypeId type = (*f)[v].type;
  uint32_t bits = elementBits(type);
  const OpId poison = getPoison(type);
  if (bits == 64)
    return shuffle(v, poison, {1, 0});
  if (has_neon) {
    if (count * bits == 128)
      return shuffle(v, poison, count, [](uint32_t i, uint32_t n) { return n - 1 - i; });
    // Within each half, then down to the start.
    v = shuffle(v, poison, 128 / bits, [](uint32_t i, uint32_t n) { return i ^ (n / 2 - 1); });
    if (count * bits == 64)
      return v;
    const uint32_t distance = 64 - count * bits;
    v = castToInt(v, 64);
    return cast(emit(Opcode::LShr, (*f)[v].type, {v, getSplat(64, distance)}), m.types[type].element);
  }
  if (bits == 32)
    return count == 2 ? shuffle(v, poison, {1, 0, ~0u, ~0u}) : shuffle(v, poison, {3, 2, 1, 0});
  if (bits == 8) {
    const TypeId wide = vectorOf(m.getIntType(16));
    const OpId x = castToInt(v, 16), n = getSplat(16, 8);
    v = emit(Opcode::Or, wide, {emit(Opcode::Shl, wide, {x, n}), emit(Opcode::LShr, wide, {x, n})});
    count /= 2;
  }
  const OpId words_poison = getPoison((*f)[v].type);
  if (count == 2)
    v = shuffle(v, words_poison, {1, 0, 2, 3, 4, 5, 6, 7});
  else if (count >= 4)
    v = shuffle(v, words_poison, {3, 2, 1, 0, 7, 6, 5, 4});
  if (count == 8)
    v = shuffle(castToInt(v, 32), getPoison(vectorOf(m.getIntType(32))), {2, 3, 0, 1});
  return cast(v, m.types[type].element);
}

// Any choice of elements of 32 or 64 bits with the instructions of SSE2.
LowerVectors::Parts LowerVectors::permute(OpId a, OpId b, std::span<const uint32_t> mask) {
  const TypeId type = (*f)[a].type;
  const uint32_t n = mask.size();
  // The elements of one operand at their places.
  uint32_t of_a[4], of_b[4];
  uint32_t from_a = 0, from_b = 0;
  for (uint32_t i = 0; i != n; ++i) {
    const bool is_b = mask[i] != ~0u && mask[i] >= n;
    of_a[i] = mask[i] == ~0u || (is_b && a != b) ? ~0u : mask[i] % n;
    of_b[i] = is_b ? mask[i] - n : ~0u;
    from_a |= (of_a[i] != ~0u) << i, from_b |= (is_b && a != b) << i;
  }
  auto pick = [&](OpId v, const uint32_t *of) {
    return emit(Opcode::ShuffleVector, type, {v, getPoison(type)}, n, f->addWords({of, n}));
  };
  Parts parts;
  if (!from_b || !from_a) {
    parts.push(temp, from_b ? pick(b, of_b) : pick(a, of_a));
    return parts;
  }
  const uint32_t low = n == 2 ? 1 : 3, high = low << n / 2;
  if (!(from_a & high) == !(from_b & low) && !(from_a & low) == !(from_b & high) && !(from_a & from_b) &&
      (!(from_a & high) || !(from_a & low))) {
    // One half from each operand, also where any element will do.
    uint32_t halves[4];
    for (uint32_t i = 0; i != n; ++i)
      halves[i] = mask[i] != ~0u ? mask[i] : (from_b & (i < n / 2 ? low : high) ? n : 0);
    parts.push(temp, emit(Opcode::ShuffleVector, type, {a, b}, n, f->addWords({halves, n})));
    return parts;
  }
  const uint32_t bits = elementBits(type);
  OpId lanes[4];
  for (uint32_t i = 0; i != n; ++i)
    lanes[i] = getInt(m.getIntType(bits), from_a >> i & 1 ? ~0ull : 0);
  const OpId choice = build(m.getIntType(bits), {lanes, n})[0];
  parts.push(temp, blend(choice, pick(a, of_a), pick(b, of_b)));
  return parts;
}

void LowerVectors::lowerShuffle(OpId op) {
  const OpId from = f->operand(op, 0);
  const TypeId type = (*f)[op].type, element = m.types[type].element;
  const uint32_t bits = m.types[element].bits, count = numElements(type), n = 128 / bits;
  if (OpId x = splatOf(op); x != OpId::None) {
    if (isMask(type))
      return define(op, operandMask(x, 32, count), 32);
    // Shifts take the number itself.
    bool only_shifts = bits > 8 && !isConstant((*f)[x].opc);
    for (UseRef u : f->uses(op)) {
      const Opcode opc = (*f)[u.user].opc;
      only_shifts &= u.n == 1 && (opc == Opcode::Shl || opc == Opcode::LShr || opc == Opcode::AShr);
    }
    const OpId v = only_shifts ? splatElements(x) : splat(x);
    Parts parts;
    for (uint32_t i = 0; i != std::max(1u, count / n); ++i)
      parts.push(temp, v);
    return define(op, parts);
  }
  Vec<uint32_t> mask;
  for (uint32_t i : f->words(op))
    mask.push(temp, i);
  const Parts x = partsOf(from);
  bool is_reversed = true;
  for (uint32_t i = 0; i != count; ++i)
    is_reversed &= mask[i] == count - 1 - i;
  if (is_reversed) {
    Parts parts;
    for (uint32_t i = x.size(); i--;)
      parts.push(temp, reverse(x[i], std::min(count, n)));
    return define(op, parts);
  }
  // The upper half of the elements that are left.
  uint32_t half = 0;
  while (half != count && mask[half] != ~0u)
    ++half;
  bool is_upper = half != count;
  for (uint32_t i = 0; i != count; ++i)
    is_upper &= mask[i] == (i < half ? half + i : ~0u);
  if (is_upper) {
    Parts parts;
    for (uint32_t i = 0; i != x.size(); ++i)
      parts.push(temp, half >= n && i < half / n ? x[half / n + i] : getPoison(vectorOf(element)));
    if (const uint32_t distance = half * bits; distance < 128) {
      const OpId v = castToInt(x[0], distance == 64 ? 64 : 32);
      if (distance == 64)
        parts[0] = shuffle(v, getPoison((*f)[v].type), {1, ~0u});
      else if (distance == 32)
        parts[0] = shuffle(v, getPoison((*f)[v].type), {1, ~0u, ~0u, ~0u});
      else
        parts[0] = emit(Opcode::LShr, (*f)[v].type, {v, getSplat(32, distance)});
      parts[0] = cast(parts[0], element);
    }
    return define(op, parts);
  }
  if (count >= n) {
    // Every other element of both operands, or halves of them in turns.
    Parts parts = partsOf(from);
    for (OpId v : partsOf(f->operand(op, 1)))
      parts.push(temp, v);
    const uint32_t num_parts = count / n;
    for (uint32_t k = 0; k != 2; ++k) {
      bool is_split = true, is_joined = true;
      for (uint32_t i = 0; i != count; ++i) {
        is_split &= mask[i] == 2 * i + k;
        is_joined &= mask[i] == (k * count + i) / 2 + i % 2 * count;
      }
      if (!is_split && !is_joined)
        continue;
      Parts results;
      for (uint32_t i = 0; i != num_parts; ++i) {
        const uint32_t half = k * num_parts + i;
        results.push(temp,
                     is_joined ? cast(interleave(parts[half / 2], parts[half / 2 + num_parts], bits, half % 2), element)
                     : k ? shuffle(parts[2 * i], parts[2 * i + 1], n, [](uint32_t j, uint32_t) { return 2 * j + 1; })
                         : shuffle(parts[2 * i], parts[2 * i + 1], n, [](uint32_t j, uint32_t) { return 2 * j; }));
      }
      return define(op, results);
    }
  }
  if (is_source && !has_neon && bits < 32) {
    const OpId y = partsOf(f->operand(op, 1))[0];
    const uint32_t words = f->addWords({mask.begin(), mask.size()});
    // PSHUFLW and PSHUFHW: each half within itself.
    bool stays_in_half = bits == 16, is_row = bits == 8 && mask[0] <= n;
    for (uint32_t i = 0; i != count; ++i) {
      stays_in_half &= mask[i] < n && mask[i] / 4 == i / 4;
      is_row &= mask[i] == mask[0] + i;
    }
    Parts result;
    if (stays_in_half) {
      result.push(temp, emit(Opcode::ShuffleVector, type, {x[0], y}, n, words));
      return define(op, result);
    }
    // PSRLDQ and PSLLDQ, which shift zeros in.
    if (is_row) {
      const OpId zero = f->getConst(Opcode::ConstNull, type, 0);
      auto is_zero = [&](OpId v) {
        return (*f)[v].opc == Opcode::ConstNull || ((*f)[v].opc == Opcode::ConstSplat && !f->constBits(v));
      };
      const OpId low = is_zero(x[0]) ? OpId::None : emit(Opcode::ShuffleVector, type, {x[0], zero}, n, words);
      const OpId high = is_zero(y) ? OpId::None : emit(Opcode::ShuffleVector, type, {zero, y}, n, words);
      result.push(temp, low != OpId::None && high != OpId::None ? emit(Opcode::Or, type, {low, high})
                        : low != OpId::None                     ? low
                        : high != OpId::None                    ? high
                                                                : zero);
      return define(op, result);
    }
  }
  // The code generator for arm64 has all shuffles of whole vectors, by a table if need be.
  if (has_neon && bits * count == 128 && numElements((*f)[from].type) == count) {
    const OpId y = partsOf(f->operand(op, 1))[0];
    Parts result;
    result.push(temp, emit(Opcode::ShuffleVector, type, {x[0], y}, n, f->addWords({mask.begin(), mask.size()})));
    return define(op, result);
  }
  if (is_source && !has_neon && bits >= 32)
    return define(op, permute(x[0], partsOf(f->operand(op, 1))[0], {mask.begin(), mask.size()}));
  Vec<OpId> elements;
  for (uint32_t i : mask)
    elements.push(temp, i < count ? extract(from, i) : i == ~0u ? OpId::None : extract(f->operand(op, 1), i - count));
  define(op, build(element, {elements.begin(), elements.size()}));
}

void LowerVectors::lowerExtract(OpId op) {
  const OpId from = f->operand(op, 0);
  const uint32_t i = f->constBits(f->operand(op, 1));
  OpId v;
  if (isMask((*f)[from].type)) {
    const uint32_t bits = std::max(maskBits(from), 8u), n = 128 / bits;
    const Parts parts = maskOf(from, bits);
    v = emit(Opcode::ExtractElement, m.getIntType(bits), {parts[i / n], getInt(int64_type, i % n)});
    v = emit(Opcode::Trunc, (*f)[op].type, {v});
  } else {
    v = extract(from, i);
  }
  f->replaceAllUses(op, v);
}

void LowerVectors::lowerPhi(OpId op) {
  const TypeId type = (*f)[op].type;
  const uint32_t mask_bits = isMask(type) ? 128 / numElements(type) : 0;
  const TypeId element = mask_bits ? m.getIntType(mask_bits) : m.types[type].element;
  Parts parts;
  for (uint32_t i = 0; i != std::max(1u, m.types[type].bits / 128); ++i) {
    const OpId phi = f->createPhi(vectorOf(element), 0, (*f)[op].numOperands());
    f->attachments[phi].loc = f->attachments[op].loc;
    f->insertBefore(op, phi);
    parts.push(temp, phi);
  }
  define(op, parts, mask_bits);
}

void LowerVectors::lower(OpId op) {
  const Op &def = (*f)[op];
  if (isBinary(def.opc))
    return lowerBinary(op);
  if (isCast(def.opc))
    return lowerCast(op);
  switch (def.opc) {
  case Opcode::Phi:
    return lowerPhi(op);
  case Opcode::Load:
  case Opcode::Store:
    return lowerAccess(op);
  case Opcode::FNeg: {
    Parts x = partsOf(f->operand(op, 0));
    for (OpId &v : x)
      v = emit(Opcode::FNeg, (*f)[v].type, {v});
    return define(op, x);
  }
  case Opcode::Freeze: { // Of a mask.
    const Value from = values[index_of[f->operand(op, 0)]];
    Parts x = copy(from.parts);
    for (OpId &v : x)
      v = emit(Opcode::Freeze, (*f)[v].type, {v});
    return define(op, x, from.mask_bits, from.is_inverted);
  }
  case Opcode::ICmp:
  case Opcode::FCmp:
    return lowerCompare(op);
  case Opcode::Select:
    return lowerSelect(op);
  case Opcode::InsertElement:
    return lowerInsert(op);
  case Opcode::ExtractElement:
    return lowerExtract(op);
  case Opcode::ShuffleVector:
    return lowerShuffle(op);
  default:
    unreachable("an operation on vectors that vectorization does not make");
  }
}

bool LowerVectors::isVector(OpId v) const {
  const TypeInfo &type = m.types[(*f)[v].type];
  return type.kind == TypeKind::Vector || (type.kind == TypeKind::Other && type.bits);
}

// Whether no target may have the operation `op` on vectors of 128 bits.
bool LowerVectors::needsLowering(OpId op) const {
  const Op &def = (*f)[op];
  auto is_mask = [&](OpId v) { return isVector(v) && isMask((*f)[v].type); };
  const OperandRange operands = f->operands(op);
  if (is_mask(op) || std::any_of(operands.begin(), operands.end(), is_mask))
    return true;
  return isVector(op) && m.types[def.type].bits == 128 &&
         (isBinary(def.opc) || def.opc == Opcode::Select || def.opc == Opcode::InsertElement ||
          // One of vectors of 64 bits only makes a part of them, for arm64.
          (def.opc == Opcode::ShuffleVector && m.types[(*f)[operands[0]].type].bits == 128));
}

// `op`: a new vector operation, or one of the source.
void LowerVectors::lowerOld(OpId op) {
  at = op;
  old.push(temp, op);
  lower(op);
}

void LowerVectors::finish() {
  for (OpId op : old) {
    if ((*f)[op].opc != Opcode::Phi)
      continue;
    for (uint32_t i = 0; i != (*f)[op].numOperands(); ++i) {
      at = f->last(f->preds((*f)[op].block)[i]);
      const OpId v = f->operand(op, i);
      const Parts in = isMask((*f)[op].type) ? maskOf(v, values[index_of[op]].mask_bits) : partsOf(v);
      for (uint32_t j = 0; j != in.size(); ++j)
        f->initOperand(pool[values[index_of[op]].parts.begin + j], i, in[j]);
    }
  }
  for (OpId op : old)
    f->erase(op);
  if (!old.empty())
    f->removeDead(m);
}

// Splits the ops on vectors from number `first_op` on, whose blocks are in an
// order where definitions come before uses.
void LowerVectors::setFunction(Func &func) {
  f = &func;
  const uint32_t features = func.index == ~0u ? 0 : m.functions[func.index].x86_features;
  has_sse41 = (features & x86_sse41) == x86_sse41, has_sse42 = (features & x86_sse42) == x86_sse42;
  has_avx2 = (features & x86_avx2) == x86_avx2;
}

void LowerVectors::run(Func &func, uint32_t first_op) {
  setFunction(func);
  int64_type = m.getIntType(64);
  const uint32_t num_ops = f->numOps();
  index_of.assign(temp, num_ops, ~0u);
  for (uint32_t b = 0; b != f->numBlocks(); ++b)
    for (OpId op : f->ops(BlockId(b)))
      if (uint32_t(op) >= first_op && uint32_t(op) < num_ops) {
        const OperandRange operands = f->operands(op);
        if (isVector(op) || std::any_of(operands.begin(), operands.end(), [&](OpId v) { return isVector(v); }))
          lowerOld(op);
      }
  finish();
}

// Replaces the operations of the source on vectors of 128 bits that a target may not have.
void LowerVectors::runOnSource(Func &func) {
  setFunction(func);
  // A vector of 128 bits whose low half is made a vector of 64 bits, and that one the low half of another.
  auto low_half_of = [&](OpId v) {
    const Op &def = (*f)[v];
    if (def.opc != Opcode::ShuffleVector)
      return OpId::None;
    const std::span<const uint32_t> mask = f->words(v);
    const size_t n = m.types[def.type].bits == 128 ? mask.size() / 2 : mask.size();
    for (size_t i = 0; i != mask.size(); ++i)
      if (mask[i] != ~0u && (i >= n || mask[i] != i))
        return OpId::None;
    return f->operand(v, 0);
  };
  auto is_cast = [&](OpId v) { return (*f)[v].opc == Opcode::BitCast && isVector(f->operand(v, 0)); };
  dt.compute(func);
  for (BlockId b : dt.rpo)
    for (OpId op : f->ops(b)) {
      if (!isVector(op) || m.types[(*f)[op].type].bits != 128)
        continue;
      // What `op` has the bits of: another cast's operand, or what was narrowed, perhaps with a cast in between.
      OpId from = OpId::None;
      if (is_cast(op)) {
        from = is_cast(f->operand(op, 0)) ? f->operand(f->operand(op, 0), 0) : OpId::None;
      } else if (OpId half = low_half_of(op); half != OpId::None && m.types[(*f)[half].type].bits == 64) {
        while (is_cast(half))
          half = f->operand(half, 0);
        from = low_half_of(half);
      }
      if (from == OpId::None || m.types[(*f)[from].type].bits != 128)
        continue;
      if ((*f)[from].type != (*f)[op].type)
        from = f->insert(op, Opcode::BitCast, (*f)[op].type, 0, {from});
      f->replaceAllUses(op, from);
    }
  f->removeDead(m);
  const uint32_t num_ops = f->numOps();
  is_source = true;
  int64_type = m.getIntType(64);
  index_of.assign(temp, num_ops, ~0u);
  dt.compute(func);
  for (BlockId b : dt.rpo)
    for (OpId op : f->ops(b))
      if (uint32_t(op) < num_ops && needsLowering(op))
        lowerOld(op);
  finish();
}
} // namespace lamvil
