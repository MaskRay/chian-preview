//===- SelectVectors.cpp - Vectors of 128 bits for -O2 --------------------===//
// With SSE2. The IR may only have what an instruction or a short sequence does;
// a pass splits everything else.
#include "Target/X86/Select.h"

namespace lamvil {
void X86InstructionSelector::defineConstant(MReg r, Bits128 bits) {
  if (!bits.lo && !bits.hi)
    return emit(MOpcode::V_SET0, {definition(r)});
  if (!~bits.lo && !~bits.hi)
    return emit(MOpcode::V_SETALLONES, {definition(r)});
  emit(MOpcode::MOVUPSrm, {definition(r), mem(constantMem(bits.lo, bits.hi, 16))});
}

// Whether each lane of `width` bits is less than 1 << `bits`.
bool X86InstructionSelector::lanesFit(OpId v, unsigned width, unsigned bits, unsigned depth) {
  while ((*f)[v].opc == Opcode::BitCast)
    v = f->operand(v, 0);
  if (const std::optional<Bits128> c = vectorConstant(v)) {
    for (unsigned i = 0; i != 64; i += width)
      if (const uint64_t mask = ~0ull >> (64 - width); (c->lo >> i & mask) >> bits || (c->hi >> i & mask) >> bits)
        return false;
    return true;
  }
  if ((*f)[v].opc == Opcode::ConstPoison)
    return true;
  if (!depth || !isVector128(v))
    return false;
  const unsigned own = 8 * elementSize(v);
  auto operand_fits = [&](unsigned i, unsigned w) { return lanesFit(f->operand(v, i), w, bits, depth - 1); };
  switch ((*f)[v].opc) {
  case Opcode::And:
    return operand_fits(0, width) || operand_fits(1, width);
  case Opcode::Or:
    return operand_fits(0, width) && operand_fits(1, width);
  case Opcode::LShr:
    if (const std::optional<uint64_t> n = splatInt(f->operand(v, 1)); n && own == width)
      return *n < width && width - *n <= bits;
    return false;
  case Opcode::ShuffleVector:
    // Elements with zeros in between.
    if (const std::span<const uint32_t> mask = f->words(v); 2 * own == width && lanesFit(f->operand(v, 1), own, 0)) {
      const uint32_t n = 128 / own;
      bool is_extended = true;
      for (uint32_t i = 1; i < n; i += 2)
        is_extended &= mask[i] != ~0u && mask[i] >= n;
      if (is_extended)
        return own <= bits || operand_fits(0, own);
    }
    // The low halves of wider lanes.
    return own == width && width < 64 && isEvenElements(v) && operand_fits(0, 2 * width) && operand_fits(1, 2 * width);
  default:
    return false;
  }
}

// Whether each element of `v`, of 32 bits, is a signed number of 16 bits.
bool X86InstructionSelector::isSigned16(OpId v) {
  if ((*f)[v].opc == Opcode::AShr) {
    const std::optional<uint64_t> n = splatInt(f->operand(v, 1));
    return n && *n >= 16;
  }
  const std::optional<uint64_t> c = splatInt(v);
  return (c && int32_t(*c) == int16_t(*c)) || lanesFit(v, 32, 15);
}

// Whether each lane of `width` bits is 0 or -1.
bool X86InstructionSelector::isMask(OpId v, unsigned width, unsigned depth) {
  while ((*f)[v].opc == Opcode::BitCast)
    v = f->operand(v, 0);
  if ((*f)[v].opc == Opcode::ConstPoison)
    return true;
  if (!depth || !isVector128(v))
    return false;
  const unsigned own = 8 * elementSize(v);
  auto is_mask = [&](unsigned i, unsigned w) { return isMask(f->operand(v, i), w, depth - 1); };
  switch ((*f)[v].opc) {
  case Opcode::SExt:
    return own >= width && m.types[(*f)[f->operand(v, 0)].type].kind == TypeKind::Other;
  case Opcode::And:
  case Opcode::Or:
  case Opcode::Xor:
    return is_mask(0, width) && is_mask(1, width);
  case Opcode::ConstNull:
    return true;
  case Opcode::ConstSplat:
    return own >= width && (!f->constBits(v) || !(~f->constBits(v) << (64 - own)));
  case Opcode::ShuffleVector:
    return own == width && isEvenElements(v) && is_mask(0, 2 * width) && is_mask(1, 2 * width);
  default:
    return false;
  }
}

// `v` from memory, if that is possible, or a register.
MOperand X86InstructionSelector::vectorOperand(OpId v, bool &is_mem) {
  OpId load = v;
  while ((*f)[load].opc == Opcode::BitCast)
    load = f->operand(load, 0);
  is_mem = foldsLoad(v) && (has(x86_avx) || ((*f)[load].flags & AlignMask) >= 4);
  return is_mem ? mem(loadMem(v)) : use(reg(v));
}

void X86InstructionSelector::selectVectorInstruction(OpId op, MOpcode opc, std::span<const OpId> args) {
  MOperand operands[4] = {definition(result(op))};
  size_t n = 1;
  std::optional<MReg> third;
  for (size_t i = 0; i != args.size(); ++i) {
    if (m.types[(*f)[args[i]].type].kind != TypeKind::Vector)
      operands[n++] = imm(f->constBits(args[i]));
    else if (i < 2)
      operands[n++] = use(reg(args[i]));
    else
      third = reg(args[i]);
  }
  if (opc == MOpcode::PBLENDVBrr0 && has(x86_avx))
    return emit(MOpcode::VPBLENDVBrrr, {operands[0], operands[1], operands[2], use(*third)});
  // The instruction reads it from xmm0.
  if (third)
    emit(MOpcode::COPY, {definition(XMM0), use(*third)});
  emit(opc, std::span(operands, n));
}

void X86InstructionSelector::selectVectorTest(OpId op, CC condition, std::span<const OpId> args) {
  emit(MOpcode::PTESTrr, {use(reg(args[0])), use(reg(args[1]))});
  const MReg bit = make(RegClass::GR8, MOpcode::SETCCr, {imm(uint8_t(condition))});
  emit(MOpcode::MOVZX32rr8, {definition(result(op)), use(bit)});
}

// `opc` of two registers, or of a register and memory if that is possible.
void X86InstructionSelector::selectPacked(OpId op, MOpcode opc, OpId l, OpId r) {
  bool is_mem;
  const MReg a = reg(l);
  const MOperand b = vectorOperand(r, is_mem);
  emit(at(opc, is_mem), {definition(result(op)), use(a), b});
}

// By what the result overwrites. The digits of the instructions say which operands are multiplied and added:
// vfmadd213 a, b, c: a = b * a + c; vfmadd231: a = b * c + a; vfmadd132: a = a * c + b. Only c can be memory.
enum FusedForm { Form213r, Form213m, Form231r, Form231m, Form132m };

void X86InstructionSelector::selectFused(OpId op, OpId x, OpId y, OpId z) {
  const bool is_vector = isVector128(op);
  bool is_mem, negates_product = false, negates_sum = false;
  for (OpId *v : {&x, &y, &z})
    if ((*f)[*v].opc == Opcode::FNeg && !isRequested(*v))
      *v = f->operand(*v, 0), (v == &z ? negates_sum : negates_product) ^= true;
  auto is_memory = [&](OpId v) {
    return foldsLoad(v) || (!is_vector && (*f)[v].opc == Opcode::ConstFP && f->constBits(v) && !isRequested(v));
  };
  auto memory = [&](OpId v) { return is_vector ? vectorOperand(v, is_mem) : floatOperand(v, is_mem); };
  auto select = [&](FusedForm form, OpId a, OpId b, OpId c) {
    const MOpcode opc = at(MOpcode::VFMADD213SSr, 40 * negates_product + 20 * negates_sum + 4 * form + 2 * is_vector +
                                                      (is_vector ? elementSize(op) : scalarTy(op).size) / 8);
    // Before the others, which can be the same constant and put it in a register.
    const MOperand last = form != Form213r && form != Form231r ? memory(c) : use(reg(c));
    emit(opc, {definition(result(op)), use(reg(a)), use(reg(b)), last});
  };
  // Whether `v` can share the register of the result.
  auto ends = [&](OpId v) { return f->hasOneUse(v) && (*f)[v].block == (*f)[op].block; };
  // Whether `v` is the phi that gets the result.
  auto is_next = [&](OpId v) {
    if ((*f)[v].opc == Opcode::Phi)
      for (const UseRef u : f->uses(op))
        if (u.user == v)
          return true;
    return false;
  };
  if (is_memory(x))
    std::swap(x, y);
  if (is_memory(z))
    return select(Form213m, x, y, z);
  const bool overwrites_sum = is_next(z) || (ends(z) && !is_next(x) && !is_next(y));
  if (is_memory(y))
    return overwrites_sum ? select(Form231m, z, x, y) : select(Form132m, x, z, y);
  overwrites_sum ? select(Form231r, z, x, y) : select(Form213r, x, y, z);
}

void X86InstructionSelector::selectVectorBinary(OpId op) {
  constexpr RegClass c = RegClass::VR128;
  const Opcode opc = (*f)[op].opc;
  OpId l = f->operand(op, 0), r = f->operand(op, 1);
  const unsigned size = elementSize(op), n = log2Of(size);
  auto packed = [&](MOpcode first) { return selectPacked(op, at(first, 2 * n), l, r); };
  auto is_not = [&](OpId v) {
    return (*f)[v].opc == Opcode::Xor && splatInt(f->operand(v, 1)) == ~0ull >> (64 - 8 * size);
  };
  const bool is_double = size == 8;
  switch (opc) {
  case Opcode::Add:
    return packed(MOpcode::PADDBrr);
  case Opcode::Sub:
    return packed(MOpcode::PSUBBrr);
  case Opcode::And:
    if (is_not(l))
      std::swap(l, r);
    if (is_not(r))
      return selectPacked(op, MOpcode::ANDNPSrr, f->operand(r, 0), l);
    return selectPacked(op, MOpcode::ANDPSrr, l, r);
  case Opcode::Or:
    return selectPacked(op, MOpcode::ORPSrr, l, r);
  case Opcode::Xor:
    return selectPacked(op, MOpcode::XORPSrr, l, r);
  case Opcode::FAdd:
    if (const auto i = fusedOperand(op); i && has(x86_fma)) {
      const OpId product = f->operand(op, *i);
      return selectFused(op, f->operand(product, 0), f->operand(product, 1), f->operand(op, !*i));
    }
    return selectPacked(op, at(MOpcode::ADDPSrr, 2 * is_double), l, r);
  case Opcode::FSub:
    return selectPacked(op, at(MOpcode::SUBPSrr, 2 * is_double), l, r);
  case Opcode::FMul:
    return selectPacked(op, at(MOpcode::MULPSrr, 2 * is_double), l, r);
  case Opcode::FDiv:
    return selectPacked(op, at(MOpcode::DIVPSrr, 2 * is_double), l, r);
  case Opcode::Shl:
  case Opcode::LShr:
  case Opcode::AShr: {
    if (size == 1 || (opc == Opcode::AShr && size == 8))
      return fail("shift of a vector");
    const MOpcode shift = at(opc == Opcode::Shl    ? MOpcode::PSLLWri
                             : opc == Opcode::LShr ? MOpcode::PSRLWri
                                                   : MOpcode::PSRAWri,
                             2 * (n - 1));
    if (const std::optional<uint64_t> bits = splatInt(r))
      return emit(shift, {definition(result(op)), use(reg(l)), imm(std::min<uint64_t>(*bits, 8 * size))});
    const OpId by = splatScalar(r);
    if (by == OpId::None && has(x86_avx2) && size >= 4)
      return selectPacked(op,
                          opc == Opcode::AShr ? MOpcode::VPSRAVDrr
                                              : at(MOpcode::VPSLLVDrr, 4 * (opc == Opcode::LShr) + 2 * is_double),
                          l, r);
    if (by == OpId::None)
      return fail("shift of a vector");
    // The instruction reads 64 bits.
    const MReg count = make(c, MOpcode::MOV64toPQIrr, {use(extend(by, /*is_signed=*/false, 64))});
    return emit(at(shift, 1), {definition(result(op)), use(reg(l)), use(count)});
  }
  case Opcode::Mul: {
    if (size == 2)
      return selectPacked(op, MOpcode::PMULLWrr, l, r);
    if (size == 1)
      return fail("product of a vector");
    if (size == 4 && isSigned16(l) && isSigned16(r)) {
      // This adds the product of the upper halves, one of which has to be 0.
      auto is_extended = [&](OpId v) { return (*f)[v].opc == Opcode::AShr && splatInt(f->operand(v, 1)) == 16; };
      if (lanesFit(l, 32, 15) || (is_extended(l) && !lanesFit(r, 32, 15)))
        std::swap(l, r);
      if (lanesFit(r, 32, 15))
        return selectPacked(op, MOpcode::PMADDWDrr, l, r);
      const MReg low_half = is_extended(r) ? make(c, MOpcode::PSRLDri, {use(reg(f->operand(r, 0))), imm(16)})
                                           : make(c, MOpcode::ANDPSrm,
                                                  {use(reg(r)), mem(constantMem(0xffff0000ffff, 0xffff0000ffff, 16))});
      return emit(MOpcode::PMADDWDrr, {definition(result(op)), use(reg(l)), use(low_half)});
    }
    if (size == 8 && lanesFit(l, 64, 32) && lanesFit(r, 64, 32)) {
      // PMULUDQ does not read the upper halves of the elements.
      auto without_mask = [&](OpId v) {
        return (*f)[v].opc == Opcode::And && splatInt(f->operand(v, 1)) == 0xffffffff ? f->operand(v, 0) : v;
      };
      return selectPacked(op, MOpcode::PMULUDQrr, without_mask(l), without_mask(r));
    }
    if (size == 4 && has(x86_sse41))
      return selectPacked(op, MOpcode::PMULLDrr, l, r);
    const MReg a = reg(l), b = reg(r);
    const MReg low = make(c, MOpcode::PMULUDQrr, {use(a), use(b)});
    if (size == 4) {
      // The products of the elements 1 and 3 next to those of 0 and 2.
      const MReg a_odd = make(c, MOpcode::PSHUFDri, {use(a), imm(0xf5)});
      const MReg b_odd =
          splatInt(r) || splatScalar(r) != OpId::None ? b : make(c, MOpcode::PSHUFDri, {use(b), imm(0xf5)});
      const MReg odd = make(c, MOpcode::PMULUDQrr, {use(a_odd), use(b_odd)});
      const MReg x = make(c, MOpcode::PSHUFDri, {use(low), imm(0xe8)});
      const MReg y = make(c, MOpcode::PSHUFDri, {use(odd), imm(0xe8)});
      return emit(MOpcode::PUNPCKLDQrr, {definition(result(op)), use(x), use(y)});
    }
    MReg high = no_mreg;
    auto add_product = [&](MReg x, OpId other, MReg y) {
      if (lanesFit(other, 64, 32))
        return;
      const MReg upper = make(c, MOpcode::PSRLQri, {use(y), imm(32)});
      const MReg product = make(c, MOpcode::PMULUDQrr, {use(upper), use(x)});
      high = high == no_mreg ? product : make(c, MOpcode::PADDQrr, {use(high), use(product)});
    };
    add_product(b, l, a);
    add_product(a, r, b);
    high = make(c, MOpcode::PSLLQri, {use(high), imm(32)});
    return emit(MOpcode::PADDQrr, {definition(result(op)), use(low), use(high)});
  }
  default:
    return fail("operation on vectors");
  }
}

// A mask of -1 where the comparison `op` holds.
void X86InstructionSelector::selectVectorCompare(OpId op, MReg to) {
  OpId l = f->operand(op, 0), r = f->operand(op, 1);
  if (!isVector128(l))
    return fail("compare of small vectors");
  const unsigned size = elementSize(l);
  bool is_mem;
  if ((*f)[op].opc == Opcode::FCmp) {
    static constexpr int8_t sse[] = {-1, 0, 1, 2, 1, 2, -1, 7, 3, -1, 6, 5, 6, 5, 4, -1};
    const unsigned pred = (*f)[op].flags >> PredShift;
    if (sse[pred] < 0)
      return fail("compare of vectors");
    if (pred == OGT || pred == OGE || pred == ULT || pred == ULE)
      std::swap(l, r);
    const MReg a = reg(l);
    const MOperand b = vectorOperand(r, is_mem);
    return emit(at(size == 8 ? MOpcode::CMPPDrri : MOpcode::CMPPSrri, is_mem),
                {definition(to), use(a), b, imm(sse[pred])});
  }
  const Pred pred = getPred((*f)[op]);
  if ((pred != Pred::EQ && pred != Pred::SGT && pred != Pred::SLT) ||
      (size == 8 && !has(pred == Pred::EQ ? x86_sse41 : x86_sse42)))
    return fail("compare of vectors");
  if (pred == Pred::SLT)
    std::swap(l, r);
  const MReg a = reg(l);
  const MOperand b = vectorOperand(r, is_mem);
  const MOpcode opc = size == 8
                          ? at(pred == Pred::EQ ? MOpcode::PCMPEQQrr : MOpcode::PCMPGTQrr, is_mem)
                          : at(pred == Pred::EQ ? MOpcode::PCMPEQBrr : MOpcode::PCMPGTBrr, 2 * log2Of(size) + is_mem);
  emit(opc, {definition(to), use(a), b});
}

// The lesser or greater of two vectors, or the elements of one where a mask is set, and of the other elsewhere.
void X86InstructionSelector::selectVectorSelect(OpId op) {
  const OpId cond = f->operand(op, 0), t = f->operand(op, 1), e = f->operand(op, 2);
  // LowerVectors makes this of a mask. Of other numbers, only the minimum and the maximum with 0 are of this form:
  // v < 0 ? v : 0
  if ((*f)[cond].opc == Opcode::ICmp && getPred((*f)[cond]) == Pred::SLT && splatInt(f->operand(cond, 1)) == 0 &&
      splatInt(t) != 0 && splatInt(e) != 0 && has(x86_sse41)) {
    const OpId args[] = {e, t, f->operand(cond, 0)};
    return selectVectorInstruction(op, MOpcode::PBLENDVBrr0, args);
  }
  if (((*f)[cond].opc != Opcode::ICmp && (*f)[cond].opc != Opcode::FCmp) || f->operand(cond, 0) != t ||
      f->operand(cond, 1) != e)
    return fail("select of vectors");
  const unsigned size = elementSize(op);
  if ((*f)[cond].opc == Opcode::FCmp) {
    const unsigned pred = (*f)[cond].flags >> PredShift;
    if (pred != OLT && pred != OGT)
      return fail("select of vectors");
    return selectPacked(op, at(pred == OLT ? MOpcode::MINPSrr : MOpcode::MAXPSrr, 2 * (size == 8)), t, e);
  }
  const Pred pred = getPred((*f)[cond]);
  const bool is_signed = pred == Pred::SLT || pred == Pred::SGT, is_less = pred == Pred::SLT || pred == Pred::ULT;
  if ((!is_signed && !is_less && pred != Pred::UGT) || size == 8 || (size != (is_signed ? 2 : 1) && !has(x86_sse41)))
    return fail("select of vectors");
  // By signedness, by whether it is the lesser one, and by size.
  static constexpr MOpcode opcodes[2][2][3] = {{{MOpcode::PMAXUBrr, MOpcode::PMAXUWrr, MOpcode::PMAXUDrr},
                                                {MOpcode::PMINUBrr, MOpcode::PMINUWrr, MOpcode::PMINUDrr}},
                                               {{MOpcode::PMAXSBrr, MOpcode::PMAXSWrr, MOpcode::PMAXSDrr},
                                                {MOpcode::PMINSBrr, MOpcode::PMINSWrr, MOpcode::PMINSDrr}}};
  selectPacked(op, opcodes[is_signed][is_less][log2Of(size)], t, e);
}

void X86InstructionSelector::selectShuffle(OpId op) {
  constexpr RegClass c = RegClass::VR128;
  OpId a = f->operand(op, 0), b = f->operand(op, 1);
  const std::span<const uint32_t> mask = f->words(op);
  const uint32_t n = mask.size(), size = elementSize(op);
  // Whether element i is one of the operands' number `want`, or any will do.
  auto matches = [&](auto want) {
    for (uint32_t i = 0; i != n; ++i)
      if (mask[i] != ~0u && mask[i] != want(i))
        return false;
    return true;
  };
  if (!isVector128(a)) {
    // Joins two halves.
    if (8 * size * n != 128 || !matches([&](uint32_t i) { return i; }))
      return fail("shuffle of small vectors");
    const MReg low = toVector(reg(a));
    if (matches([&](uint32_t i) { return i < n / 2 ? i : ~0u; }))
      return copy(result(op), use(low));
    return emit(MOpcode::PUNPCKLQDQrr, {definition(result(op)), use(low), use(toVector(reg(b)))});
  }
  if (!isVector128(op)) {
    if (8 * size * n != 64 || !matches([&](uint32_t i) { return i; }))
      return fail("shuffle to a small vector");
    return copy(result(op), use(reg(a)));
  }
  if ((*f)[b].opc == Opcode::ConstPoison)
    b = a;
  // An element of both operands is that of the first.
  auto from = [&](uint32_t i) { return mask[i] == ~0u ? ~0u : a == b ? mask[i] % n : mask[i]; };
  auto takes = [&](auto want) {
    for (uint32_t i = 0; i != n; ++i)
      if (from(i) != ~0u && from(i) != (a == b ? want(i) % n : want(i)))
        return false;
    return true;
  };
  // Bytes that move towards one end, and zeros behind them.
  if (size == 1 && mask[0] != ~0u) {
    const uint32_t first = mask[0];
    if (matches([&](uint32_t i) { return first + i; })) {
      if ((*f)[b].opc == Opcode::ConstNull)
        return emit(MOpcode::PSRLDQri, {definition(result(op)), use(reg(a)), imm(first)});
      if ((*f)[a].opc == Opcode::ConstNull)
        return emit(MOpcode::PSLLDQri, {definition(result(op)), use(reg(b)), imm(16 - first)});
    }
  }
  for (bool high : {false, true})
    if (takes([&](uint32_t i) { return i / 2 + (high ? n / 2 : 0) + (i & 1) * n; }))
      return selectPacked(op, at(high ? MOpcode::PUNPCKHBWrr : MOpcode::PUNPCKLBWrr, 2 * log2Of(size)), a, b);
  if (size >= 4) {
    // As four elements of 32 bits.
    uint32_t wide[4];
    for (uint32_t i = 0; i != 4; ++i) {
      const uint32_t x = from(size == 8 ? i / 2 : i);
      wide[i] = x == ~0u ? i % 4 + (i < 2 ? 0 : a == b ? 0 : 4) : size == 8 ? 2 * x + (i & 1) : x;
    }
    unsigned bits = 0;
    for (uint32_t i = 0; i != 4; ++i)
      bits |= wide[i] % 4 << 2 * i;
    if (a == b)
      return emit(MOpcode::PSHUFDri, {definition(result(op)), use(reg(a)), imm(bits)});
    const bool a_first = wide[0] < 4 && wide[1] < 4 && wide[2] >= 4 && wide[3] >= 4;
    if (!a_first && !(wide[0] >= 4 && wide[1] >= 4 && wide[2] < 4 && wide[3] < 4))
      return fail("shuffle");
    if (!a_first)
      std::swap(a, b);
    bool is_mem;
    const MReg x = reg(a);
    const MOperand y = vectorOperand(b, is_mem);
    return emit(at(MOpcode::SHUFPSrri, is_mem), {definition(result(op)), use(x), y, imm(bits)});
  }
  if (takes([](uint32_t i) { return 2 * i; })) {
    // The packs saturate, so the wider elements must fit.
    const bool is_mask = isMask(a, 16 * size) && isMask(b, 16 * size);
    auto fit = [&](OpId v) {
      if (is_mask || lanesFit(v, 16 * size, size == 2 ? 15 : 8))
        return reg(v);
      if (size == 1)
        return make(c, MOpcode::ANDPSrm, {use(reg(v)), mem(splat(0x00ff00ff, /*is64=*/false))});
      return make(c, MOpcode::PSRADri, {use(make(c, MOpcode::PSLLDri, {use(reg(v)), imm(16)})), imm(16)});
    };
    const MReg x = fit(a), y = a == b ? x : fit(b);
    return emit(size == 2 ? MOpcode::PACKSSDWrr
                : is_mask ? MOpcode::PACKSSWBrr
                          : MOpcode::PACKUSWBrr,
                {definition(result(op)), use(x), use(y)});
  }
  if (size == 2 && a == b) {
    // Each half within itself.
    unsigned low = 0, high = 0;
    for (uint32_t i = 0; i != 4; ++i) {
      const uint32_t x = from(i) == ~0u ? i : from(i), y = from(i + 4) == ~0u ? i + 4 : from(i + 4);
      if (x >= 4 || y < 4)
        return fail("shuffle");
      low |= x << 2 * i, high |= (y - 4) << 2 * i;
    }
    constexpr unsigned same = 0xe4;
    if (high == same)
      return emit(MOpcode::PSHUFLWri, {definition(result(op)), use(reg(a)), imm(low)});
    const MReg x = low == same ? reg(a) : make(c, MOpcode::PSHUFLWri, {use(reg(a)), imm(low)});
    return emit(MOpcode::PSHUFHWri, {definition(result(op)), use(x), imm(high)});
  }
  fail("shuffle");
}

// Computes an insertion into element 0 of `base` whose element `x` is base[0] + y, or with another operator, in one
// instruction. Returns false if it is none.
bool X86InstructionSelector::selectOnFirst(OpId op, OpId base, OpId x) {
  const Opcode opc = (*f)[x].opc;
  if ((opc != Opcode::FAdd && opc != Opcode::FSub && opc != Opcode::FMul && opc != Opcode::FDiv) || isRequested(x) ||
      !f->hasOneUse(x) || (*f)[x].block != (*f)[op].block || (has(x86_fma) && fusedOperand(x)))
    return false;
  auto is_first = [&](OpId v) {
    return (*f)[v].opc == Opcode::ExtractElement && f->operand(v, 0) == base && constInt(f->operand(v, 1)) == 0;
  };
  OpId y = f->operand(x, 1);
  if (!is_first(f->operand(x, 0))) {
    if ((opc != Opcode::FAdd && opc != Opcode::FMul) || !is_first(y))
      return false;
    y = f->operand(x, 0);
  }
  const MOpcode first = opc == Opcode::FAdd   ? MOpcode::ADDSSrr_Int
                        : opc == Opcode::FSub ? MOpcode::SUBSSrr_Int
                        : opc == Opcode::FMul ? MOpcode::MULSSrr_Int
                                              : MOpcode::DIVSSrr_Int;
  bool is_mem;
  const MOperand by = floatOperand(y, is_mem);
  emit(at(first, 2 * (elementSize(op) == 8) + is_mem), {definition(result(op)), use(reg(base)), by});
  return true;
}

void X86InstructionSelector::selectVectorInsert(OpId op) {
  constexpr RegClass c = RegClass::VR128;
  if (const std::optional<Bits128> bits = vectorConstant(op))
    return defineConstant(result(op), *bits);
  const OpId base = f->operand(op, 0), x = f->operand(op, 1);
  const std::optional<uint64_t> index = constInt(f->operand(op, 2));
  const unsigned size = elementSize(op);
  const bool is_poison = (*f)[base].opc == Opcode::ConstPoison, is_fp = isFloatVector(op);
  if (!index || *index >= 16 / size)
    return fail("vector element");
  if (size <= 2 && is_poison && !*index)
    return emit(MOpcode::MOVDI2PDIrr, {definition(result(op)), use(extend(x, /*is_signed=*/false))});
  if (size == 2 || (has(x86_sse41) && (size == 1 || (size == 4 && *index)))) {
    if (is_fp)
      return emit(MOpcode::INSERTPSrri,
                  {definition(result(op)), use(reg(base)), use(toVector(reg(x))), imm(*index << 4)});
    const MOpcode opc = size == 1 ? MOpcode::PINSRBrri : size == 2 ? MOpcode::PINSRWrri : MOpcode::PINSRDrri;
    const bool is_mem = foldsLoad(x);
    // The instructions ignore the upper bits of a register.
    const MOperand from = is_mem ? mem(loadMem(x)) : use(reg(x));
    return emit(at(opc, is_mem), {definition(result(op)), use(reg(base)), from, imm(*index)});
  }
  if (size == 1)
    return fail("small vector element");
  if (!*index && is_fp && selectOnFirst(op, base, x))
    return;
  const std::optional<Bits128> rest = vectorConstant(base);
  const bool is_zero = !*index && rest && !rest->lo && !rest->hi;
  if (size == 8 && !is_poison && !is_zero && foldsLoad(x)) {
    const MOperand from = mem(loadMem(x));
    return emit(*index ? MOpcode::MOVHPDrm : MOpcode::MOVLPDrm, {definition(result(op)), use(reg(base)), from});
  }
  const bool is_mem = is_zero && foldsLoad(x);
  const MReg v = is_mem  ? toVector(make(size == 8 ? RegClass::FR64 : RegClass::FR32,
                                         size == 8 ? MOpcode::MOVSDrm_alt : MOpcode::MOVSSrm_alt, {mem(loadMem(x))}))
                 : is_fp ? toVector(reg(x))
                         : make(c, size == 8 ? MOpcode::MOV64toPQIrr : MOpcode::MOVDI2PDIrr, {use(reg(x))});
  if (!*index) {
    // The instructions clear the other elements, except for a number that is in a vector register.
    if (is_poison || (is_zero && (is_mem || !is_fp)))
      return copy(result(op), use(v));
    if (is_zero && size == 8)
      return emit(MOpcode::MOVZPQILo2PQIrr, {definition(result(op)), use(v)});
    return emit(size == 8 ? MOpcode::MOVSDrr : MOpcode::MOVSSrr, {definition(result(op)), use(reg(base)), use(v)});
  }
  if (size == 4)
    return fail("vector element");
  emit(MOpcode::PUNPCKLQDQrr, {definition(result(op)), use(is_poison ? v : reg(base)), use(v)});
}

void X86InstructionSelector::selectVectorExtract(OpId op) {
  constexpr RegClass c = RegClass::VR128;
  const OpId from = f->operand(op, 0);
  const std::optional<uint64_t> index = constInt(f->operand(op, 1));
  const unsigned size = elementSize(from);
  if (!index || *index >= 16 / size)
    return fail("vector element");
  const MReg v = reg(from), r = result(op);
  const bool is_int = !isFloatVector(from);
  if (has(x86_sse41) && is_int && *index && (size >= 4 || (size == 1 && *index & 1)))
    return emit(size == 1   ? MOpcode::PEXTRBrri
                : size == 4 ? MOpcode::PEXTRDrri
                            : MOpcode::PEXTRQrri,
                {definition(r), use(v), imm(*index)});
  if (size <= 2) {
    const MReg word = make(RegClass::GR32, MOpcode::PEXTRWrri, {use(v), imm(*index * size / 2)});
    return size == 1 && *index & 1 ? emit(MOpcode::SHR32ri, {definition(r), use(word), imm(8)}) : copy(r, use(word));
  }
  const unsigned to_low = size == 8 ? 0xee : 0xe4 | *index;
  const MReg low = *index ? make(c, MOpcode::PSHUFDri, {use(v), imm(to_low)}) : v;
  if (isFloatVector(from))
    return copy(r, use(low));
  emit(size == 8 ? MOpcode::MOVPQIto64rr : MOpcode::MOVPDI2DIrr, {definition(r), use(low)});
}

void X86InstructionSelector::selectVectorCast(OpId op) {
  const OpId from = f->operand(op, 0);
  const TypeInfo &from_type = m.types[(*f)[from].type];
  const unsigned size = elementSize(op), from_size = elementSize(from);
  auto convert = [&](MOpcode opc) {
    const MReg v = isVector128(from) ? reg(from) : toVector(reg(from));
    if (isVector128(op))
      return emit(opc, {definition(result(op)), use(v)});
    copy(result(op), use(make(RegClass::VR128, opc, {use(v)})));
  };
  const Opcode opc = (*f)[op].opc;
  // The low elements of a vector.
  if ((opc == Opcode::SExt || opc == Opcode::ZExt) && has(x86_sse41) && (*f)[from].opc == Opcode::ShuffleVector &&
      isVector128(op) && isVector128(f->operand(from, 0))) {
    const std::span<const uint32_t> mask = f->words(from);
    for (uint32_t i = 0; i != mask.size(); ++i)
      if (mask[i] != i)
        return fail("cast of small vectors");
    static constexpr int8_t first[] = {0, 3, 5};
    const unsigned n = first[log2Of(from_size)] + log2Of(size / from_size) - 1;
    return emit(at(opc == Opcode::SExt ? MOpcode::PMOVSXBWrr : MOpcode::PMOVZXBWrr, n),
                {definition(result(op)), use(reg(f->operand(from, 0)))});
  }
  switch (opc) {
  case Opcode::BitCast:
    // From an integer of 128 bits.
    if (!isVector128(from))
      break;
    return copy(result(op), use(reg(from)));
  case Opcode::SExt:
    if (from_type.kind != TypeKind::Other || ((*f)[from].opc != Opcode::ICmp && (*f)[from].opc != Opcode::FCmp) ||
        elementSize(f->operand(from, 0)) != size)
      break;
    return selectVectorCompare(from, result(op));
  case Opcode::SIToFP:
    if (from_size != 4)
      break;
    return convert(size == 4 ? MOpcode::CVTDQ2PSrr : MOpcode::CVTDQ2PDrr);
  case Opcode::FPToSI:
    if (size != 4)
      break;
    return convert(from_size == 4 ? MOpcode::CVTTPS2DQrr : MOpcode::CVTTPD2DQrr);
  case Opcode::FPExt:
    return convert(MOpcode::CVTPS2PDrr);
  case Opcode::FPTrunc:
    return convert(MOpcode::CVTPD2PSrr);
  default:
    break;
  }
  fail("cast of vectors");
}

// Selects `op` if it computes a vector of 128 bits or from one.
bool X86InstructionSelector::selectVector(OpId op) {
  const Op &def = (*f)[op];
  const bool is_vector = isVector128(op);
  if (isBinary(def.opc))
    return is_vector && (selectVectorBinary(op), true);
  if (isCast(def.opc))
    return (is_vector || isVector128(f->operand(op, 0))) && (selectVectorCast(op), true);
  switch (def.opc) {
  case Opcode::FNeg: {
    if (!is_vector)
      return false;
    const bool is64 = elementSize(op) == 8;
    const MOperand sign = mem(splat(is64 ? 1ull << 63 : 1u << 31, is64));
    emit(MOpcode::XORPSrm, {definition(result(op)), use(reg(f->operand(op, 0))), sign});
    return true;
  }
  case Opcode::Select:
    return is_vector && m.types[(*f)[f->operand(op, 0)].type].kind != TypeKind::Int && (selectVectorSelect(op), true);
  case Opcode::ShuffleVector:
    return selectShuffle(op), true;
  case Opcode::InsertElement:
    return is_vector && (selectVectorInsert(op), true);
  case Opcode::ExtractElement:
    return isVector128(f->operand(op, 0)) && (selectVectorExtract(op), true);
  default:
    return false;
  }
}
} // namespace lamvil
