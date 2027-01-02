//===- SelectVectors.cpp - Vectors of 128 bits for -O2 --------------------===//
// The IR may only have what an instruction or a short sequence does; a pass
// splits everything else.
#include "Target/AArch64/Select.h"

namespace lamvil {
using namespace a64;

// The immediate operand for the element `i` of `size` bytes, or for a copy to all.
static uint32_t laneImm(unsigned size, uint64_t i = 0) { return (2 * i + 1) * size << 16; }

// The bits of a `movi`, `mvni` or `fmov` for the constant, or 0.
static uint32_t encodeVectorImm(uint64_t lo, uint64_t hi) {
  if (lo != hi)
    return 0;
  auto place = [](uint32_t imm8) { return (imm8 >> 5) << 16 | (imm8 & 31) << 5; };
  if (lo == (lo & 0xff) * 0x0101010101010101)
    return 0x4f00e400 | place(lo & 0xff);
  // Each byte is 0 or 0xff.
  uint32_t bytes = 0;
  for (unsigned i = 0; i != 8; ++i)
    if (const uint64_t byte = lo >> 8 * i & 0xff; byte == 0xff)
      bytes |= 1 << i;
    else if (byte)
      bytes = 1 << 8;
  if (bytes < 1 << 8)
    return 0x6f00e400 | place(bytes);
  const uint32_t word = lo;
  if (word == lo >> 32) {
    for (unsigned i = 0; i != 4; ++i)
      for (bool inverts : {false, true}) {
        const uint32_t v = inverts ? ~word : word, op = 0x4f000400 | uint32_t(inverts) << 29;
        if (!(v & ~(0xffu << 8 * i)))
          return op | i << 13 | place(v >> 8 * i);
        if (i < 2 && word >> 16 == (word & 0xffff) && !(v & 0xffff & ~(0xffu << 8 * i)))
          return op | 0x8000 | i << 13 | place((v & 0xffff) >> 8 * i);
      }
    if (const auto imm = encodeFPImm(std::bit_cast<uint64_t>(double(std::bit_cast<float>(word)))))
      return 0x4f00f400 | place(*imm);
  }
  const auto imm = encodeFPImm(lo);
  return imm ? 0x6f00f400 | place(*imm) : 0;
}

void AArch64InstructionSelector::defineConstant(MReg r, Bits128 bits) {
  if (const uint32_t word = encodeVectorImm(bits.lo, bits.hi))
    return emit(MOpcode::MOVIv, {definition(r), imm(word)});
  emit(MOpcode::LDRQvui, {definition(r), mem(constantMem(bits.lo, bits.hi, 16))});
}

void AArch64InstructionSelector::selectPacked(OpId op, MOpcode opc, OpId l, OpId r) {
  emit(opc, {definition(result(op)), use(reg(l)), use(reg(r))});
}

//===----------------------------------------------------------------------===//
// Arithmetic
//===----------------------------------------------------------------------===//

// (t & mask) | (e & ~mask)
bool AArch64InstructionSelector::selectBitSelect(OpId op) {
  const OpId l = f->operand(op, 0), r = f->operand(op, 1);
  if (!folds(l, Opcode::And) || !folds(r, Opcode::And))
    return false;
  for (unsigned i = 0; i != 8; ++i) {
    const OpId a = i & 1 ? r : l, b = i & 1 ? l : r;
    const OpId mask = f->operand(a, i >> 1 & 1), inverse = f->operand(b, i >> 2);
    if ((*f)[inverse].opc != Opcode::Xor || f->operand(inverse, 0) != mask ||
        splatInt(f->operand(inverse, 1)) != ~0ull >> (64 - 8 * elementSize(inverse)))
      continue;
    emit(MOpcode::BSLv, {definition(result(op)), use(reg(mask)), use(reg(f->operand(a, !(i >> 1 & 1)))),
                         use(reg(f->operand(b, !(i >> 2))))});
    return true;
  }
  return false;
}

// y << 25 | x >> 7 and (y & 0xfe000000) | x >> 7 => SRI, and with the shifts reversed => SLI
bool AArch64InstructionSelector::selectShiftInsert(OpId op) {
  const unsigned bits = 8 * elementSize(op);
  const uint64_t all = ~0ull >> (64 - bits);
  for (uint32_t i = 0; i != 2; ++i) {
    const OpId shifted = f->operand(op, !i), other = f->operand(op, i);
    const bool is_left = folds(shifted, Opcode::Shl);
    if (!is_left && !folds(shifted, Opcode::LShr))
      continue;
    const std::optional<uint64_t> n = splatInt(f->operand(shifted, 1));
    if (!n || !*n || *n >= bits)
      continue;
    // The instruction keeps the bits that the shift fills with zeros.
    const uint64_t kept = is_left ? ~(all << *n) & all : ~(all >> *n) & all;
    const Opcode opc = (*f)[other].opc;
    OpId into = other;
    if (opc == Opcode::And && splatInt(f->operand(other, 1)) == kept) {
      into = f->operand(other, 0);
    } else if (opc == (is_left ? Opcode::LShr : Opcode::Shl)) {
      const std::optional<uint64_t> k = splatInt(f->operand(other, 1));
      if (!k || *k >= bits || *k + *n < bits)
        continue;
    } else {
      continue;
    }
    emit(is_left ? MOpcode::SLIvi : MOpcode::SRIvi,
         {definition(result(op)), use(reg(into)), use(reg(f->operand(shifted, 0))),
          imm((is_left ? bits + *n : 2 * bits - *n) << 16)});
    return true;
  }
  return false;
}

void AArch64InstructionSelector::selectVectorShift(OpId op) {
  const Opcode opc = (*f)[op].opc;
  const OpId by = f->operand(op, 1);
  const unsigned size = elementSize(op), bits = 8 * size;
  const MReg x = reg(f->operand(op, 0));
  if (const std::optional<uint64_t> n = splatInt(by)) {
    if (!*n)
      return copy(result(op), use(x));
    if (*n >= bits)
      return fail("shift of a vector");
    // To the right by up to all bits, to the left by less.
    const MOpcode shift = opc == Opcode::Shl ? MOpcode::SHLvi : opc == Opcode::LShr ? MOpcode::USHRvi : MOpcode::SSHRvi;
    return emit(shift, {definition(result(op)), use(x), imm((opc == Opcode::Shl ? bits + *n : 2 * bits - *n) << 16)});
  }
  MReg count = reg(by);
  if (opc != Opcode::Shl)
    count = make(RegClass::VR128, at(MOpcode::NEGv16i8, log2Of(size)), {use(count)});
  emit(at(opc == Opcode::AShr ? MOpcode::SSHLv16i8 : MOpcode::USHLv16i8, log2Of(size)),
       {definition(result(op)), use(x), use(count)});
}

bool AArch64InstructionSelector::isHighHalf(OpId v) const {
  bool is_high = false;
  return halfOf(v, is_high) != OpId::None && is_high;
}

// The lane of which all elements of `v` are copies, and in `from` the vector that has it, or nothing.
std::optional<uint32_t> AArch64InstructionSelector::copiedLane(OpId v, OpId &from) const {
  if ((*f)[v].opc != Opcode::ShuffleVector || !isVector128(v) || !isVector128(f->operand(v, 0)))
    return std::nullopt;
  const std::span<const uint32_t> mask = f->words(v);
  const uint32_t n = mask.size(), lane = *std::min_element(mask.begin(), mask.end());
  if (lane == ~0u || std::any_of(mask.begin(), mask.end(), [&](uint32_t i) { return i != lane && i != ~0u; }))
    return std::nullopt;
  from = f->operand(v, lane >= n);
  return lane % n;
}

// Whether both are low halves or both high ones, or one of them is a half of copies, which is the same in both. For
// <0, undef, undef, undef>, selectShuffle() makes no copies.
bool AArch64InstructionSelector::haveSameHalf(OpId a, OpId b) const {
  const bool is_high = isHighHalf(a);
  if (is_high == isHighHalf(b))
    return true;
  bool is_low;
  const OpId low = halfOf(is_high ? b : a, is_low);
  OpId from;
  if (low == OpId::None || !copiedLane(low, from))
    return false;
  const std::span<const uint32_t> mask = f->words(low);
  for (uint32_t i = 0; i != mask.size(); ++i)
    if (mask[i] != ~0u && mask[i] % mask.size() != i)
      return true;
  return false;
}

// Selects an instruction that multiplies `a` or `b` by an element of a vector: for a * b, or with `sum` tied to the
// result. `word`: for vectors of 32 bits.
bool AArch64InstructionSelector::selectByLane(OpId op, uint32_t word, OpId sum, OpId a, OpId b) {
  const unsigned size = elementSize(op);
  for (const bool is_second : {true, false}) {
    const OpId v = is_second ? b : a;
    OpId from;
    if (size < 4 || !folds(v, Opcode::ShuffleVector))
      continue;
    const std::optional<uint32_t> lane = copiedLane(v, from);
    if (!lane)
      continue;
    word |= size == 8 ? 1 << 22 | *lane << 11 : (*lane & 1) << 21 | (*lane >> 1) << 11;
    const MReg x = reg(is_second ? a : b), y = reg(from);
    if (sum == OpId::None)
      emit(MOpcode::NEONvv, {definition(result(op)), use(x), use(y), imm(word)});
    else
      emit(MOpcode::NEONtvv, {definition(result(op)), use(reg(sum)), use(x), use(y), imm(word)});
    return true;
  }
  return false;
}

// Selects `product` of two extended halves of vectors, and adds it to or subtracts it from `sum` unless that is None.
bool AArch64InstructionSelector::selectWideProduct(OpId op, OpId product, OpId sum, bool is_sub) {
  const OpId l = f->operand(product, 0), r = f->operand(product, 1);
  const Opcode opc = (*f)[l].opc;
  if ((opc != Opcode::SExt && opc != Opcode::ZExt) || !folds(l, opc) || !folds(r, opc))
    return false;
  const OpId a = f->operand(l, 0), b = f->operand(r, 0);
  const unsigned size = elementSize(a);
  if ((*f)[a].type != (*f)[b].type || 2 * size != elementSize(op) || m.types[(*f)[a].type].bits != 64 ||
      !haveSameHalf(a, b))
    return false;
  const bool is_signed = opc == Opcode::SExt, is_high = isHighHalf(a) || isHighHalf(b);
  bool is_own;
  const MReg x = halfVector(a, is_own), y = halfVector(b, is_own);
  const unsigned n = 2 * log2Of(size) + is_high;
  if (sum == OpId::None)
    emit(at(is_signed ? MOpcode::SMULLv8i8 : MOpcode::UMULLv8i8, n), {definition(result(op)), use(x), use(y)});
  else
    emit(at(is_sub      ? is_signed ? MOpcode::SMLSLv8i8 : MOpcode::UMLSLv8i8
            : is_signed ? MOpcode::SMLALv8i8
                        : MOpcode::UMLALv8i8,
            n),
         {definition(result(op)), use(reg(sum)), use(x), use(y)});
  return true;
}

// Selects a sum or difference whose second operand, or both, are extended halves of vectors.
bool AArch64InstructionSelector::selectWideSum(OpId op) {
  const bool is_sub = (*f)[op].opc == Opcode::Sub;
  auto is_extended = [&](OpId v) {
    return (folds(v, Opcode::SExt) || folds(v, Opcode::ZExt)) &&
           m.types[(*f)[f->operand(v, 0)].type].kind == TypeKind::Vector &&
           m.types[(*f)[f->operand(v, 0)].type].bits == 64 && 2 * elementSize(f->operand(v, 0)) == elementSize(op);
  };
  OpId l = f->operand(op, 0), r = f->operand(op, 1);
  if (!is_sub && !is_extended(r))
    std::swap(l, r);
  if (!is_extended(r))
    return false;
  const OpId b = f->operand(r, 0);
  const Opcode opc = (*f)[r].opc;
  const bool is_long = is_extended(l) && (*f)[l].opc == opc && isHighHalf(f->operand(l, 0)) == isHighHalf(b);
  const unsigned kind = 2 * is_sub + (opc == Opcode::ZExt);
  static constexpr MOpcode long_ones[] = {MOpcode::SADDLv8i8, MOpcode::UADDLv8i8, MOpcode::SSUBLv8i8,
                                          MOpcode::USUBLv8i8};
  static constexpr MOpcode wide_ones[] = {MOpcode::SADDWv8i8, MOpcode::UADDWv8i8, MOpcode::SSUBWv8i8,
                                          MOpcode::USUBWv8i8};
  bool is_high;
  const MReg x = is_long ? halfVector(f->operand(l, 0), is_high) : reg(l), y = halfVector(b, is_high);
  emit(at((is_long ? long_ones : wide_ones)[kind], 2 * log2Of(elementSize(b)) + is_high),
       {definition(result(op)), use(x), use(y)});
  return true;
}

void AArch64InstructionSelector::selectVectorProduct(OpId op) {
  constexpr RegClass c = RegClass::VR128;
  const OpId l = f->operand(op, 0), r = f->operand(op, 1);
  const unsigned size = elementSize(op);
  if (selectWideProduct(op, op, OpId::None))
    return;
  if (size == 4 && selectByLane(op, 0x4f808000, OpId::None, l, r))
    return;
  if (size != 8)
    return selectPacked(op, at(MOpcode::MULv16i8, log2Of(size)), l, r);
  // The sum of the products of a low and a high half, above that of the low ones.
  const MReg a = reg(l), b = reg(r);
  const MReg swapped = make(c, MOpcode::REV64v4i32, {use(b)});
  const MReg mixed = make(c, MOpcode::MULv4i32, {use(swapped), use(a)});
  const MReg sum = make(c, MOpcode::UADDLPv4i32, {use(mixed)});
  const MReg high = make(c, MOpcode::SHLvi, {use(sum), imm((64 + 32) << 16)});
  const MReg a_low = make(c, MOpcode::XTNv2i32, {use(a)}), b_low = make(c, MOpcode::XTNv2i32, {use(b)});
  emit(MOpcode::UMLALv2i32, {definition(result(op)), use(high), use(a_low), use(b_low)});
}

void AArch64InstructionSelector::selectVectorBinary(OpId op) {
  const Opcode opc = (*f)[op].opc;
  OpId l = f->operand(op, 0), r = f->operand(op, 1);
  const unsigned size = elementSize(op), n = log2Of(size);
  const bool is_double = size == 8;
  auto is_not = [&](OpId v) {
    return (*f)[v].opc == Opcode::Xor && splatInt(f->operand(v, 1)) == ~0ull >> (64 - 8 * elementSize(v));
  };
  // Of a sum and a product.
  auto accumulate = [&](MOpcode first, OpId sum, OpId product) {
    const uint32_t word = first == MOpcode::MLAv16i8 ? 0x6f800000 : 0x6f804000;
    if (size != 4 || !selectByLane(op, word, sum, f->operand(product, 0), f->operand(product, 1)))
      emit(at(first, n),
           {definition(result(op)), use(reg(sum)), use(reg(f->operand(product, 0))), use(reg(f->operand(product, 1)))});
  };
  switch (opc) {
  case Opcode::Add:
    for (OpId v : {r, l})
      if (folds(v, Opcode::Mul)) {
        const OpId sum = v == r ? l : r;
        if (selectWideProduct(op, v, sum))
          return;
        if (!is_double)
          return accumulate(MOpcode::MLAv16i8, sum, v);
      }
    if (selectWideSum(op))
      return;
    for (OpId v : {r, l})
      for (Opcode shift : {Opcode::AShr, Opcode::LShr})
        if (std::optional<uint64_t> by; folds(v, shift) && (by = splatInt(f->operand(v, 1))) && *by && *by < 8 * size)
          return emit(shift == Opcode::AShr ? MOpcode::SSRAvi : MOpcode::USRAvi,
                      {definition(result(op)), use(reg(v == r ? l : r)), use(reg(f->operand(v, 0))),
                       imm((16 * size - *by) << 16)});
    return selectPacked(op, at(MOpcode::ADDv16i8, n), l, r);
  case Opcode::Sub:
    if (folds(r, Opcode::Mul) && selectWideProduct(op, r, l, /*is_sub=*/true))
      return;
    if (!is_double && folds(r, Opcode::Mul))
      return accumulate(MOpcode::MLSv16i8, l, r);
    if (selectWideSum(op))
      return;
    if (splatInt(l) == 0)
      return emit(at(MOpcode::NEGv16i8, n), {definition(result(op)), use(reg(r))});
    return selectPacked(op, at(MOpcode::SUBv16i8, n), l, r);
  case Opcode::And:
  case Opcode::Or:
    if (opc == Opcode::Or && (selectBitSelect(op) || selectShiftInsert(op)))
      return;
    if (is_not(l))
      std::swap(l, r);
    if (is_not(r))
      return selectPacked(op, opc == Opcode::And ? MOpcode::BICv : MOpcode::ORNv, l, f->operand(r, 0));
    return selectPacked(op, opc == Opcode::And ? MOpcode::ANDv : MOpcode::ORRv, l, r);
  case Opcode::Xor:
    // ~(x == 0) => x & x, where a bit is set.
    if (is_not(op) && folds(l, Opcode::SExt))
      if (const OpId cmp = f->operand(l, 0); (*f)[cmp].opc == Opcode::ICmp && getPred((*f)[cmp]) == Pred::EQ &&
                                             isVector128(f->operand(cmp, 0)) && splatInt(f->operand(cmp, 1)) == 0) {
        const OpId x = f->operand(cmp, 0);
        const bool is_and = folds(x, Opcode::And);
        return selectPacked(op, at(MOpcode::CMTSTv16i8, n), is_and ? f->operand(x, 0) : x,
                            is_and ? f->operand(x, 1) : x);
      }
    if (is_not(op))
      return emit(MOpcode::NOTv, {definition(result(op)), use(reg(l))});
    return selectPacked(op, MOpcode::EORv, l, r);
  case Opcode::FAdd:
    if (const auto i = fusedOperand(op)) {
      const OpId product = f->operand(op, *i);
      return selectFMA(op, f->operand(product, 0), f->operand(product, 1), f->operand(op, !*i));
    }
    return selectPacked(op, at(MOpcode::FADDv4f32, is_double), l, r);
  case Opcode::FSub:
    return selectPacked(op, at(MOpcode::FSUBv4f32, is_double), l, r);
  case Opcode::FMul:
    if (selectByLane(op, 0x4f809000, OpId::None, l, r))
      return;
    return selectPacked(op, at(MOpcode::FMULv4f32, is_double), l, r);
  case Opcode::FDiv:
    return selectPacked(op, at(MOpcode::FDIVv4f32, is_double), l, r);
  case Opcode::Shl:
  case Opcode::LShr:
  case Opcode::AShr:
    return selectVectorShift(op);
  case Opcode::Mul:
    return selectVectorProduct(op);
  default:
    return fail("operation on vectors");
  }
}

//===----------------------------------------------------------------------===//
// Comparisons
//===----------------------------------------------------------------------===//

// A mask of -1 where the comparison `op` holds.
void AArch64InstructionSelector::selectVectorCompare(OpId op, MReg to) {
  OpId l = f->operand(op, 0), r = f->operand(op, 1);
  if (!isVector128(l))
    return fail("compare of small vectors");
  const unsigned size = elementSize(l);
  auto compare = [&](MOpcode opc) { emit(opc, {definition(to), use(reg(l)), use(reg(r))}); };
  if ((*f)[op].opc == Opcode::FCmp) {
    unsigned pred = (*f)[op].flags >> PredShift;
    if (pred == OLT || pred == OLE)
      std::swap(l, r), pred = pred == OLT ? OGT : OGE;
    if (pred != OEQ && pred != OGT && pred != OGE)
      return fail("compare of vectors");
    return compare(at(pred == OEQ   ? MOpcode::FCMEQv4f32
                      : pred == OGT ? MOpcode::FCMGTv4f32
                                    : MOpcode::FCMGEv4f32,
                      size == 8));
  }
  Pred pred = getPred((*f)[op]);
  if (splatInt(l) == 0)
    std::swap(l, r), pred = swapPred(pred);
  const unsigned n = log2Of(size);
  if (splatInt(r) == 0) {
    const MOpcode opc = pred == Pred::EQ    ? MOpcode::CMEQzv16i8
                        : pred == Pred::SGT ? MOpcode::CMGTzv16i8
                        : pred == Pred::SGE ? MOpcode::CMGEzv16i8
                        : pred == Pred::SLE ? MOpcode::CMLEzv16i8
                        : pred == Pred::SLT ? MOpcode::CMLTzv16i8
                                            : MOpcode::NONE;
    if (opc != MOpcode::NONE)
      return emit(at(opc, n), {definition(to), use(reg(l))});
  }
  if (pred == Pred::SLT || pred == Pred::SLE || pred == Pred::ULT || pred == Pred::ULE)
    std::swap(l, r), pred = swapPred(pred);
  if (pred == Pred::NE)
    return fail("compare of vectors");
  compare(at(pred == Pred::EQ    ? MOpcode::CMEQv16i8
             : pred == Pred::SGT ? MOpcode::CMGTv16i8
             : pred == Pred::SGE ? MOpcode::CMGEv16i8
             : pred == Pred::UGT ? MOpcode::CMHIv16i8
                                 : MOpcode::CMHSv16i8,
             n));
}

// The lesser or greater of two vectors.
void AArch64InstructionSelector::selectVectorMinMax(OpId op) {
  const OpId cond = f->operand(op, 0), t = f->operand(op, 1), e = f->operand(op, 2);
  const unsigned size = elementSize(op);
  if ((*f)[cond].opc != Opcode::ICmp || f->operand(cond, 0) != t || f->operand(cond, 1) != e || size == 8)
    return fail("select of vectors");
  const Pred pred = getPred((*f)[cond]);
  const MOpcode opc = pred == Pred::SLT   ? MOpcode::SMINv16i8
                      : pred == Pred::SGT ? MOpcode::SMAXv16i8
                      : pred == Pred::ULT ? MOpcode::UMINv16i8
                      : pred == Pred::UGT ? MOpcode::UMAXv16i8
                                          : MOpcode::NONE;
  if (opc == MOpcode::NONE)
    return fail("select of vectors");
  selectPacked(op, at(opc, log2Of(size)), t, e);
}

//===----------------------------------------------------------------------===//
// Elements
//===----------------------------------------------------------------------===//

// The vector of which `v`, a vector of 64 bits, is the low or high half, or None.
OpId AArch64InstructionSelector::halfOf(OpId v, bool &is_high) const {
  if (!folds(v, Opcode::ShuffleVector) || !isVector128(f->operand(v, 0)))
    return OpId::None;
  uint32_t n = f->words(v).size();
  auto takes_half = [&](OpId shuffle, uint32_t first) {
    const std::span<const uint32_t> mask = f->words(shuffle);
    for (uint32_t i = 0; i != n; ++i)
      if (mask[i] != first + i)
        return false;
    return true;
  };
  const OpId from = f->operand(v, 0);
  is_high = takes_half(v, n);
  if (is_high)
    return from;
  if (!takes_half(v, 0))
    return OpId::None;
  // The low half of <x[2], x[3], undef, undef>, also if x has elements of another size there.
  OpId high = from;
  while (folds(high, Opcode::BitCast) && isVector128(f->operand(high, 0)))
    high = f->operand(high, 0);
  if (!folds(high, Opcode::ShuffleVector) || !isVector128(f->operand(high, 0)))
    return from;
  n = f->words(high).size() / 2;
  is_high = takes_half(high, n);
  return is_high ? f->operand(high, 0) : from;
}

// The register of which `v` is the low or high half.
MReg AArch64InstructionSelector::halfVector(OpId v, bool &is_high) {
  is_high = false;
  const OpId from = halfOf(v, is_high);
  return from == OpId::None ? vectorReg(v) : reg(from);
}

void AArch64InstructionSelector::selectShuffle(OpId op) {
  constexpr RegClass c = RegClass::VR128;
  const OpId a = f->operand(op, 0);
  OpId b = f->operand(op, 1);
  std::span<const uint32_t> mask = f->words(op);
  uint32_t n = mask.size(), size = elementSize(op);
  if (!isVector128(a)) {
    // Joins two halves.
    for (uint32_t i = 0; i != n; ++i)
      if (8 * size * n != 128 || (mask[i] != ~0u && mask[i] != i))
        return fail("shuffle of small vectors");
    bool is_high;
    const MReg low = make(c, MOpcode::COPY, {use(reg(a))});
    if (std::all_of(mask.begin() + n / 2, mask.end(), [](uint32_t i) { return i == ~0u; }))
      return copy(result(op), use(low));
    if (folds(b, Opcode::FPTrunc) && isVector128(f->operand(b, 0)))
      return emit(MOpcode::FCVTN2v, {definition(result(op)), use(low), use(reg(f->operand(b, 0)))});
    const MReg high = halfVector(b, is_high);
    return is_high
               ? emit(MOpcode::INSvlane, {definition(result(op)), use(low), use(high), imm(laneImm(8, 1) | 8 << 11)})
               : emit(MOpcode::ZIP1v2i64, {definition(result(op)), use(low), use(high)});
  }
  if (!isVector128(op)) {
    if (8 * size * n != 64)
      return fail("shuffle to a small vector");
    bool is_high = mask[0] == n;
    for (uint32_t i = 0; i != n; ++i)
      if (mask[i] != ~0u && mask[i] != i + n * is_high)
        return fail("shuffle to a small vector");
    return copy(result(op), use(is_high ? make(c, MOpcode::DUPvlane, {use(reg(a)), imm(laneImm(8, 1))}) : reg(a)));
  }
  if ((*f)[b].opc == Opcode::ConstPoison)
    b = a;
  // <4 x i32> <0, 1, 6, 7> => <2 x i64> <0, 3>
  uint32_t wide_mask[8];
  for (; size != 8; n /= 2, size *= 2) {
    // `mask` can be `wide_mask` and has to stay as it is if a pair does not fit.
    uint32_t pairs[8], i = 0;
    for (; i != n / 2; ++i) {
      const uint32_t low = mask[2 * i], high = mask[2 * i + 1], start = low != ~0u ? low : high - 1;
      if (low == ~0u && high == ~0u)
        pairs[i] = ~0u;
      else if (start % 2 || (high != ~0u && high != start + 1))
        break;
      else
        pairs[i] = start / 2;
    }
    if (i != n / 2)
      break;
    std::copy_n(pairs, n / 2, wide_mask);
    mask = {wide_mask, n / 2};
  }
  const uint32_t log2 = log2Of(size);
  // Whether element i is number want(i) of both operands, or any will do. An element
  // of both is that of the first.
  auto takes = [&](auto want) {
    for (uint32_t i = 0; i != n; ++i)
      if (mask[i] != ~0u && (a == b ? mask[i] % n != want(i) % n : mask[i] != want(i) % (2 * n)))
        return false;
    return true;
  };
  if (takes([](uint32_t i) { return i; }))
    return copy(result(op), use(reg(a)));
  const uint32_t first = std::find_if(mask.begin(), mask.end(), [](uint32_t i) { return i != ~0u; }) - mask.begin();
  if (takes([&](uint32_t) { return mask[first]; })) {
    const OpId from = mask[first] < n ? a : b;
    const uint32_t lane = mask[first] % n;
    const OpId x =
        (*f)[from].opc == Opcode::InsertElement && constInt(f->operand(from, 2)) == lane && size == elementSize(from)
            ? f->operand(from, 1)
            : OpId::None;
    if (x != OpId::None && !isFloatVector(op))
      return emit(size == 8 ? MOpcode::DUPvX : MOpcode::DUPvW,
                  {definition(result(op)), use(reg(x)), imm(laneImm(size))});
    return emit(MOpcode::DUPvlane, {definition(result(op)), use(reg(from)), imm(laneImm(size, lane))});
  }
  struct Pattern {
    MOpcode opc;
    uint32_t (*index)(uint32_t i, uint32_t n);
  };
  static constexpr Pattern patterns[] = {
      {MOpcode::ZIP1v16i8, [](uint32_t i, uint32_t n) { return i / 2 + i % 2 * n; }},
      {MOpcode::ZIP2v16i8, [](uint32_t i, uint32_t n) { return i / 2 + n / 2 + i % 2 * n; }},
      {MOpcode::UZP1v16i8, [](uint32_t i, uint32_t) { return 2 * i; }},
      {MOpcode::UZP2v16i8, [](uint32_t i, uint32_t) { return 2 * i + 1; }},
      {MOpcode::TRN1v16i8, [](uint32_t i, uint32_t n) { return i / 2 * 2 + i % 2 * n; }},
      {MOpcode::TRN2v16i8, [](uint32_t i, uint32_t n) { return i / 2 * 2 + 1 + i % 2 * n; }},
  };
  // The low halves of x[i] >> by, where x has elements of twice the size.
  if (a == b && size < 8 && folds(a, Opcode::BitCast) && takes([](uint32_t i) { return 2 * i; }) &&
      std::all_of(mask.begin() + n / 2, mask.end(), [](uint32_t i) { return i == ~0u; }))
    if (const OpId shifted = f->operand(a, 0); isVector128(shifted) && elementSize(shifted) == 2 * size &&
                                               (folds(shifted, Opcode::LShr) || folds(shifted, Opcode::AShr)))
      if (const std::optional<uint64_t> by = splatInt(f->operand(shifted, 1)); by && *by && *by <= 8 * size)
        return emit(MOpcode::SHRNv,
                    {definition(result(op)), use(reg(f->operand(shifted, 0))), imm((16 * size - *by) << 16)});
  for (const Pattern &p : patterns)
    if (takes([&](uint32_t i) { return p.index(i, n); }))
      return selectPacked(op, at(p.opc, log2), a, b);
  auto rotate = [&](MReg x, MReg y, uint32_t distance) {
    emit(MOpcode::EXTv, {definition(result(op)), use(x), use(y), imm(distance * size << 11)});
  };
  for (uint32_t distance = 1; distance != n; ++distance)
    if (takes([&](uint32_t i) { return i + distance; }))
      return rotate(reg(a), reg(b), distance);
  if (a == b && size < 8) {
    // In reverse order, all or within each half.
    const uint32_t half = n / 2;
    const bool is_all = takes([&](uint32_t i) { return n - 1 - i; });
    if (is_all || takes([&](uint32_t i) { return i ^ (half - 1); })) {
      const MReg x = make(c, at(MOpcode::REV64v16i8, log2), {use(reg(a))});
      return is_all ? rotate(x, x, half) : copy(result(op), use(x));
    }
    // Within each 4 or 2 bytes.
    if (size < 4 && takes([&](uint32_t i) { return i ^ (4 / size - 1); }))
      return emit(at(MOpcode::REV32v16i8, log2), {definition(result(op)), use(reg(a))});
    if (size == 1 && takes([](uint32_t i) { return i ^ 1; }))
      return emit(MOpcode::REV16v16i8, {definition(result(op)), use(reg(a))});
  }
  // All but one element stay where they are.
  for (const OpId base : {a, b})
    for (uint32_t i = 0; i != n; ++i)
      if (mask[i] != ~0u && takes([&](uint32_t j) { return j == i ? mask[i] : j + n * (base != a); }))
        return emit(MOpcode::INSvlane, {definition(result(op)), use(reg(base)), use(reg(mask[i] < n ? a : b)),
                                        imm(laneImm(size, i) | mask[i] % n * size << 11)});
  // By a table of the bytes of each operand. A number above 15 gives 0.
  auto look_up = [&](MReg x, uint32_t base) {
    uint8_t bytes[16];
    for (uint32_t i = 0; i != 16; ++i) {
      const uint32_t from = a == b && mask[i / size] != ~0u ? mask[i / size] % n : mask[i / size];
      bytes[i] = from >= base && from < base + n ? (from - base) * size + i % size : 0xff;
    }
    Bits128 bits;
    memcpy(&bits, bytes, 16);
    const MReg table = newReg(c);
    defineConstant(table, bits);
    return make(c, MOpcode::TBLv, {use(x), use(table)});
  };
  const MReg x = look_up(reg(a), 0);
  if (a == b)
    return copy(result(op), use(x));
  emit(MOpcode::ORRv, {definition(result(op)), use(x), use(look_up(reg(b), n))});
}

// The register of `v`, a vector of 128 or 64 bits. The upper half of the smaller one has any value.
MReg AArch64InstructionSelector::vectorReg(OpId v) {
  return isVector128(v) ? reg(v) : make(RegClass::VR128, MOpcode::COPY, {use(reg(v))});
}

void AArch64InstructionSelector::selectNeon(OpId op, std::span<const OpId> args) {
  const uint64_t word = f->constBits(args[0]);
  const bool is_tied = word >> 32 & 1;
  if (word >> 34)
    return selectNeonTable(op, word, args.subspan(1));
  // FMLA can also negate a factor or take an element of it.
  if ((uint32_t(word) & ~(1u << 22)) == 0x4e20cc00)
    return selectFMA(op, args[2], args[3], args[1]);
  // Calls before and after it can access FPSR.QC.
  out->accesses_float_environment |= word >> 33;
  const bool is_whole = isVector128(op);
  const MReg r = is_whole ? result(op) : newReg(RegClass::VR128);
  MOperand operands[5] = {definition(r)};
  for (size_t i = 1; i != args.size(); ++i)
    operands[i] = use(vectorReg(args[i]));
  operands[args.size()] = imm(uint32_t(word));
  constexpr MOpcode opcodes[2][3] = {{MOpcode::NEONv, MOpcode::NEONvv, MOpcode::NEONvv},
                                     {MOpcode::NEONtv, MOpcode::NEONtv, MOpcode::NEONtvv}};
  emit(opcodes[is_tied][args.size() - 2], std::span<const MOperand>(operands, args.size() + 1));
  if (!is_whole)
    copy(result(op), use(r));
}

// Copies the vectors to V16 and the registers behind it, and sets `uses` to these registers.
void AArch64InstructionSelector::copyToSequence(std::span<const OpId> vectors, MOperand *uses) {
  MReg from[4];
  for (size_t i = 0; i != vectors.size(); ++i)
    from[i] = vectorReg(vectors[i]);
  for (uint32_t i = 0; i != vectors.size(); ++i) {
    copy(V16 + i, use(from[i]));
    uses[i] = {.kind = MOperand::ImplicitUse, .index = V16 + i};
  }
}

// `vectors`: the result for other indices if the word is tied, the table, the indices.
void AArch64InstructionSelector::selectNeonTable(OpId op, uint64_t word, std::span<const OpId> vectors) {
  const bool is_tied = word >> 32 & 1, is_whole = isVector128(op);
  const MReg r = is_whole ? result(op) : newReg(RegClass::VR128);
  MOperand operands[8] = {definition(r)};
  size_t n = 1;
  if (is_tied)
    operands[n++] = use(vectorReg(vectors[0]));
  operands[n++] = use(vectorReg(vectors.back()));
  operands[n++] = imm(uint32_t(word) | (V16 & 31) << 5);
  const std::span<const OpId> table = vectors.subspan(is_tied, (word >> 34) + 1);
  copyToSequence(table, operands + n);
  emit(is_tied ? MOpcode::NEONtbx : MOpcode::NEONtbl, std::span<const MOperand>(operands, n + table.size()));
  if (!is_whole)
    copy(result(op), use(r));
}

void AArch64InstructionSelector::selectNeonLoad(OpId op, std::span<const OpId> args) {
  const uint32_t word = f->constBits(args[0]);
  // The closest call before or after `x` that returns another vector of the same instruction, or None.
  auto find = [&](OpId x, bool is_forward) {
    for (unsigned n = 0; n != 8; ++n) {
      x = is_forward ? f->next(x) : f->prev(x);
      if (x == OpId::None || epoch[x] != epoch[op])
        break;
      if (const Op &def = (*f)[x]; def.opc == Opcode::Call && m.calls[def.extra].kind == Intrinsic::NeonLoad &&
                                   uint32_t(f->constBits(f->operand(x, 0))) == word && f->operand(x, 1) == args[1])
        return x;
    }
    return OpId::None;
  };
  // The first of the calls, which is selected last, becomes the instruction.
  if (const OpId x = find(op, false); x != OpId::None)
    return void(reg(x));
  const uint32_t num = numNeonVectors(word);
  MOperand operands[6] = {use(reg(args[1])), imm(word | (V16 & 31))};
  for (uint32_t i = 0; i != num; ++i)
    operands[2 + i] = {.kind = MOperand::ImplicitDef, .index = V16 + i};
  emit(MOpcode::NEONld, std::span<const MOperand>(operands, 2 + num));
  for (OpId x = op; x != OpId::None; x = find(x, true)) {
    if (!isRequested(x))
      continue;
    const MOperand from = use(V16 + uint32_t(f->constBits(f->operand(x, 0)) >> 32));
    copy(result(x), isVector128(x) ? from : use(make(RegClass::VR128, MOpcode::COPY, {from})));
  }
}

void AArch64InstructionSelector::selectNeonStore(std::span<const OpId> args) {
  const uint32_t word = f->constBits(args[0]), num = numNeonVectors(word);
  MOperand operands[6] = {use(reg(args[1])), imm(word | (V16 & 31))};
  copyToSequence(args.subspan(2, num), operands + 2);
  emit(MOpcode::NEONst, std::span<const MOperand>(operands, 2 + num));
}

void AArch64InstructionSelector::selectVectorInsert(OpId op) {
  if (const std::optional<Bits128> bits = vectorConstant(op))
    return defineConstant(result(op), *bits);
  const OpId base = f->operand(op, 0), x = f->operand(op, 1);
  const std::optional<uint64_t> index = constInt(f->operand(op, 2));
  const unsigned size = elementSize(op);
  const bool is_poison = (*f)[base].opc == Opcode::ConstPoison, is_fp = isFloatVector(op);
  if (!index || *index >= m.types[(*f)[op].type].size / size || (is_fp && size < 4))
    return fail("vector element");
  if (is_poison && !*index) {
    // The other elements may have any value.
    const RegClass c = size == 8 ? RegClass::FR64 : RegClass::FR32;
    if (!is_fp && size >= 4 && foldsLoad(x))
      return copy(result(op), use(make(c, at(MOpcode::LDRSui, size == 8), {mem(loadMem(x))})));
    return copy(result(op),
                use(is_fp ? reg(x) : make(c, size == 8 ? MOpcode::FMOVXDr : MOpcode::FMOVWSr, {use(reg(x))})));
  }
  const uint32_t lane = laneImm(size, *index);
  const MReg r = isVector128(op) ? result(op) : newReg(RegClass::VR128), v = vectorReg(base);
  if (is_fp)
    emit(MOpcode::INSvlane,
         {definition(r), use(v), use(make(RegClass::VR128, MOpcode::COPY, {use(reg(x))})), imm(lane)});
  else
    emit(size == 8 ? MOpcode::INSvX : MOpcode::INSvW, {definition(r), use(v), use(reg(x)), imm(lane)});
  if (!isVector128(op))
    copy(result(op), use(r));
}

void AArch64InstructionSelector::selectVectorExtract(OpId op) {
  const OpId from = f->operand(op, 0);
  const std::optional<uint64_t> index = constInt(f->operand(op, 1));
  const unsigned size = elementSize(from);
  if (!index || *index >= m.types[(*f)[from].type].size / size)
    return fail("vector element");
  const MReg v = vectorReg(from), r = result(op);
  if (isFloatVector(from))
    return copy(r, use(*index ? make(RegClass::VR128, MOpcode::DUPvlane, {use(v), imm(laneImm(size, *index))}) : v));
  emit(size == 8 ? MOpcode::UMOVXv : MOpcode::UMOVWv, {definition(r), use(v), imm(laneImm(size, *index))});
}

//===----------------------------------------------------------------------===//
// Casts
//===----------------------------------------------------------------------===//

void AArch64InstructionSelector::selectVectorCast(OpId op) {
  constexpr RegClass c = RegClass::VR128;
  const Opcode opc = (*f)[op].opc;
  const OpId from = f->operand(op, 0);
  const TypeInfo &from_type = m.types[(*f)[from].type];
  const unsigned size = elementSize(op), from_size = elementSize(from);
  const bool from128 = isVector128(from), to128 = isVector128(op);
  // Extended to twice the size.
  auto extend = [&](bool is_signed) {
    bool is_high;
    const MReg v = halfVector(from, is_high);
    return make(c, at(is_signed ? MOpcode::SSHLLvi : MOpcode::USHLLvi, is_high), {use(v), imm(8 * from_size << 16)});
  };
  auto unary = [&](MOpcode first, MReg v) { emit(at(first, size == 8), {definition(result(op)), use(v)}); };
  switch (opc) {
  case Opcode::BitCast:
    // From an integer of 128 bits.
    if (!from128 || !to128)
      break;
    return copy(result(op), use(reg(from)));
  case Opcode::ZExt:
  case Opcode::SExt:
    if (from_type.kind == TypeKind::Vector && !from128 && to128 && size == 2 * from_size)
      return copy(result(op), use(extend(opc == Opcode::SExt)));
    if (opc == Opcode::ZExt || from_type.kind != TypeKind::Other ||
        ((*f)[from].opc != Opcode::ICmp && (*f)[from].opc != Opcode::FCmp) || elementSize(f->operand(from, 0)) != size)
      break;
    return selectVectorCompare(from, result(op));
  case Opcode::SIToFP:
  case Opcode::UIToFP: {
    const bool is_signed = opc == Opcode::SIToFP;
    const MOpcode convert = is_signed ? MOpcode::SCVTFv4f32 : MOpcode::UCVTFv4f32;
    if (from128 && to128 && size == from_size && size >= 4)
      return unary(convert, reg(from));
    if (!from128 && to128 && size == 8 && from_size == 4)
      return unary(convert, extend(is_signed));
    break;
  }
  case Opcode::FPToSI:
  case Opcode::FPToUI:
    if (from128 && to128 && size == from_size)
      return unary(opc == Opcode::FPToSI ? MOpcode::FCVTZSv4f32 : MOpcode::FCVTZUv4f32, reg(from));
    break;
  case Opcode::FPExt: {
    if (!to128 || size != 8 || from_size != 4)
      break;
    bool is_high;
    const MReg v = halfVector(from, is_high);
    return emit(is_high ? MOpcode::FCVTL2v : MOpcode::FCVTLv, {definition(result(op)), use(v)});
  }
  case Opcode::FPTrunc:
    if (!from128 || size != 4 || from_size != 8)
      break;
    return copy(result(op), use(make(c, MOpcode::FCVTNv, {use(reg(from))})));
  default:
    break;
  }
  fail("cast of vectors");
}

bool AArch64InstructionSelector::selectVector(OpId op) {
  const Op &def = (*f)[op];
  const bool is_vector = isVector128(op);
  if (isBinary(def.opc))
    return is_vector && (selectVectorBinary(op), true);
  if (isCast(def.opc))
    return (is_vector || isVector128(f->operand(op, 0))) && (selectVectorCast(op), true);
  switch (def.opc) {
  case Opcode::FNeg:
    if (is_vector)
      emit(at(MOpcode::FNEGv4f32, elementSize(op) == 8), {definition(result(op)), use(reg(f->operand(op, 0)))});
    return is_vector;
  case Opcode::Select:
    return is_vector && m.types[(*f)[f->operand(op, 0)].type].kind != TypeKind::Int && (selectVectorMinMax(op), true);
  case Opcode::ShuffleVector:
    return selectShuffle(op), true;
  case Opcode::InsertElement:
    return typeOf(op).isScalar() && (selectVectorInsert(op), true);
  case Opcode::ExtractElement:
    return typeOf(f->operand(op, 0)).isScalar() && (selectVectorExtract(op), true);
  default:
    return false;
  }
}
} // namespace lamvil
