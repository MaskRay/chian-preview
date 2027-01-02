//===- Select.cpp - Values, addresses and calls for x86-64 ----------------===//
// The operations are in SelectOps.cpp.
#include "Target/X86/Select.h"

using namespace lamvil;

//===----------------------------------------------------------------------===//
// Values
//===----------------------------------------------------------------------===//

std::optional<MOperand> X86InstructionSelector::addressOperand(OpId v) {
  const Op &def = (*f)[v];
  if (def.opc != Opcode::ConstSymbol || !m.target.has_fixed_addresses || !m.symbols[def.extra].is_dso_local ||
      m.symbols[def.extra].tls != TLSModel::None)
    return std::nullopt;
  const int32_t offset = f->symbolOffset(v);
  // The sum has to stay in the 2 GB that the code model gives.
  if (offset <= -(1 << 24) || offset >= 1 << 24)
    return std::nullopt;
  return MOperand{.kind = MOperand::Symbol, .index = def.extra, .imm = offset};
}

std::optional<int64_t> X86InstructionSelector::immOperand(OpId v, bool is64) {
  std::optional<uint64_t> c = constInt(v);
  if (!c)
    return std::nullopt;
  const TypeInfo &type = m.types[(*f)[v].type];
  int64_t x = type.kind == TypeKind::Ptr ? int64_t(*c) : signExtend(*c, type.bits);
  if (!is64)
    return int32_t(x);
  return isInt32(x) ? std::optional(x) : std::nullopt;
}

void X86InstructionSelector::rematerialize(const Rematerialized &x) {
  const Op &def = (*f)[x.v];
  RegClass c = classOf(x.reg);
  auto define_int = [&](uint64_t v) {
    if (c == RegClass::GR8)
      return emit(MOpcode::MOV8ri, {definition(x.reg), imm(v)});
    if (c == RegClass::GR32)
      return int32_t(v) ? emit(MOpcode::MOV32ri, {definition(x.reg), imm(int32_t(v))})
                        : emit(MOpcode::MOV32r0, {definition(x.reg)});
    if (!v)
      return emit(MOpcode::SUBREG_TO_REG, {definition(x.reg), use(make(RegClass::GR32, MOpcode::MOV32r0, {}))});
    emit(uint32_t(v) == v ? MOpcode::MOV32ri64
         : isInt32(v)     ? MOpcode::MOV64ri32
                          : MOpcode::MOV64ri,
         {definition(x.reg), imm(v)});
  };
  auto define_float = [&](uint64_t bits) {
    bool is64 = c == RegClass::FR64;
    if (!bits)
      return emit(at(MOpcode::FsFLD0SS, is64), {definition(x.reg)});
    emit(at(MOpcode::MOVSSrm_alt, is64), {definition(x.reg), mem(constantMem(bits, 0, is64 ? 8 : 4))});
  };
  auto define = [&](uint64_t bits) {
    c == RegClass::FR32 || c == RegClass::FR64 ? define_float(bits) : define_int(bits);
  };
  auto define_symbol = [&](uint32_t symbol, int64_t offset) {
    MMem a = symbolMem(symbol, offset);
    if (m.symbols[symbol].tls != TLSModel::None)
      return fail("thread-local variable");
    // A vector of one address.
    if (c == RegClass::FR64)
      return copy(x.reg, use(make(RegClass::VR128, MOpcode::MOV64toPQIrr, {use(lea(a))})));
    if (a.base_kind == MMem::Symbol)
      return emit(MOpcode::LEA64r, {definition(x.reg), mem(a)});
    copy(x.reg, use(lea(a)));
  };
  if (isFrameObject(x.v))
    return emit(MOpcode::LEA64r, {definition(x.reg), mem(frameMem(frameIndex(x.v), 0, 0))});
  if (c == RegClass::VR128) {
    if (def.opc == Opcode::ConstPoison)
      return has_freeze ? defineConstant(x.reg, {0, 0}) : emit(MOpcode::IMPLICIT_DEF, {definition(x.reg)});
    const std::optional<Bits128> bits = vectorConstant(x.v, x.part);
    return bits ? defineConstant(x.reg, *bits) : fail("constant");
  }
  switch (def.opc) {
  case Opcode::ConstPoison:
    // Users of an i1 rely on 0 or 1, and those of a freeze behind a phi on one value.
    return c == RegClass::GR8 || has_freeze ? define(0) : emit(MOpcode::IMPLICIT_DEF, {definition(x.reg)});
  case Opcode::ConstInt:
  case Opcode::ConstFP:
    return define(x.part ? 0 : f->constBits(x.v));
  case Opcode::ConstNull:
    return define(0);
  case Opcode::ConstSplat:
    return define(splatBits(m, *f, x.v) & lamvil::lowBits(typeOf(x.v).parts[x.part].bits));
  case Opcode::ConstSymbol:
    return define_symbol(def.extra, f->symbolOffset(x.v));
  default:
    break;
  }
  const SymbolInfo &s = m.symbols[def.extra];
  if (!s.data)
    return fail("constant");
  const ValueTy &ty = typeOf(x.v);
  for (const DataReloc &r : m.data_relocs.slice(s.first_reloc, s.num_relocs))
    if (r.offset == ty.offsets[x.part])
      return define_symbol(r.symbol, r.addend);
  uint64_t bits = 0;
  memcpy(&bits, s.data + ty.offsets[x.part], ty.parts[x.part].size);
  define(bits);
}

MOperand X86InstructionSelector::low(OpId v, unsigned size) {
  for (;;) {
    v = opOf(v);
    Opcode opc = (*f)[v].opc;
    if (opc != Opcode::Trunc && opc != Opcode::ZExt && opc != Opcode::SExt)
      break;
    // An i1 is 0 or 1 in all 8 bits.
    OpId from = f->operand(v, 0);
    const TypeInfo &type = m.types[(*f)[from].type];
    if (type.kind != TypeKind::Int || m.types[(*f)[v].type].kind != TypeKind::Int ||
        (type.bits < 8 * size && !(opc == Opcode::ZExt && type.bits == 1 && size == 1)) ||
        m.types[(*f)[v].type].bits < 8 * size)
      break;
    v = from;
  }
  return low(reg(v), size);
}

MReg X86InstructionSelector::intConstant(uint64_t v, bool is64) {
  if (!is64)
    return int32_t(v) ? make(RegClass::GR32, MOpcode::MOV32ri, {imm(int32_t(v))})
                      : make(RegClass::GR32, MOpcode::MOV32r0, {});
  if (!v)
    return zeroExtend32(make(RegClass::GR32, MOpcode::MOV32r0, {}));
  return make(RegClass::GR64,
              uint32_t(v) == v ? MOpcode::MOV32ri64
              : isInt32(v)     ? MOpcode::MOV64ri32
                               : MOpcode::MOV64ri,
              {imm(v)});
}

// Whether signExtend64(v) needs no instruction more than `v`, of 32 bits.
bool X86InstructionSelector::extendsForFree(OpId v, unsigned depth) {
  if (constInt(v) || isNonNegative(v) || foldsLoad(v))
    return true;
  const Op &def = (*f)[v];
  if (!f->hasOneUse(v) || def.block != (*f)[root].block)
    return false;
  if (def.opc == Opcode::SExt)
    return true;
  bool is_nsw = (def.opc == Opcode::Add || def.opc == Opcode::Sub || def.opc == Opcode::Mul) && def.flags & NSW;
  return is_nsw && depth && extendsForFree(f->operand(v, 0), depth - 1) && extendsForFree(f->operand(v, 1), depth - 1);
}

// `v`, for which extendsForFree() holds, computed with 64 bits.
MReg X86InstructionSelector::signExtend64(OpId v) {
  const Op &def = (*f)[v];
  if (constInt(v) || isNonNegative(v) || foldsLoad(v))
    return extend(v, !isNonNegative(v), 64);
  if (def.opc == Opcode::SExt)
    return extend(f->operand(v, 0), /*is_signed=*/true, 64);
  MReg l = signExtend64(f->operand(v, 0));
  if (std::optional<int64_t> c = immOperand(f->operand(v, 1), /*is64=*/false)) {
    if (def.opc == Opcode::Mul)
      return multiply(l, *c, true);
    return make(RegClass::GR64, alu(def.opc == Opcode::Add ? AluOp::ADD : AluOp::SUB, RI, 8), {use(l), imm(*c)});
  }
  MReg r = signExtend64(f->operand(v, 1));
  return make(RegClass::GR64,
              def.opc == Opcode::Mul   ? MOpcode::IMUL64rr
              : def.opc == Opcode::Add ? alu(AluOp::ADD, RR, 8)
                                       : alu(AluOp::SUB, RR, 8),
              {use(l), use(r)});
}

// Whether lowBits(v, bits) needs no instruction more than `v`.
bool X86InstructionSelector::masksForFree(OpId v, unsigned bits, unsigned depth) {
  const PartTy ty = scalarTy(v);
  if (constInt(v) || (ty.bits == bits && (foldsLoad(v) || isZeroExtended(v))))
    return true;
  const Op &def = (*f)[v];
  if (!depth || !f->hasOneUse(v) || def.block != (*f)[root].block)
    return false;
  const OpId l = f->operand(v, 0);
  switch (def.opc) {
  case Opcode::Trunc:
    return masksForFree(l, bits, depth - 1);
  case Opcode::ZExt:
    return scalarTy(l).bits <= bits;
  case Opcode::SExt:
    return scalarTy(l).bits == bits;
  case Opcode::LShr:
    return ty.bits > 32 && constInt(f->operand(v, 1)) == 32 - bits;
  case Opcode::And:
  case Opcode::Or:
  case Opcode::Xor:
    return masksForFree(l, bits, depth - 1) && masksForFree(f->operand(v, 1), bits, depth - 1);
  default:
    return false;
  }
}

// The low `bits` of `v`, for which masksForFree() holds, in a register of 32 bits whose other bits are 0.
MReg X86InstructionSelector::lowBits(OpId v, unsigned bits) {
  if (std::optional<uint64_t> c = constInt(v))
    return intConstant(*c & ((1u << bits) - 1), false);
  if (scalarTy(v).bits == bits && (foldsLoad(v) || isZeroExtended(v)))
    return extend(v, /*is_signed=*/false, 32);
  const Op &def = (*f)[v];
  const OpId l = f->operand(v, 0);
  switch (def.opc) {
  case Opcode::Trunc:
    return lowBits(l, bits);
  case Opcode::ZExt:
  case Opcode::SExt:
    return extend(l, /*is_signed=*/false, 32);
  case Opcode::LShr:
    return make(RegClass::GR32, MOpcode::SHR32ri, {low(l, 4), imm(32 - bits)});
  default:
    break;
  }
  const AluOp alu_op = def.opc == Opcode::And ? AluOp::AND : def.opc == Opcode::Or ? AluOp::OR : AluOp::XOR;
  const OpId r = f->operand(v, 1);
  const MReg x = lowBits(l, bits);
  if (std::optional<uint64_t> c = constInt(r))
    return make(RegClass::GR32, alu(alu_op, RI, 4), {use(x), imm(*c & ((1u << bits) - 1))});
  return make(RegClass::GR32, alu(alu_op, RR, 4), {use(x), use(lowBits(r, bits))});
}

MReg X86InstructionSelector::extend(MReg r, PartTy from, bool is_signed, unsigned bits) {
  if (from.bits == bits)
    return r;
  bool to64 = bits == 64;
  auto widen = [&](MReg x) { return to64 ? zeroExtend32(x) : x; };
  switch (from.bits) {
  case 1: {
    MReg x = widen(make(RegClass::GR32, MOpcode::MOVZX32rr8, {use(r)}));
    return is_signed ? make(classOf(x), at(MOpcode::NEG32r, to64), {use(x)}) : x;
  }
  case 8:
    if (is_signed)
      return make(to64 ? RegClass::GR64 : RegClass::GR32, to64 ? MOpcode::MOVSX64rr8 : MOpcode::MOVSX32rr8,
                  {low(r, 1)});
    return widen(make(RegClass::GR32, MOpcode::MOVZX32rr8, {low(r, 1)}));
  case 16:
    if (is_signed)
      return make(to64 ? RegClass::GR64 : RegClass::GR32, to64 ? MOpcode::MOVSX64rr16 : MOpcode::MOVSX32rr16,
                  {low(r, 2)});
    return widen(make(RegClass::GR32, MOpcode::MOVZX32rr16, {low(r, 2)}));
  case 32:
    return is_signed ? make(RegClass::GR64, MOpcode::MOVSX64rr32, {use(r)}) : zeroExtend32(r);
  default: {
    // The register of a value of 33 bits or more has 64.
    bool is64 = from.bits > 32;
    unsigned n = (is64 ? 64 : 32) - from.bits;
    RegClass c = classOf(r);
    MReg x = make(c, at(MOpcode::SHL32ri, is64), {use(r), imm(n)});
    x = make(c, at(is_signed ? MOpcode::SAR32ri : MOpcode::SHR32ri, is64), {use(x), imm(n)});
    return is64 || !to64 ? x : extend(x, i32, is_signed, 64);
  }
  }
}

MReg X86InstructionSelector::extend(OpId v, bool is_signed, unsigned bits) {
  PartTy ty = scalarTy(v);
  if (std::optional<uint64_t> c = constInt(v); c && ty.bits < bits)
    return intConstant(is_signed ? signExtend(*c, ty.bits) : *c, bits == 64);
  if (ty.bits >= bits)
    return reg(v);
  if (is_signed && ty.bits == 32) {
    is_signed = !isNonNegative(v);
    if (is_signed && !constInt(v) && !foldsLoad(v) && !isRequested(v) && extendsForFree(v, 3))
      return signExtend64(v);
  }
  if (ty.bits >= 8 && foldsLoad(v)) {
    MOperand a = mem(loadMem(v));
    bool to64 = bits == 64;
    if (is_signed)
      return make(to64 ? RegClass::GR64 : RegClass::GR32,
                  ty.bits == 32  ? MOpcode::MOVSX64rm32
                  : ty.bits == 8 ? to64 ? MOpcode::MOVSX64rm8 : MOpcode::MOVSX32rm8
                  : to64         ? MOpcode::MOVSX64rm16
                                 : MOpcode::MOVSX32rm16,
                  {a});
    MReg r = make(RegClass::GR32,
                  ty.bits == 32  ? MOpcode::MOV32rm
                  : ty.bits == 8 ? MOpcode::MOVZX32rm8
                                 : MOpcode::MOVZX32rm16,
                  {a});
    return to64 ? zeroExtend32(r) : r;
  }
  if (!is_signed && ty.bits < 32 && !isZeroExtended(v) && !isRequested(v) && masksForFree(v, ty.bits, 3)) {
    const MReg r = lowBits(v, ty.bits);
    return bits == 64 ? zeroExtend32(r) : r;
  }
  if (!is_signed && ty.bits < 32 && isZeroExtended(v)) {
    MReg r = reg(v);
    return bits == 64 ? zeroExtend32(r) : r;
  }
  return extend(reg(v), ty, is_signed, bits);
}

//===----------------------------------------------------------------------===//
// Memory
//===----------------------------------------------------------------------===//

// The address of `symbol` + `offset` without a register, or relative to one.
MMem X86InstructionSelector::symbolMem(uint32_t symbol, int64_t offset) {
  const SymbolInfo &s = m.symbols[symbol];
  // An address far from the object may be out of the reach of a relocation.
  bool is_near = offset > -(1 << 24) && offset < 1 << 24;
  MMem a{.base_kind = MMem::Symbol, .base = symbol, .disp = is_near ? int32_t(offset) : 0};
  if (s.is_dso_local && is_near)
    return a;
  if (!s.is_dso_local)
    a = {.base_kind = MMem::Symbol,
         .reloc = Reloc::REX_GOTPCRELX,
         .base = symbol,
         .align = 3,
         .is_invariant = true,
         .size = 8};
  MReg r = make(RegClass::GR64, s.is_dso_local ? MOpcode::LEA64r : MOpcode::MOV64rm, {mem(a)});
  a = {.base_kind = MMem::Reg, .base = r};
  if (isInt32(offset))
    a.disp = offset;
  else
    a.index = intConstant(offset, true);
  return a;
}

bool X86InstructionSelector::addDisp(MMem &a, int64_t disp) {
  if (!isInt32(a.disp + disp))
    return false;
  a.disp += disp;
  return true;
}

bool X86InstructionSelector::foldsGEP(OpId op) {
  if (constInt(f->operand(op, 1)) || f->hasOneUse(op))
    return true;
  uint32_t scale = (*f)[op].extra;
  return std::has_single_bit(scale) && scale <= 8 && !isRequested(op) && isOnlyAddress(op);
}

void X86InstructionSelector::matchIndex(OpId v, int64_t scale, MMem &a) {
  if (m.types[(*f)[v].type].bits != 64)
    return fail("gep index");
  for (;;) {
    v = opOf(v);
    const Op &def = (*f)[v];
    if (isConstant(def.opc) || !f->hasOneUse(v) || def.numOperands() != 2)
      break;
    std::optional<uint64_t> c = constInt(f->operand(v, 1));
    if (!c)
      break;
    if (def.opc == Opcode::Add && isInt32(*c) && isInt32(int64_t(*c) * scale) && addDisp(a, int64_t(*c) * scale))
      ;
    else if (def.opc == Opcode::Shl && *c < 16 && isInt32(scale << *c))
      scale <<= *c;
    else if (def.opc == Opcode::Mul && isInt32(*c) && isInt32(int64_t(*c) * scale))
      scale *= int64_t(*c);
    else
      break;
    v = f->operand(v, 0);
  }
  if (!scale)
    return;
  if (std::optional<uint64_t> c = constInt(v))
    if (isInt32(*c) && isInt32(int64_t(*c) * scale) && addDisp(a, int64_t(*c) * scale))
      return;
  unsigned shift = std::countr_zero(uint64_t(scale));
  int64_t odd = scale >> shift;
  a.index = reg(v);
  if (odd == 1 && shift <= 3) {
    a.scale = scale;
  } else if ((odd == 3 || odd == 5 || odd == 9) && shift <= 3) {
    a.index = multiply(a.index, odd, true);
    a.scale = 1 << shift;
  } else {
    a.index = multiply(a.index, scale, true);
  }
}

void X86InstructionSelector::matchAddress(OpId p, MMem &a) {
  for (;;) {
    p = opOf(p);
    if ((*f)[p].opc != Opcode::GEP || !foldsGEP(p))
      break;
    OpId index = f->operand(p, 1);
    uint32_t scale = (*f)[p].extra;
    if (std::optional<uint64_t> c = constInt(index)) {
      if (!addDisp(a, int64_t(*c) * scale))
        break;
    } else {
      if (a.index != no_mreg)
        break;
      matchIndex(index, scale, a);
    }
    p = f->operand(p, 0);
  }
  if (isFrameObject(p)) {
    a.base_kind = MMem::Frame, a.base = frameIndex(p);
    return;
  }
  const Op &def = (*f)[p];
  // Only an absolute address can be added to an index.
  if (def.opc == Opcode::ConstSymbol && (a.index == no_mreg || m.target.has_fixed_addresses) &&
      m.symbols[def.extra].is_dso_local && m.symbols[def.extra].tls == TLSModel::None) {
    int64_t offset = int64_t(f->symbolOffset(p)) + a.disp;
    if (offset > -(1 << 24) && offset < 1 << 24) {
      a.base_kind = MMem::Symbol, a.base = def.extra, a.disp = offset;
      if (a.index != no_mreg)
        a.reloc = Reloc::Abs32S;
      return;
    }
  }
  a.base_kind = MMem::Reg, a.base = reg(p);
}

MMem X86InstructionSelector::address(OpId p, uint32_t size, uint8_t align, bool is_volatile) {
  MMem a;
  matchAddress(p, a);
  a.size = size, a.align = align, a.is_volatile = is_volatile;
  return a;
}

MReg X86InstructionSelector::lea(const MMem &a) {
  bool is_reg = a.base_kind == MMem::Reg;
  if (is_reg && a.index == no_mreg)
    return a.disp ? make(RegClass::GR64, alu(AluOp::ADD, RI, 8), {use(a.base), imm(a.disp)}) : a.base;
  if (is_reg && a.scale == 1 && !a.disp)
    return make(RegClass::GR64, alu(AluOp::ADD, RR, 8), {use(a.base), use(a.index)});
  MMem b = a;
  b.size = 0;
  return make(RegClass::GR64, MOpcode::LEA64r, {mem(b)});
}

// The address that a load for which foldsLoad() holds reads.
MMem X86InstructionSelector::loadMem(OpId v) {
  while ((*f)[v].opc != Opcode::Load)
    v = f->operand(v, 0);
  return address(f->operand(v, 0), typeOf(v).size, (*f)[v].flags & AlignMask);
}

//===----------------------------------------------------------------------===//
// Calls
//===----------------------------------------------------------------------===//

void X86InstructionSelector::selectArguments() {
  unsigned num_gp = 0, num_fp = 0;
  auto live_in = [&](Reg r) { out->live_ins.push(r); };
  // A call of a function of the default convention changes them.
  for (const Copy &x : kept)
    live_in(x.to), copy(x.from, use(x.to));
  for (const ABIPart &p : argsOf(sig)) {
    if (p.reg != NoReg)
      ++(isXMM(p.reg) ? num_fp : num_gp);
    if (p.is_byval)
      continue;
    MReg r = regOf(OpId(p.value), p.part);
    if (!r)
      continue;
    if (p.in_memory)
      return fail("argument in memory");
    if (p.reg != NoReg) {
      live_in(p.reg);
      if (p.ty.bits != 1 || p.extension == Extension::Zero) {
        copy(r, use(p.reg));
        continue;
      }
      MReg any = newReg(RegClass::GR8);
      copy(any, use(p.reg));
      emit(MOpcode::AND8ri, {definition(r), use(any), imm(1)});
      continue;
    }
    uint32_t object = out->frame.push(
        {.size = p.ty.size, .align = 3, .is_fixed = true, .is_immutable = true, .offset = p.stack_offset});
    MMem a = frameMem(object, 0, p.ty.size);
    a.is_invariant = true;
    load(r, p.ty, a);
  }
  if (reg_save_area == ~0u)
    return;
  for (unsigned i = num_gp; i != std::size(arg_gp); ++i) {
    live_in(arg_gp[i]);
    MReg r = newReg(RegClass::GR64);
    copy(r, use(arg_gp[i]));
    emit(MOpcode::MOV64mr, {mem(frameMem(reg_save_area, 8 * i, 8)), use(r)});
  }
  if (num_fp == 8 || m.no_sse)
    return;
  live_in(RAX);
  MReg al = newReg(RegClass::GR8);
  copy(al, use(RAX));
  OwnedVec<MOperand> operands;
  operands.push(use(al));
  operands.push(mem(frameMem(reg_save_area, 0, 176)));
  operands.push(imm(48 + 16 * num_fp));
  for (unsigned i = num_fp; i != 8; ++i) {
    live_in(Reg(XMM0 + i));
    operands.push({.kind = MOperand::ImplicitUse, .index = uint32_t(XMM0 + i)});
  }
  emit(MOpcode::VASTART_SAVE_XMM_REGS, operands);
}

void X86InstructionSelector::lowerCall(const Signature &s, std::span<const OpId> args, OpId callee, uint32_t library,
                                       OpId op, bool is_vararg, uint32_t pad, bool is_tail) {
  if (s.unsupported) {
    if (failure.empty())
      failure = std::string("call ") + s.unsupported;
    return;
  }
  auto argument = [&](const ABIPart &p) {
    if (!p.ty.is_fp && (p.ty.bits == 1 ? p.reg == NoReg || p.extension != Extension::None
                                       : p.ty.bits < 32 && p.extension != Extension::None))
      return extend(args[p.value], p.extension == Extension::Sign);
    return reg(args[p.value], p.part);
  };
  // The registers first: what they need must not be inside of the call.
  OwnedVec<Copy> copies;
  OwnedVec<MReg> stack_values;
  OwnedVec<MMem> objects;
  unsigned num_fp = 0;
  for (const ABIPart &p : argsOf(s)) {
    if (p.is_x87 || p.in_memory)
      return fail("argument in memory");
    if (p.reg != NoReg) {
      num_fp += p.ty.is_fp;
      const MReg r = argument(p);
      copies.push({p.reg, r});
      if (p.also_in != NoReg)
        copies.push({p.also_in, make(RegClass::GR64, MOpcode::MOVSDto64rr, {use(r)})});
    } else if (p.is_byval) {
      if (p.size > 512)
        return fail("large argument in memory");
      objects.push(address(args[p.value], p.size, 0));
    } else if (std::optional<int64_t> c = p.ty.is_fp || p.part ? std::nullopt : immOperand(args[p.value], p.ty.is64());
               !c) {
      stack_values.push(argument(p));
    }
  }
  for (const ABIPart &p : resultsOf(s))
    if (p.in_memory || p.is_x87)
      return fail("result in memory");
  is_vararg &= s.convention != CallConv::MS;
  MReg al = is_vararg ? make(RegClass::GR8, MOpcode::MOV8ri, {imm(num_fp)}) : no_mreg;
  OwnedVec<MOperand> operands;
  MOpcode opc = is_tail ? MOpcode::TCRETURNdi64 : MOpcode::CALL64pcrel32;
  if (callee != OpId::None) {
    if (OpId x = opOf(callee); (*f)[x].opc == Opcode::ConstSymbol && !f->symbolOffset(x)) {
      library = (*f)[x].extra;
    } else if (m.tracksBranches() && m.calls[(*f)[op].extra].no_cf_check) {
      if (s.convention == CallConv::PreserveNone)
        return fail("nocf_check with preserve_none");
      copies.push({R11, reg(callee)});
      operands.push(symbol(notrack_callee));
    } else if (!is_tail && m.indirect_thunks.empty() && m.retpoline_thunk == ~0u && foldsLoad(callee)) {
      opc = MOpcode::CALL64m;
      operands.push(mem(loadMem(callee)));
    } else {
      opc = is_tail ? MOpcode::TCRETURNri64 : MOpcode::CALL64r;
      operands.push(use(reg(callee)));
    }
  }
  if (operands.empty() && m.symbols[library].function == uint32_t(info - m.functions.begin()))
    out->recursive_symbol = library;
  if (operands.empty() && m.symbols[library].no_plt) {
    opc = is_tail ? MOpcode::TCRETURNmi64 : MOpcode::CALL64m;
    operands.push(mem({.base_kind = MMem::Symbol,
                       .reloc = Reloc::GOTPCRELX,
                       .base = library,
                       .align = 3,
                       .is_invariant = true,
                       .size = 8}));
  } else if (operands.empty()) {
    operands.push(symbol(library));
  }
  if (is_tail)
    operands.push(imm(0));
  uint32_t stack_size = alignTo(s.stack_size, 16);
  assert(!is_tail || !stack_size);
  if (pad != ~0u)
    emit(MOpcode::INVOKE_BEGIN, {imm(pad)});
  if (!is_tail)
    emit(MOpcode::ADJCALLSTACKDOWN64, {imm(stack_size), imm(0), imm(0)});
  if (s.stack_align > 16)
    frameObject(0, std::countr_zero(s.stack_align));
  if (s.stack_size) {
    MReg sp = newReg(RegClass::GR64);
    copy(sp, use(RSP));
    uint32_t next_value = 0, next_object = 0;
    for (const ABIPart &p : argsOf(s)) {
      if (p.reg != NoReg)
        continue;
      MMem a{.base_kind = MMem::Reg, .base = sp, .disp = int32_t(p.stack_offset), .align = 3, .size = p.size};
      if (p.is_byval) {
        const MMem &object = objects[next_object++];
        for (uint32_t offset = 0; offset < p.size; offset += max_copy) {
          const uint32_t size = std::min(p.size - offset, max_copy);
          copyMemory(offsetMem(a, offset, size), offsetMem(object, offset, size), size);
        }
        continue;
      }
      a.size = std::max<uint32_t>(p.ty.size, 4);
      std::optional<int64_t> c = p.ty.is_fp || p.part ? std::nullopt : immOperand(args[p.value], p.ty.is64());
      if (c) {
        if (p.extension == Extension::Zero && p.ty.bits < 32)
          c = *constInt(args[p.value]);
        emit(at(MOpcode::MOV32mi, p.ty.is64()), {mem(a), imm(*c)});
        continue;
      }
      MReg r = stack_values[next_value++];
      if (p.ty.is_fp)
        emit(p.ty.size == 16 ? MOpcode::MOVUPSmr : at(MOpcode::MOVSSmr, p.ty.size == 8), {mem(a), use(r)});
      else
        emit(at(MOpcode::MOV32mr, classOf(r) == RegClass::GR64), {mem(a), use(r)});
    }
  }
  for (Copy x : copies) {
    emit(MOpcode::COPY, {definition(x.to), use(x.from)});
    operands.push({.kind = MOperand::ImplicitUse, .sub = subOf(classOf(x.from)), .index = x.to});
  }
  if (is_vararg) {
    emit(MOpcode::COPY, {definition(RAX), use(al)});
    operands.push({.kind = MOperand::ImplicitUse, .sub = SubReg::Low8, .index = RAX});
  }
  if (is_tail) {
    out->has_tail_calls = true;
    return emit(opc, operands);
  }
  for (const ABIPart &p : resultsOf(s))
    operands.push({.kind = MOperand::ImplicitDef, .sub = subOf(classOf(p.ty)), .index = p.reg});
  out->has_calls = true;
  if (s.convention == CallConv::PreserveNone)
    out->preserve_none_calls.push(out->insts.size());
  emit(opc, operands);
  emit(MOpcode::ADJCALLSTACKUP64, {imm(stack_size), imm(0)});
  for (const ABIPart &p : resultsOf(s))
    if (regOf(op, p.part))
      copy(result(op, p.part), use(p.reg));
  if (pad != ~0u)
    emit(MOpcode::INVOKE_END, {imm(pad)});
}

//===----------------------------------------------------------------------===//
// Switches
//===----------------------------------------------------------------------===//

InstructionSelector::Cond X86InstructionSelector::compareInt(MReg r, int64_t v, bool is64, Pred p) {
  if (is64 && !isInt32(v))
    emit(alu(AluOp::CMP, RR, 8), {use(r), use(intConstant(v, true))});
  else if (v)
    emit(alu(AluOp::CMP, RI, is64 ? 8 : 4), {use(r), imm(v)});
  else
    emit(at(MOpcode::TEST32rr, is64), {use(r), use(r)});
  return {Cond::One, toCC(p)};
}

MReg X86InstructionSelector::subtractInt(MReg r, int64_t v, bool is64) {
  if (!v)
    return r;
  if (is64 && !isInt32(-v))
    return make(RegClass::GR64, alu(AluOp::SUB, RR, 8), {use(r), use(intConstant(v, true))});
  return make(classOf(r), alu(AluOp::ADD, RI, is64 ? 8 : 4), {use(r), imm(is64 ? -v : int32_t(-uint32_t(v)))});
}

InstructionSelector::Cond X86InstructionSelector::testBit(uint64_t mask, MReg bit, bool is64) {
  MReg bits = intConstant(mask, is64);
  emit(at(MOpcode::BT32rr, is64), {use(bits), use(bit)});
  return {Cond::One, CC::B};
}

void X86InstructionSelector::jumpToTable(uint32_t table, MReg index) {
  MMem at{.base_kind = MMem::JumpTable, .base = table};
  // An entry is the 32-bit address of a block: movl table(,%rdi,4), %eax; jmpq *%rax. The addresses of the kernel have
  // a sign: movslq table(,%rdi,4), %rax. With PIC, an entry is relative to the table.
  if (m.target.has_fixed_addresses) {
    at.scale = 4, at.index = index, at.reloc = Reloc::Abs32S, at.align = 2, at.size = 4;
    emit(MOpcode::JMP64r,
         {use(m.target.has_high_addresses ? make(RegClass::GR64, MOpcode::MOVSX64rm32, {mem(at)})
                                          : zeroExtend32(make(RegClass::GR32, MOpcode::MOV32rm, {mem(at)})))});
    return;
  }
  MReg base = make(RegClass::GR64, MOpcode::LEA64r, {mem(at)});
  MMem entry{.base_kind = MMem::Reg, .scale = 4, .base = base, .index = index, .align = 2, .size = 4};
  MReg offset = make(RegClass::GR64, MOpcode::MOVSX64rm32, {mem(entry)});
  emit(MOpcode::JMP64r, {use(make(RegClass::GR64, alu(AluOp::ADD, RR, 8), {use(base), use(offset)}))});
}
