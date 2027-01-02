//===- Select.cpp - Values, addresses and calls for AArch64 ---------------===//
// The operations are in SelectOps.cpp.
#include "Target/AArch64/Select.h"

namespace lamvil {
using namespace a64;

//===----------------------------------------------------------------------===//
// Values
//===----------------------------------------------------------------------===//

MOperand AArch64InstructionSelector::as(MReg r, bool is64) {
  if (is64)
    return use(anyExtend32(r));
  return use(r, classOf(r) == RegClass::GR64 ? SubReg::Low32 : SubReg::None);
}

MReg AArch64InstructionSelector::lowBytes(OpId v, unsigned size) {
  for (;;) {
    v = opOf(v);
    const Opcode opc = (*f)[v].opc;
    if (opc != Opcode::Trunc && opc != Opcode::ZExt && opc != Opcode::SExt)
      return reg(v);
    const OpId from = f->operand(v, 0);
    const TypeInfo &type = m.types[(*f)[from].type], &to = m.types[(*f)[v].type];
    if (type.kind != TypeKind::Int || to.kind != TypeKind::Int || type.bits < 8 * size || to.bits < 8 * size)
      return reg(v);
    v = from;
  }
}

std::optional<int64_t> AArch64InstructionSelector::constant(OpId v, bool is_signed) {
  std::optional<uint64_t> c = constInt(v);
  if (!c)
    return std::nullopt;
  const TypeInfo &type = m.types[(*f)[v].type];
  return is_signed && type.kind != TypeKind::Ptr && type.bits != 1 ? signExtend(*c, type.bits) : *c;
}

MReg AArch64InstructionSelector::extend(MReg r, PartTy from, bool is_signed, unsigned bits) {
  if (from.bits >= bits)
    return r;
  const bool to64 = bits == 64;
  if (from.bits == 1) {
    const MReg x = to64 ? zeroExtend32(r) : r;
    return is_signed ? make(classOf(x), wide(MOpcode::NEGWs, to64), {use(x), imm(0)}) : x;
  }
  if (is_signed)
    return extractBits(r, 0, from.bits, true, to64);
  if (from.bits < 32)
    r = extractBits(r, 0, from.bits, false, false);
  else if (from.bits > 32)
    return extractBits(r, 0, from.bits, false, true);
  return to64 ? zeroExtend32(r) : r;
}

MReg AArch64InstructionSelector::extend(OpId v, bool is_signed, unsigned bits) {
  const PartTy ty = scalarTy(v);
  if (ty.bits >= bits)
    return reg(v);
  if (std::optional<uint64_t> c = constInt(v))
    return intConstant(is_signed ? signExtend(*c, ty.bits) : *c, bits == 64);
  if (is_signed && ty.bits == 32)
    is_signed = !isNonNegative(v);
  const bool to64 = bits == 64;
  if (ty.bits >= 8 && foldsLoad(v)) {
    const MOperand a = mem(loadMem(v));
    if (is_signed)
      return make(gpr(to64),
                  ty.size == 4   ? MOpcode::LDRSWui
                  : ty.size == 2 ? to64 ? MOpcode::LDRSHXui : MOpcode::LDRSHWui
                  : to64         ? MOpcode::LDRSBXui
                                 : MOpcode::LDRSBWui,
                  {a});
    const MReg r = make(RegClass::GR32, at(MOpcode::LDRBBui, log2Of(ty.size)), {a});
    return to64 ? zeroExtend32(r) : r;
  }
  if (folds(v, is_signed ? Opcode::AShr : Opcode::LShr))
    if (const std::optional<uint64_t> n = constInt(f->operand(v, 1)); n && *n < ty.bits)
      return extractBits(reg(f->operand(v, 0)), *n, ty.bits - *n, is_signed, to64);
  if (!is_signed && ty.bits < 32 && isZeroExtended(v)) {
    const MReg r = reg(v);
    return to64 ? zeroExtend32(r) : r;
  }
  return extend(reg(v), ty, is_signed, bits);
}

void AArch64InstructionSelector::defineInt(MReg r, uint64_t v) {
  const bool is64 = classOf(r) == RegClass::GR64;
  emit(wide(MOpcode::MOViWmm, is64), {definition(r), imm(is64 ? int64_t(v) : int32_t(v))});
}

MReg AArch64InstructionSelector::intConstant(uint64_t v, bool is64) {
  const MReg r = newReg(gpr(is64));
  defineInt(r, v);
  return r;
}

void AArch64InstructionSelector::defineFloat(MReg r, uint64_t bits) {
  emit(at(MOpcode::FMOViSmm, classOf(r) == RegClass::FR64), {definition(r), imm(int64_t(bits))});
}

void AArch64InstructionSelector::rematerialize(const Rematerialized &x) {
  const Op &def = (*f)[x.v];
  const RegClass c = classOf(x.reg);
  if (isFrameObject(x.v))
    return emit(MOpcode::MOVXaddr, {definition(x.reg), mem(frameMem(frameIndex(x.v), 0, 0))});
  if (c == RegClass::VR128) {
    if (def.opc == Opcode::ConstPoison)
      return has_freeze ? defineConstant(x.reg, {0, 0}) : emit(MOpcode::IMPLICIT_DEF, {definition(x.reg)});
    const std::optional<Bits128> bits = vectorConstant(x.v, x.part);
    return bits ? defineConstant(x.reg, *bits) : fail("vector constant");
  }
  if (m.types[def.type].kind == TypeKind::Vector && def.opc != Opcode::ConstPoison)
    return fail("vector constant");
  auto define = [&](uint64_t bits) {
    c == RegClass::FR32 || c == RegClass::FR64 ? defineFloat(x.reg, bits) : defineInt(x.reg, bits);
  };
  auto define_symbol = [&](uint32_t symbol, int64_t offset) {
    if (m.symbols[symbol].tls != TLSModel::None || c != RegClass::GR64)
      return fail("thread-local variable");
    const MMem a = symbolMem(symbol, offset);
    if (a.base_kind == MMem::Symbol)
      return emit(MOpcode::MOVXaddr, {definition(x.reg), mem(a)});
    copy(x.reg, use(lea(a)));
  };
  switch (def.opc) {
  case Opcode::ConstPoison: {
    // Users of an i1 rely on 0 or 1, and those of a freeze behind a phi on one value.
    const ValueTy &ty = typeOf(x.v);
    const bool is_bool = x.part < ty.num_parts && ty.parts[x.part].bits == 1;
    return is_bool || has_freeze ? define(0) : emit(MOpcode::IMPLICIT_DEF, {definition(x.reg)});
  }
  case Opcode::ConstInt:
  case Opcode::ConstFP:
    return define(x.part ? 0 : f->constBits(x.v));
  case Opcode::ConstNull:
    return define(0);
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

//===----------------------------------------------------------------------===//
// Memory
//===----------------------------------------------------------------------===//

// The addend of a relocation has 24 bits in Mach-O.
static bool isNear(int64_t offset) { return offset >= -(1 << 23) && offset < 1 << 23; }

// The address of `symbol` + `offset` without a register, or relative to one.
MMem AArch64InstructionSelector::symbolMem(uint32_t symbol, int64_t offset) {
  const SymbolInfo &s = m.symbols[symbol];
  if (s.is_dso_local && isNear(offset))
    return {.base_kind = MMem::Symbol, .base = symbol, .disp = int32_t(offset)};
  const MReg r = newReg(RegClass::GR64);
  if (s.is_dso_local)
    emit(MOpcode::MOVXaddr, {definition(r), mem({.base_kind = MMem::Symbol, .base = symbol})});
  else
    emit(MOpcode::LDRXui, {definition(r), mem({.base_kind = MMem::Symbol,
                                               .reloc = Reloc::GotPageOff12,
                                               .base = symbol,
                                               .align = 3,
                                               .is_invariant = true,
                                               .size = 8})});
  if (isInt32(offset))
    return {.base_kind = MMem::Reg, .base = r, .disp = int32_t(offset)};
  return {.base_kind = MMem::Reg, .base = r, .index = intConstant(offset, true)};
}

bool AArch64InstructionSelector::addDisp(MMem &a, int64_t disp) {
  if (!isInt32(a.disp + disp))
    return false;
  a.disp += disp;
  return true;
}

// Whether add can multiply a number of 32 bits that it extends by `scale`.
static bool scalesExtended(int64_t scale) { return std::has_single_bit(uint64_t(scale)) && scale <= 16; }

// Whether `v` extends 32 bits, and all its uses are addresses that can do so.
bool AArch64InstructionSelector::isExtendedIndex(OpId v) {
  const Opcode opc = (*f)[v].opc;
  if (opc != Opcode::SExt && opc != Opcode::ZExt)
    return false;
  const OpId from = f->operand(v, 0);
  if (m.types[(*f)[from].type].bits != 32 || foldsLoad(from))
    return false;
  if (f->hasOneUse(v))
    return true;
  unsigned num = 0;
  for (UseRef u : f->uses(v)) {
    const Op &user = (*f)[u.user];
    if (++num > 8 || user.opc != Opcode::GEP || f->operand(u.user, 0) == v || !scalesExtended(user.extra))
      return false;
  }
  return true;
}

void AArch64InstructionSelector::matchIndex(OpId v, int64_t scale, MMem &a) {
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
  if (scalesExtended(scale) && isExtendedIndex(v)) {
    a.index = reg(f->operand(v, 0)), a.scale = scale, a.extension = (*f)[v].opc == Opcode::SExt ? 6 : 2;
    return;
  }
  a.index = reg(v);
  // lea() multiplies by what is no power of 2.
  if (scale > 0 && scale <= std::numeric_limits<uint8_t>::max())
    a.scale = scale;
  else
    a.index = multiply(a.index, scale, true);
}

// Counts the accesses to each symbol.
void AArch64InstructionSelector::beginBlock(BlockId b) {
  symbol_uses.clear();
  uint32_t num_calls = 0;
  for (OpId op : f->ops(b)) {
    const Opcode opc = (*f)[op].opc;
    num_calls += opc == Opcode::Call;
    if (opc != Opcode::Load && opc != Opcode::Store)
      continue;
    const OpId p = opOf(f->operand(op, opc == Opcode::Store));
    if ((*f)[p].opc != Opcode::ConstSymbol)
      continue;
    auto [it, is_new] = symbol_uses.try_emplace((*f)[p].extra, SymbolUses{p, 0, 0, 0});
    SymbolUses &uses = it->second;
    if (f->symbolOffset(p) < f->symbolOffset(uses.lowest))
      uses.lowest = p;
    ++uses.count;
    if (is_new || uses.last_call != num_calls)
      ++uses.num_ranges, uses.last_call = num_calls;
  }
}

void AArch64InstructionSelector::matchAddress(OpId p, MMem &a) {
  for (;;) {
    p = opOf(p);
    if ((*f)[p].opc != Opcode::GEP)
      break;
    const OpId index = f->operand(p, 1);
    const uint32_t scale = (*f)[p].extra;
    if (std::optional<uint64_t> c = constInt(index)) {
      if (!addDisp(a, int64_t(*c) * scale))
        break;
    } else {
      if (a.index != no_mreg || !f->hasOneUse(p))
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
  if (def.opc == Opcode::ConstSymbol && a.index == no_mreg && m.symbols[def.extra].tls == TLSModel::None) {
    const bool is_local = m.symbols[def.extra].is_dso_local;
    // An address takes two instructions, and calls overwrite it.
    if (const auto uses = symbol_uses.find(def.extra);
        uses != symbol_uses.end() && (!is_local || uses->second.count > 2 * uses->second.num_ranges)) {
      const OpId lowest = uses->second.lowest;
      const int64_t disp = a.disp + int64_t(f->symbolOffset(p)) - f->symbolOffset(lowest);
      if (disp >= 0 && disp < (disp & 7 ? 256 : 4096)) {
        a.base_kind = MMem::Reg, a.base = reg(lowest), a.disp = disp;
        return;
      }
    }
    const int64_t offset = int64_t(f->symbolOffset(p)) + a.disp;
    if (is_local && isNear(offset)) {
      a.base_kind = MMem::Symbol, a.base = def.extra, a.disp = offset;
      return;
    }
  }
  a.base_kind = MMem::Reg, a.base = reg(p);
}

MReg AArch64InstructionSelector::lea(const MMem &a) {
  MReg base = a.base;
  int64_t disp = a.disp;
  if (a.base_kind != MMem::Reg) {
    MMem object = a;
    object.index = no_mreg, object.scale = 1, object.extension = 0, object.size = 0;
    base = make(RegClass::GR64, MOpcode::MOVXaddr, {mem(object)});
    disp = 0;
  }
  if (a.extension)
    base = make(RegClass::GR64, MOpcode::ADDXrx, {use(base), use(a.index), imm(a.extension << 3 | log2Of(a.scale))});
  else if (a.index != no_mreg)
    base = addProduct(base, a.index, a.scale, true);
  return addConstant(base, disp, true);
}

// The forms are [base, index], where the index may be scaled by the size, and
// [base, disp]. What only the frame decides is left to the emitter.
MMem AArch64InstructionSelector::legalize(MMem a, uint32_t size) {
  auto from = [&](MReg base, int32_t disp) {
    MMem r = a;
    r.base_kind = MMem::Reg, r.base = base, r.index = no_mreg, r.scale = 1, r.extension = 0, r.disp = disp;
    return r;
  };
  if (a.base_kind == MMem::Symbol) {
    // The offset in the page is scaled by the size.
    return 1u << a.align >= size ? a : from(lea(a), 0);
  }
  if (a.index == no_mreg) {
    const int32_t disp = a.disp;
    if (a.base_kind == MMem::Frame || (disp >= -256 && disp < 256) ||
        (disp >= 0 && disp < int64_t(4096 * size) && !(disp & (size - 1))))
      return a;
    // Accesses nearby can share the sum.
    if (disp > 0 && disp < 1 << 24 && (disp & 0xfff) < 256)
      return from(addConstant(a.base, disp & ~0xfff, true), disp & 0xfff);
    return from(addConstant(a.base, disp, true), 0);
  }
  if (a.base_kind == MMem::Frame) {
    MMem object = a;
    object.index = no_mreg, object.scale = 1, object.extension = 0;
    a.base_kind = MMem::Reg, a.base = lea(object), a.disp = 0;
  }
  if (a.scale != size && (a.scale != 1 || a.disp)) {
    const int32_t disp = a.disp;
    a.disp = 0;
    return legalize(from(lea(a), disp), size);
  }
  if (a.disp)
    a.base = addConstant(a.base, a.disp, true), a.disp = 0;
  return a;
}

MMem AArch64InstructionSelector::address(OpId p, uint32_t size, uint8_t align, bool is_volatile) {
  MMem a;
  matchAddress(p, a);
  a.size = size, a.align = align, a.is_volatile = is_volatile;
  return a;
}

// The address that a load for which foldsLoad() holds reads.
MMem AArch64InstructionSelector::loadMem(OpId v) {
  const uint32_t size = typeOf(v).size;
  while ((*f)[v].opc != Opcode::Load)
    v = f->operand(v, 0);
  return legalize(address(f->operand(v, 0), size, (*f)[v].flags & AlignMask), size);
}

void AArch64InstructionSelector::loadChunk(MReg r, const MMem &a) {
  MOpcode opc;
  switch (classOf(r)) {
  case RegClass::FR32:
    opc = MOpcode::LDRSui;
    break;
  case RegClass::FR64:
    opc = MOpcode::LDRDui;
    break;
  case RegClass::VR128:
    opc = MOpcode::LDRQvui;
    break;
  default:
    opc = at(MOpcode::LDRBBui, log2Of(a.size));
  }
  emit(opc, {definition(r), mem(legalize(a, a.size))});
}

void AArch64InstructionSelector::storeChunk(MReg r, const MMem &a) {
  const MOperand to = mem(legalize(a, a.size));
  switch (classOf(r)) {
  case RegClass::FR32:
    return emit(MOpcode::STRSui, {to, use(r)});
  case RegClass::FR64:
    return emit(MOpcode::STRDui, {to, use(r)});
  case RegClass::VR128:
    return emit(MOpcode::STRQui, {to, use(r)});
  default:
    emit(at(MOpcode::STRBBui, log2Of(a.size)), {to, as(r, a.size == 8)});
  }
}

void AArch64InstructionSelector::load(MReg r, PartTy ty, const MMem &a) {
  if (std::has_single_bit(ty.size))
    return loadChunk(r, a);
  // Sizes such as 3 and 6 in pieces.
  const bool is64 = ty.is64();
  MReg value = no_mreg;
  for (unsigned done = 0; done != ty.size;) {
    const unsigned n = std::bit_floor(uint8_t(ty.size - done));
    MReg piece = newReg(gpr(n == 8));
    loadChunk(piece, offsetMem(a, done, n));
    if (is64 && n != 8)
      piece = zeroExtend32(piece);
    value = done ? make(gpr(is64), wide(MOpcode::ORRWrs, is64), {use(value), use(piece), imm(8 * done)}) : piece;
    done += n;
  }
  copy(r, use(value));
}

void AArch64InstructionSelector::store(OpId v, unsigned part, PartTy ty, const MMem &a) {
  const Part x = resolve(v, part);
  const Op &def = (*f)[x.v];
  const bool is_zero = def.opc == Opcode::ConstNull || (def.opc == Opcode::ConstInt && x.part) ||
                       ((def.opc == Opcode::ConstInt || def.opc == Opcode::ConstFP) && !f->constBits(x.v));
  if (is_zero && std::has_single_bit(ty.size) && ty.size <= 8 && m.types[def.type].kind != TypeKind::Vector)
    return emit(at(MOpcode::STRBBzero, log2Of(ty.size)), {mem(legalize(a, ty.size))});
  if (def.opc == Opcode::ConstFP && !isRequested(x.v))
    return storeChunk(intConstant(f->constBits(x.v), ty.size == 8), a);
  if (ty.is_fp)
    return storeChunk(reg(v, part), a);
  if (std::has_single_bit(ty.size))
    return storeChunk(part ? reg(v, part) : lowBytes(v, ty.size), a);
  const MReg r = reg(v, part);
  const bool is64 = classOf(r) == RegClass::GR64;
  for (unsigned done = 0; done != ty.size;) {
    const unsigned n = std::bit_floor(uint8_t(ty.size - done));
    storeChunk(shift(Opcode::LShr, r, 8 * done, is64), offsetMem(a, done, n));
    done += n;
  }
}

void AArch64InstructionSelector::copyMemory(const MMem &to, const MMem &from, uint64_t size) {
  // All loads come first, so the two may overlap.
  MReg regs[16];
  unsigned n = 0;
  forEachChunk(size, [&](uint64_t offset, uint64_t bytes) {
    regs[n] = newReg(bytes == 16 ? RegClass::VR128 : gpr(bytes == 8));
    loadChunk(regs[n++], offsetMem(from, offset, bytes));
  });
  n = 0;
  forEachChunk(size, [&](uint64_t offset, uint64_t bytes) { storeChunk(regs[n++], offsetMem(to, offset, bytes)); });
}

bool AArch64InstructionSelector::selectSmallMemory(const CallInfo &call, std::span<const OpId> args) {
  std::optional<uint64_t> size = constInt(args[2]);
  if (!size || *size > 128)
    return false;
  if (!*size)
    return true;
  const bool is_volatile = args.size() > 3 && constInt(args[3]) == 1;
  if (call.kind != Intrinsic::Memset) {
    copyMemory(address(args[0], 0, call.dst_align, is_volatile), address(args[1], 0, call.src_align, is_volatile),
               *size);
    return true;
  }
  std::optional<uint64_t> c = constInt(args[1]);
  if (!c && (*f)[args[1]].opc == Opcode::ConstPoison)
    return true;
  const uint64_t ones = 0x0101010101010101;
  const MMem to = address(args[0], 0, call.dst_align, is_volatile);
  MReg wide = no_mreg;
  if (!c)
    wide = make(RegClass::GR64, MOpcode::MULXrr, {use(extend(args[1], false, 64)), use(intConstant(ones, true))});
  else if (*c)
    wide = intConstant(*c * ones, true);
  auto visit = [&](uint64_t offset, uint64_t n) {
    const MMem a = offsetMem(to, offset, n);
    wide == no_mreg ? emit(at(MOpcode::STRBBzero, log2Of(n)), {mem(legalize(a, n))}) : storeChunk(wide, a);
  };
  forEachChunk(*size, [&](uint64_t offset, uint64_t n) {
    if (n != 16)
      return visit(offset, n);
    visit(offset, 8);
    visit(offset + 8, 8);
  });
  return true;
}

void AArch64InstructionSelector::jumpToTable(uint32_t table, MReg index) {
  const MReg base = make(RegClass::GR64, MOpcode::MOVXaddr, {mem({.base_kind = MMem::JumpTable, .base = table})});
  const MReg offset =
      make(RegClass::GR64, MOpcode::LDRSWui,
           {mem({.base_kind = MMem::Reg, .scale = 4, .base = base, .index = index, .align = 2, .size = 4})});
  emit(MOpcode::BR, {use(make(RegClass::GR64, MOpcode::ADDXrs, {use(base), use(offset), imm(0)}))});
}

//===----------------------------------------------------------------------===//
// Calls
//===----------------------------------------------------------------------===//

void AArch64InstructionSelector::selectArguments() {
  for (const ABIPart &p : argsOf(sig)) {
    if (p.is_byval)
      continue;
    const MReg r = regOf(OpId(p.value), p.part);
    if (!r)
      continue;
    if (p.in_memory)
      return fail("argument in memory");
    if (p.reg != NoReg) {
      out->live_ins.push(p.reg);
      copy(r, use(p.reg));
      continue;
    }
    const uint32_t object = out->frame.push({.size = p.ty.size,
                                             .align = uint8_t(p.is_packed ? log2Of(p.ty.size) : 3),
                                             .is_fixed = true,
                                             .is_immutable = true,
                                             .offset = p.stack_offset});
    MMem a = frameMem(object, 0, p.ty.size);
    a.is_invariant = true;
    load(r, p.ty, a);
  }
}

void AArch64InstructionSelector::lowerCall(const Signature &s, std::span<const OpId> args, OpId callee,
                                           uint32_t library, OpId op, bool, uint32_t pad, bool is_tail) {
  if (s.unsupported) {
    if (failure.empty())
      failure = std::string("call ") + s.unsupported;
    return;
  }
  auto argument = [&](const ABIPart &p) {
    if (!p.ty.is_fp && p.ty.bits < 32 && p.extension != Extension::None)
      return extend(args[p.value], p.extension == Extension::Sign, 32);
    return reg(args[p.value], p.part);
  };
  // The registers first: what they need must not be inside of the call.
  struct Copy {
    Reg to;
    MReg from;
  };
  OwnedVec<Copy> copies;
  OwnedVec<MReg> stack_values;
  OwnedVec<MMem> objects;
  for (const ABIPart &p : argsOf(s)) {
    if (p.in_memory)
      return fail("argument in memory");
    if (p.reg != NoReg) {
      copies.push({p.reg, argument(p)});
    } else if (p.is_byval) {
      if (p.size > 128)
        return fail("large argument in memory");
      objects.push(address(args[p.value], p.size, 0));
    } else {
      stack_values.push(argument(p));
    }
  }
  for (const ABIPart &p : resultsOf(s))
    if (p.in_memory)
      return fail("result in memory");
  OwnedVec<MOperand> operands;
  MOpcode opc = is_tail ? MOpcode::TCRETURNdi : MOpcode::BL;
  if (callee != OpId::None) {
    if (OpId x = opOf(callee); (*f)[x].opc == Opcode::ConstSymbol && !f->symbolOffset(x)) {
      library = (*f)[x].extra;
    } else {
      opc = is_tail ? MOpcode::TCRETURNri : MOpcode::BLR;
      operands.push(use(reg(callee)));
    }
  }
  if (operands.empty()) {
    if (m.symbols[library].function == uint32_t(info - m.functions.begin()))
      out->recursive_symbol = library;
    operands.push(symbol(library));
  }
  const uint32_t stack_size = alignTo(s.stack_size, 16);
  assert(!is_tail || !stack_size);
  if (pad != ~0u)
    emit(MOpcode::INVOKE_BEGIN, {imm(pad)});
  if (!is_tail)
    emit(MOpcode::ADJCALLSTACKDOWN64, {imm(stack_size), imm(0), imm(0)});
  if (s.stack_size) {
    const MReg sp = newReg(RegClass::GR64);
    copy(sp, use(SP));
    uint32_t next_value = 0, next_object = 0;
    for (const ABIPart &p : argsOf(s)) {
      if (p.reg != NoReg)
        continue;
      MMem a{.base_kind = MMem::Reg,
             .base = sp,
             .disp = int32_t(p.stack_offset),
             .align = uint8_t(p.is_packed ? log2Of(p.ty.size) : 3),
             .size = p.size};
      if (p.is_byval) {
        copyMemory(a, objects[next_object++], p.size);
        continue;
      }
      const MReg r = stack_values[next_value++];
      a.size = p.is_packed || p.ty.is_fp ? p.ty.size : classOf(r) == RegClass::GR64 ? 8 : 4;
      storeChunk(r, a);
    }
  }
  for (Copy x : copies) {
    copy(x.to, use(x.from));
    operands.push({.kind = MOperand::ImplicitUse, .sub = subOf(classOf(x.from)), .index = x.to});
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

// The descriptor begins with a function that takes its address.
void AArch64InstructionSelector::selectThreadLocalAddress(OpId op, OpId v) {
  if ((*f)[v].opc != Opcode::ConstSymbol || f->symbolOffset(v) || m.symbols[(*f)[v].extra].tls == TLSModel::None)
    return fail("thread-local address");
  const MReg descriptor = make(RegClass::GR64, MOpcode::LDRXui,
                               {mem({.base_kind = MMem::Symbol,
                                     .reloc = Reloc::TlvPageOff12,
                                     .base = (*f)[v].extra,
                                     .align = 3,
                                     .is_invariant = true,
                                     .size = 8})});
  const MReg function =
      make(RegClass::GR64, MOpcode::LDRXui, {mem({.base_kind = MMem::Reg, .base = descriptor, .align = 3, .size = 8})});
  emit(MOpcode::ADJCALLSTACKDOWN64, {imm(0), imm(0), imm(0)});
  copy(X0, use(descriptor));
  emit(MOpcode::BLR,
       {use(function), {.kind = MOperand::ImplicitUse, .index = X0}, {.kind = MOperand::ImplicitDef, .index = X0}});
  emit(MOpcode::ADJCALLSTACKUP64, {imm(0), imm(0)});
  out->has_calls = true;
  copy(result(op), use(X0));
}
} // namespace lamvil
