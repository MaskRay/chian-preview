//===- DirectCodeGen.cpp - Code generation in two walks -------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
// Values, registers, control flow and calls. The instructions are in the
// subclasses of the targets.
#include "CodeGen/DirectCodeGen.h"

namespace lamvil {
//===----------------------------------------------------------------------===//
// Types
//===----------------------------------------------------------------------===//

void DirectCodeGen::failType(const char *reason, TypeId t) {
  static const char *const names[] = {"void",  "integer", "float",        "pointer",     "vector", "struct",
                                      "bytes", "other",   "wide integer", "long double", "array"};
  if (failure.empty())
    failure = std::string(reason) + " " + names[unsigned(m.types[t].kind)];
}

PartTy DirectCodeGen::scalarTy(OpId v) {
  const ValueTy &ty = typeOf(v);
  if (ty.isScalar() && m.types[(*f)[v].type].kind != TypeKind::Vector)
    return ty.parts[0];
  failType("type", (*f)[v].type);
  return i64;
}

//===----------------------------------------------------------------------===//
// Registers
//===----------------------------------------------------------------------===//

DirectCodeGen::RegLock DirectCodeGen::take(Reg r) {
  assert(!(used & bit(r)) && "register in use");
  if (isFP(r) && m.no_sse)
    fail("-mno-sse with floating-point or vector values");
  used |= bit(r);
  zero_extended &= ~bit(r);
  valueEvent(ValueEvent::Register, r);
  return RegLock(*this, r);
}

DirectCodeGen::RegLock DirectCodeGen::alloc(bool is_fp, Reg hint) {
  if (hint != NoReg && isFP(hint) == is_fp && !(used & bit(hint)))
    return take(hint);
  std::span<const Reg> regs = regOrder(is_fp);
  for (Reg r : regs)
    if (!(used & bit(r)))
      return take(r);
  // Prefer a register that needs no store, then the oldest value.
  Reg victim = NoReg;
  for (Reg r : regs) {
    if (locks[r] || (on_edge && !(clean & bit(r))))
      continue;
    if (clean & bit(r)) {
      victim = r;
      break;
    }
    if (victim == NoReg || owner[r] < owner[victim])
      victim = r;
  }
  if (victim == NoReg) {
    fail("out of registers");
    return RegLock(*this, regs[0]);
  }
  evict(victim);
  return take(victim);
}

DirectCodeGen::RegLock DirectCodeGen::claim(Reg r) {
  if (!(used & bit(r)))
    return take(r);
  if (locks[r]) {
    fail("register conflict");
    return RegLock(*this, r);
  }
  if (!(clean & bit(r)))
    for (Reg free : regOrder(isFP(r))) {
      if (used & bit(free))
        continue;
      move(free, r);
      uint32_t o = owner[r];
      bool is_zext = zero_extended & bit(r);
      detach(r);
      zero_extended &= ~bit(free);
      bind(OpId(o / 2), o % 2, free);
      zero_extended |= is_zext ? bit(free) : 0;
      return take(r);
    }
  evict(r);
  return take(r);
}

void DirectCodeGen::bind(OpId v, unsigned part, Reg r) {
  Value &value = values[v];
  assert(owner[r] == no_owner && value.reg[part] == NoReg);
  owner[r] = uint32_t(v) * 2 + part;
  value.reg[part] = r;
  used |= bit(r);
  holds(ValueEvent::Register, r, v, part);
  if (value.stored >> part & 1)
    clean |= bit(r);
  else
    clean &= ~bit(r);
}

void DirectCodeGen::detach(Reg r) {
  values[OpId(owner[r] / 2)].reg[owner[r] % 2] = NoReg;
  owner[r] = no_owner;
  if (!locks[r])
    used &= ~bit(r);
}

void DirectCodeGen::evict(Reg r) {
  if (!(clean & bit(r))) {
    OpId v = OpId(owner[r] / 2);
    unsigned part = owner[r] % 2;
    store(r, isFP(r) ? f64 : i64, frame(slotFor(v, part)).mem);
    holds(ValueEvent::Frame, slotFor(v, part), v, part);
    values[v].stored |= 1 << part;
  }
  detach(r);
}

void DirectCodeGen::dropRegisters() {
  for (uint64_t regs = used; regs; regs &= regs - 1)
    if (Reg r = std::countr_zero(regs); owner[r] != no_owner)
      detach(r);
}

//===----------------------------------------------------------------------===//
// Values
//===----------------------------------------------------------------------===//

int32_t DirectCodeGen::slotFor(OpId v, unsigned part) {
  Value &value = values[v];
  if (value.slot == no_slot) {
    const ValueTy &ty = typeOf(v);
    if (!value.is_global && ty.isScalar() && !returns_twice) {
      block_spills.push(v);
      if (!free_slots.empty())
        return value.slot = free_slots.pop();
    }
    value.slot = ty.in_memory ? allocFrame(std::max<uint64_t>(m.types[(*f)[v].type].size, 1), 16)
                              : allocFrame(ty.num_parts == 2 ? 16 : 8, 8);
  }
  return value.slot + 8 * part;
}

void DirectCodeGen::constantInto(Reg r, OpId c, unsigned part) {
  const Op &def = (*f)[c];
  switch (def.opc) {
  case Opcode::ConstPoison:
    return;
  case Opcode::ConstInt:
    moveImm(r, part ? 0 : f->constBits(c));
    zero_extended |= bit(r);
    return;
  case Opcode::ConstFP:
    return moveFPImm(r, f->constBits(c), typeOf(c).parts[0]);
  case Opcode::ConstNull:
    return isFP(r) ? moveFPImm(r, 0, f64) : moveImm(r, 0);
  case Opcode::ConstSplat:
    return isFP(r) ? moveFPImm(r, splatBits(m, *f, c), typeOf(c).parts[part]) : moveImm(r, splatBits(m, *f, c));
  case Opcode::ConstSymbol:
    return lea(r, address(c).mem);
  default:
    break;
  }
  const SymbolInfo &s = m.symbols[def.extra];
  if (!s.data)
    return fail("constant");
  const ValueTy &ty = typeOf(c);
  PartTy p = ty.parts[part];
  for (const DataReloc &reloc : m.data_relocs.slice(s.first_reloc, s.num_relocs))
    if (reloc.offset == ty.offsets[part]) {
      if (isFP(r))
        return fail("constant");
      return lea(r, symbolAddress(reloc.symbol, reloc.addend).mem);
    }
  uint64_t bits = 0;
  memcpy(&bits, s.data + ty.offsets[part], p.size);
  if (isFP(r))
    return moveFPImm(r, bits, p);
  moveImm(r, bits);
  zero_extended |= bit(r);
}

// Deferred values may be evaluated more than once, so this does not take over
// the registers of their operands.
void DirectCodeGen::readInto(Reg r, OpId v, unsigned part) {
  if (failed())
    return;
  if (isConstant((*f)[v].opc))
    return constantInto(r, v, part);
  Value &value = values[v];
  switch (value.kind) {
  case Value::FrameObject:
  case Value::Address:
    return lea(r, address(v).mem);
  case Value::Compare:
    if (setCC(r, condition(v)))
      zero_extended |= bit(r);
    return;
  case Value::Load:
    load(r, scalarTy(v), address(f->operand(v, 0)).mem);
    zero_extended |= bit(r);
    return;
  case Value::Memory:
    return failType("type", (*f)[v].type);
  case Value::Normal:
    break;
  }
  if (Reg src = value.reg[part]; src != NoReg) {
    move(r, src);
    if (zero_extended & bit(src))
      zero_extended |= bit(r);
    return;
  }
  if (!(value.stored >> part & 1))
    return fail("value is not available");
  load(r, isFP(r) ? f64 : i64, frame(slotFor(v, part)).mem);
}

DirectCodeGen::RegLock DirectCodeGen::use(OpId v, unsigned part) {
  bool is_normal = isNormal(v);
  if (is_normal && values[v].reg[part] != NoReg)
    return RegLock(*this, values[v].reg[part]);
  RegLock r = alloc(typeOf(v).parts[part].is_fp);
  readInto(r, v, part);
  if (is_normal && !on_edge && !failed())
    bind(v, part, r);
  return r;
}

DirectCodeGen::RegLock DirectCodeGen::useMut(OpId v, unsigned part, Reg hint) {
  if (isNormal(v)) {
    Reg r = values[v].reg[part];
    if (r != NoReg && values[v].uses == 1 && !on_edge && !locks[r]) {
      RegLock l(*this, r);
      detach(r);
      valueEvent(ValueEvent::Register, r);
      return l;
    }
  }
  RegLock r = alloc(typeOf(v).parts[part].is_fp, hint);
  readInto(r, v, part);
  return r;
}

DirectCodeGen::RegLock DirectCodeGen::useIn(OpId v, unsigned part, Reg r) {
  bool is_last = isNormal(v) && values[v].uses == 1;
  if (is_last && values[v].reg[part] == r && !locks[r]) {
    RegLock l(*this, r);
    detach(r);
    valueEvent(ValueEvent::Register, r);
    return l;
  }
  RegLock l = claim(r);
  readInto(l, v, part);
  // The last use leaves no reason to keep the source.
  if (is_last && !on_edge && values[v].reg[part] != NoReg && !locks[values[v].reg[part]])
    detach(values[v].reg[part]);
  return l;
}

int32_t DirectCodeGen::slotOnly(OpId v, unsigned part) {
  if (!isNormal(v) || values[v].reg[part] != NoReg || !(values[v].stored >> part & 1))
    return no_slot;
  return slotFor(v, part);
}

DirectCodeGen::RegLock DirectCodeGen::useExt(OpId v, PartTy ty, bool is_signed, Reg hint) {
  if (is_signed && !ty.is64() && isDeferred(v, Value::Load)) {
    Addr a = address(f->operand(v, 0));
    RegLock r = allocGP(hint);
    loadSigned(r, ty, a.mem);
    return r;
  }
  if (ty.bits == 64 || !isNormal(v) || values[v].uses == 1) {
    RegLock r = useMut(v, 0, hint);
    is_signed ? sext(r, ty) : zext(r, ty);
    return r;
  }
  RegLock src = use(v);
  RegLock r = allocGP(hint);
  extend(r, src, ty, is_signed);
  if (!is_signed)
    zero_extended |= bit(r);
  return r;
}

void DirectCodeGen::define(OpId op, RegLock r, bool is_zext, unsigned part) {
  if (failed())
    return;
  const Value &value = values[op];
  assert(value.kind == Value::Normal);
  if (is_zext)
    zero_extended |= bit(r);
  else
    zero_extended &= ~bit(r);
  // The uses of a global value may come earlier in the layout.
  if (!value.uses && !value.is_global)
    return holds(ValueEvent::Register, r, op, part);
  if (value.is_global) {
    store(r, isFP(r) ? f64 : i64, frame(slotFor(op, part)).mem);
    holds(ValueEvent::Frame, slotFor(op, part), op, part);
  }
  bind(op, part, r);
}

void DirectCodeGen::zext(Reg r, PartTy ty) {
  if (ty.bits == 64 || (zero_extended & bit(r)))
    return;
  extend(r, r, ty, /*is_signed=*/false);
  zero_extended |= bit(r);
}

void DirectCodeGen::sext(Reg r, PartTy ty) {
  if (ty.bits == 64)
    return;
  extend(r, r, ty, /*is_signed=*/true);
  zero_extended &= ~bit(r);
}

void DirectCodeGen::consume(OpId v) {
  if (isConstant((*f)[v].opc))
    return;
  Value &value = values[v];
  if (value.uses == max_uses)
    return;
  assert(value.uses && "more uses than counted");
  if (--value.uses)
    return;
  if (value.kind == Value::Normal) {
    for (Reg r : value.reg)
      if (r != NoReg)
        detach(r);
    if (!value.is_global && value.slot != no_slot && typeOf(v).isScalar())
      free_slots.push(value.slot);
  } else if (value.kind != Value::Memory && value.kind != Value::FrameObject) {
    for (OpId v : f->operands(v))
      consume(v);
  }
}

void DirectCodeGen::consumeOperands(OpId op) {
  operands_consumed = true;
  for (OpId v : f->operands(op))
    consume(v);
}

//===----------------------------------------------------------------------===//
// Memory
//===----------------------------------------------------------------------===//

bool DirectCodeGen::clobbersCalleeSaved() const {
  uint64_t callee_saved = 0;
  for (const Reg r : regs.callee_saved)
    callee_saved |= bit(r);
  for (uint32_t b = 0; b != f->numBlocks(); ++b)
    for (OpId op : f->ops(BlockId(b)))
      if (const Op &def = (*f)[op]; def.opc == Opcode::Call || def.opc == Opcode::Invoke) {
        const CallInfo &call = m.calls[def.extra];
        if (m.abis[call.abi].convention == CallConv::PreserveNone ||
            (call.kind == Intrinsic::InlineAsm && call.assembly != ~0u &&
             asmClobbers(m.assembly[call.assembly]) & callee_saved))
          return true;
      }
  return false;
}

std::vector<DirectCodeGen::RegLock> DirectCodeGen::claimForAsm(const InlineAsm &a) {
  std::vector<RegLock> held;
  for (uint64_t r = asmClobbers(a); r; r &= r - 1)
    held.push_back(claim(std::countr_zero(r)));
  return held;
}

// Calls `access` for the registers that this function has to keep only because it has the attribute ms_abi.
template <class F> void DirectCodeGen::forEachKeptByMS(F access) {
  if (sig.convention != CallConv::MS)
    return;
  int32_t slot = ms_save;
  for (const Reg r : regs.ms_callee_saved)
    if (!isFP(r) || !m.no_sse)
      access(r, isFP(r) ? v128 : i64, frame(slot).mem), slot += 16;
}

void DirectCodeGen::leave(Reg callee, bool is_notrack) {
  for (unsigned i = 0; saves_registers && i != regs.callee_saved.size(); ++i) {
    const Reg r = regs.callee_saved[i];
    load(r, isFP(r) ? f64 : i64, frame(-8 * int(i + 1)).mem);
  }
  forEachKeptByMS([&](Reg r, PartTy ty, const Mem &slot) { load(r, ty, slot); });
  epilogue(callee, is_notrack);
}

int32_t DirectCodeGen::allocFrame(uint64_t size, uint64_t align) {
  frame_size = alignTo(frame_size + size, align);
  if (frame_size > 1u << 30)
    fail("frame size");
  return -int32_t(frame_size);
}

DirectCodeGen::Addr DirectCodeGen::address(OpId p) {
  Addr a;
  int64_t disp = 0;
  auto set_base = [&](RegLock r) {
    a.mem.base = r;
    a.base = std::move(r);
  };
  for (;;) {
    const Op &def = (*f)[p];
    if (isDeferred(p, Value::FrameObject)) {
      a.mem.base = regs.frame;
      disp += values[p].slot;
      break;
    }
    if (def.opc == Opcode::ConstSymbol) {
      Addr s = symbolAddress(def.extra, f->symbolOffset(p) + disp);
      if (a.index == NoReg)
        return s;
      RegLock r = allocGP();
      lea(r, s.mem);
      set_base(std::move(r));
      disp = 0;
      break;
    }
    if (!isDeferred(p, Value::Address)) {
      set_base(use(p));
      break;
    }
    OpId index = f->operand(p, 1);
    if ((*f)[index].opc == Opcode::ConstInt) {
      disp += f->constBits(index) * def.extra;
    } else if (a.index != NoReg) {
      RegLock r = allocGP();
      lea(r, address(p).mem);
      set_base(std::move(r));
      break;
    } else {
      a.index = use(index);
      a.mem.index = a.index;
      a.mem.scale = def.extra;
    }
    p = f->operand(p, 0);
  }
  if (!isInt32(disp)) {
    RegLock r = allocGP();
    lea(r, a.mem);
    addImm(r, r, disp);
    return Addr::reg(std::move(r));
  }
  a.mem.disp = disp;
  return a;
}

DirectCodeGen::Addr DirectCodeGen::valueAddress(OpId v) {
  const Op &def = (*f)[v];
  if (!isConstant(def.opc))
    return frame(slotFor(v));
  if (def.opc == Opcode::ConstOpaque) {
    if (!m.symbols[def.extra].data)
      fail("constant");
    return symbolAddress(def.extra, 0);
  }
  const TypeInfo &type = m.types[def.type];
  Addr a = frame(allocFrame(std::max<uint64_t>(type.size, 1), 16));
  if (def.opc == Opcode::ConstNull) {
    fillMemory(a, 0, type.size);
  } else if (def.opc == Opcode::ConstSplat && m.types[type.element].bits >= 8 && type.size % 8 == 0) {
    RegLock r = allocGP();
    moveImm(r, splatBits(m, *f, v));
    for (uint64_t offset = 0; offset != type.size; offset += 8)
      store(r, i64, a.at(offset));
  } else if (def.opc != Opcode::ConstPoison) {
    fail("constant");
  }
  return a;
}

void DirectCodeGen::fillMemory(const Addr &dst, uint8_t byte, uint64_t size) {
  const bool in_vector = !byte && size >= 16 && !m.no_sse;
  const uint64_t bits = 0x0101010101010101u * byte;
  RegLock r;
  if (in_vector)
    r = alloc(true), moveFPImm(r, 0, f64);
  else if (byte)
    r = allocGP(), moveImm(r, size < 8 ? uint32_t(bits) : bits);
  for (uint64_t offset = 0; offset != size;) {
    const uint64_t left = size - offset;
    const unsigned widest = in_vector ? 16 : 8, n = left >= widest ? widest : std::bit_floor(left);
    const PartTy ty{uint8_t(n), uint8_t(8 * n), in_vector && n >= 4};
    if (byte || ty.is_fp)
      store(r, ty, dst.at(offset));
    else
      storeImm(0, ty, dst.at(offset));
    offset += n;
  }
}

void DirectCodeGen::copyMemory(const Addr &dst, const Addr &src, uint64_t size) {
  for (uint64_t offset = 0; offset != size;) {
    uint64_t left = size - offset;
    unsigned widest = m.no_sse ? 8 : 16, n = left >= widest ? widest : std::bit_floor(left);
    RegLock r = alloc(n == 16);
    PartTy ty{uint8_t(n), uint8_t(8 * n), n == 16};
    load(r, ty, src.at(offset));
    store(r, ty, dst.at(offset));
    offset += n;
  }
}

void DirectCodeGen::storeValue(OpId v, const Addr &a, int64_t offset) {
  const ValueTy ty = typeOf(v);
  Addr dst;
  dst.mem = a.at(offset);
  if (ty.in_memory)
    return (*f)[v].opc == Opcode::ConstNull ? fillMemory(dst, 0, ty.size) : copyMemory(dst, valueAddress(v), ty.size);
  for (unsigned p = 0; p != ty.num_parts; ++p) {
    RegLock r = use(v, p);
    if (ty.parts[p].bits % 8)
      zext(r, ty.parts[p]);
    store(r, ty.parts[p], dst.at(ty.offsets[p]));
  }
}

void DirectCodeGen::loadValue(OpId op, const Addr &a, int64_t offset) {
  const ValueTy ty = typeOf(op);
  if (ty.in_memory) {
    Addr src;
    src.mem = a.at(offset);
    return copyMemory(frame(slotFor(op)), src, ty.size);
  }
  // A register of the address may become free only after the last load.
  RegLock parts[2];
  for (unsigned p = 0; p != ty.num_parts; ++p) {
    parts[p] = alloc(ty.parts[p].is_fp, p ? Reg(NoReg) : hint(op));
    load(parts[p], ty.parts[p], a.at(offset + ty.offsets[p]));
  }
  for (unsigned p = 0; p != ty.num_parts; ++p)
    define(op, std::move(parts[p]), !ty.parts[p].is_fp, p);
}

//===----------------------------------------------------------------------===//
// Branches
//===----------------------------------------------------------------------===//

DirectCodeGen::Cond DirectCodeGen::invert(Cond c) {
  c.combine = c.combine == Cond::One ? Cond::One : c.combine == Cond::Or ? Cond::And : Cond::Or;
  c.cc ^= 1, c.cc2 ^= 1;
  return c;
}

uint32_t DirectCodeGen::addBranch(BlockId b, bool is_conditional) {
  const uint32_t i = branches.push({offset(), 0, b, is_conditional});
  valueEvent(ValueEvent::Jump, b == BlockId::None ? branchLabel(i) : blockLabel(b));
  return i;
}

uint32_t DirectCodeGen::jumpIf(Cond c, BlockId b) {
  if (c.combine == Cond::And) {
    uint32_t skip = jumpOn(c.cc ^ 1, BlockId::None);
    uint32_t first = jumpOn(c.cc2, b);
    bindBranches(skip, skip + 1);
    return first;
  }
  uint32_t first = jumpOn(c.cc, b);
  if (c.combine == Cond::Or)
    jumpOn(c.cc2, b);
  return first;
}

void DirectCodeGen::bindBranches(uint32_t first, uint32_t last) {
  for (; first != last; ++first) {
    branches[first].target = offset();
    valueEvent(ValueEvent::Label, branchLabel(first));
  }
}

void DirectCodeGen::jumpTo(BlockId b, bool force) {
  if (force || b != next_block)
    jump(b);
}

// Makes registers available for edge code, which must not spill.
void DirectCodeGen::reserveForEdges() {
  for (bool is_fp : {false, true}) {
    unsigned need = is_fp ? 2 : 3, available = 0;
    std::span<const Reg> regs = regOrder(is_fp);
    for (Reg r : regs)
      available += !locks[r] && (!(used & bit(r)) || (clean & bit(r)));
    for (Reg r : regs) {
      if (available >= need)
        break;
      if (locks[r] || !(used & bit(r)) || (clean & bit(r)))
        continue;
      evict(r);
      ++available;
    }
  }
}

// Stores the inputs of the phis of succ. An input that is a phi of succ, whose
// slot has been written by then, is copied first, and so is one that shares it.
void DirectCodeGen::edge(BlockId pred, BlockId succ) {
  if (!hasPhis(succ))
    return;
  // Blocks that end in the same one often follow each other in its list.
  const auto preds = f->preds(succ);
  uint32_t n = last_edge.succ == succ ? last_edge.index : 0;
  while (preds[n] != pred)
    n = n + 1 == preds.size() ? 0 : n + 1;
  last_edge = {succ, n};
  struct Move {
    OpId phi, in;
    int32_t copy;
  };
  OwnedVec<Move> moves;
  uint32_t num_copies = 0;
  for (OpId phi : f->phis(succ)) {
    OpId in = f->operand(phi, n);
    Opcode opc = (*f)[in].opc;
    if (!f->hasUses(phi) || in == phi || opc == Opcode::ConstPoison)
      continue;
    int32_t copy = no_slot;
    const int32_t slot = shares_slots ? values[in].slot : no_slot;
    if (((opc == Opcode::Phi && (*f)[in].block == succ) || slot != no_slot) &&
        std::any_of(moves.begin(), moves.end(),
                    [&](const Move &x) { return x.phi == in || (slot != no_slot && values[x.phi].slot == slot); })) {
      const ValueTy &ty = typeOf(in);
      if (ty.in_memory) {
        copy = allocFrame(alignTo(ty.size, 16), 16);
      } else {
        if (num_copies == copy_slots.size())
          copy_slots.push(allocFrame(16, 16));
        copy = copy_slots[num_copies++];
      }
      if (ty.in_memory)
        copyMemory(frame(copy), frame(slotFor(in)), ty.size);
      for (unsigned p = 0; p != ty.num_parts && !ty.in_memory; ++p) {
        RegLock r = use(in, p);
        store(r, isFP(r) ? f64 : i64, frame(copy + 8 * p).mem);
      }
    }
    moves.push({phi, in, copy});
  }
  for (auto [phi, in, copy] : moves) {
    const ValueTy ty = typeOf(phi);
    if (ty.in_memory) {
      copyMemory(frame(slotFor(phi)), copy != no_slot ? frame(copy) : valueAddress(in), ty.size);
      continue;
    }
    for (unsigned p = 0; p != ty.num_parts; ++p) {
      Addr slot = frame(slotFor(phi, p));
      PartTy word = ty.parts[p].is_fp ? f64 : i64;
      if (copy != no_slot) {
        RegLock r = alloc(word.is_fp);
        load(r, word, frame(copy + 8 * p).mem);
        store(r, word, slot.mem);
      } else if ((*f)[in].opc != Opcode::ConstInt || !storeImm(p ? 0 : f->constBits(in), i64, slot.mem)) {
        RegLock r = use(in, p);
        store(r, word, slot.mem);
      }
      holds(ValueEvent::Frame, slotFor(phi, p), in, p);
    }
  }
}

void DirectCodeGen::compileCondBr(OpId op) {
  BlockId b = (*f)[op].block, t = f->succs(b)[0], e = f->succs(b)[1];
  OpId cond = f->operand(op, 0);
  if ((*f)[cond].opc == Opcode::ConstInt || t == e) {
    BlockId to = (*f)[cond].opc == Opcode::ConstInt && !f->constBits(cond) ? e : t;
    edge(b, to);
    return jumpTo(to);
  }
  if (hasPhis(t) || hasPhis(e))
    reserveForEdges();
  Cond c = condition(cond);
  if (failed())
    return;
  on_edge = true;
  // Branch straight to a successor without phis, preferably not the next block.
  if (hasPhis(t) ? !hasPhis(e) : t == next_block && !hasPhis(e)) {
    c = invert(c);
    std::swap(t, e);
  }
  if (!hasPhis(t)) {
    jumpIf(c, t);
  } else {
    uint32_t first = jumpIf(invert(c), BlockId::None), last = branches.size();
    edge(b, t);
    jump(t);
    bindBranches(first, last);
  }
  edge(b, e);
  jumpTo(e);
  on_edge = false;
}

void DirectCodeGen::compileSwitch(OpId op) {
  BlockId b = (*f)[op].block, other = f->succs(b)[0];
  OpId cond = f->operand(op, 0);
  PartTy ty = scalarTy(cond);
  if (failed())
    return;
  bool is64 = ty.is64();
  RegLock r = use(cond);
  if (ty.isNarrow())
    zext(r, ty);
  if (std::any_of(f->succs(b).begin(), f->succs(b).end(), [&](BlockId s) { return hasPhis(s); }))
    reserveForEdges();
  on_edge = true;
  // Case values as the compare sees them, so that their signed order is the
  // order of the compare.
  struct Case {
    int64_t value;
    BlockId to;
  };
  OwnedVec<Case> cases;
  for (uint32_t i = 1; i != (*f)[op].numOperands(); ++i) {
    uint64_t v = f->constBits(f->operand(op, i));
    cases.push({is64 ? int64_t(v) : int32_t(v), f->succs(b)[i]});
  }
  std::sort(cases.begin(), cases.end(), [](const Case &x, const Case &y) { return x.value < y.value; });
  // Jumps to the edge code of the default, emitted last.
  OwnedVec<uint32_t> default_jumps;
  // Search more than this many cases in halves: a chain of compares runs through
  // half of the cases on average.
  constexpr uint32_t max_chain = 4;
  auto search = [&](auto &self, uint32_t begin, uint32_t end) -> void {
    if (end - begin > max_chain) {
      uint32_t mid = begin + (end - begin) / 2;
      uint32_t upper = jumpIf(compareImm(r, is64, cases[mid - 1].value, /*greater=*/true), BlockId::None);
      self(self, begin, mid);
      uint32_t j = jump(hasPhis(other) ? BlockId::None : other);
      if (hasPhis(other))
        default_jumps.push(j);
      bindBranches(upper, upper + 1);
      return self(self, mid, end);
    }
    for (; begin != end; ++begin) {
      auto [value, to] = cases[begin];
      Cond c = compareImm(r, is64, value, /*greater=*/false);
      if (!hasPhis(to)) {
        jumpIf(c, to);
        continue;
      }
      uint32_t skip = jumpIf(invert(c), BlockId::None);
      edge(b, to);
      jump(to);
      bindBranches(skip, skip + 1);
    }
  };
  search(search, 0, cases.size());
  for (uint32_t j : default_jumps)
    bindBranches(j, j + 1);
  r.reset();
  edge(b, other);
  jumpTo(other);
  on_edge = false;
}

//===----------------------------------------------------------------------===//
// Calls
//===----------------------------------------------------------------------===//

// Calls `callee`, or if it is None, the library function `library`.
void DirectCodeGen::lowerCall(const Signature &s, std::span<const OpId> args, OpId callee, uint32_t library, OpId op,
                              bool is_vararg, bool may_throw, uint32_t pad, bool is_tail) {
  if (s.unsupported) {
    if (failure.empty())
      failure = std::string("call ") + s.unsupported;
    return;
  }
  auto extend_arg = [&](Reg r, const ABIPart &p) {
    if (p.extension == Extension::Zero)
      zext(r, p.ty);
    else if (p.extension == Extension::Sign)
      sext(r, p.ty);
  };
  for (const ABIPart &p : argsOf(s)) {
    if (p.reg != NoReg)
      continue;
    OpId v = args[p.value];
    Addr dst = stack(p.stack_offset);
    if (p.is_byval) {
      copyByVal(dst, v, p.size);
      continue;
    }
    if (p.in_memory) {
      copyMemory(dst, valueAddress(v), 16);
      continue;
    }
    if ((*f)[v].opc == Opcode::ConstInt && !isWide(v)) {
      int64_t imm = f->constBits(v);
      if (p.extension == Extension::Sign)
        imm = signExtend(imm, p.ty.bits);
      if (storeImm(p.ty.is64() ? imm : int32_t(imm), stackTy(p), dst.mem))
        continue;
    }
    RegLock r = p.extension == Extension::None ? use(v, p.part) : useMut(v, p.part);
    extend_arg(r, p);
    store(r, stackTy(p), dst.mem);
  }
  LockList held;
  Reg target = NoReg;
  if (callee != OpId::None) {
    if ((*f)[callee].opc == Opcode::ConstSymbol && !f->symbolOffset(callee) && !is_tail) {
      library = (*f)[callee].extra;
    } else {
      target = s.convention == CallConv::PreserveNone ? regs.preserve_none_callee : regs.callee;
      held.push(useIn(callee, 0, target));
    }
  }
  unsigned num_fp = 0;
  for (const ABIPart &p : argsOf(s)) {
    if (p.reg == NoReg)
      continue;
    num_fp += p.ty.is_fp;
    if (p.in_memory) {
      RegLock r = claim(p.reg);
      load(r, v128, valueAddress(args[p.value]).mem);
      held.push(std::move(r));
      continue;
    }
    RegLock r = useIn(args[p.value], p.part, p.reg);
    extend_arg(r, p);
    held.push(std::move(r));
    if (p.also_in != NoReg) {
      held.push(claim(p.also_in));
      move(p.also_in, p.reg);
    }
  }
  if (is_vararg && regs.num_fp_args != NoReg && s.convention != CallConv::MS) {
    held.push(claim(regs.num_fp_args));
    moveImm(regs.num_fp_args, num_fp);
  }
  consumeOperands(op);
  for (uint64_t regs = used; regs; regs &= regs - 1)
    if (Reg r = std::countr_zero(regs); owner[r] != no_owner)
      evict(r);
  if (failed())
    return;
  const bool is_notrack = target != NoReg && m.tracksBranches() && m.calls[(*f)[op].extra].no_cf_check;
  if (is_tail)
    return leave(target, is_notrack);
  has_calls = true;
  max_call_frame = std::max(max_call_frame, s.stack_size);
  if (pad != no_pad)
    event(CodeEvent::Invoke, pad);
  else if (may_throw)
    event(CodeEvent::Throw);
  // At the call itself, the registers are still right.
  if (logs_values) {
    history.events.push({offset() + 1, ValueEvent::Clobber, OpId::None, 0});
    if (pad != no_pad)
      history.events.push({offset() + 1, ValueEvent::Jump, OpId::None, padLabel(pad)});
  }
  call(target, library, is_notrack);
  // longjmp returns with a jump.
  if (isCall((*f)[op].opc) && m.calls[(*f)[op].extra].returns_twice)
    markJumpTarget();
  if (pad != no_pad)
    event(CodeEvent::InvokeEnd);
  for (RegLock &l : held.locks)
    l.reset();
  // Take all registers first, as def may not use them.
  RegLock results[4];
  std::span<const ABIPart> parts = resultsOf(s);
  for (unsigned i = 0; i != parts.size(); ++i)
    if (!parts[i].is_x87)
      results[i] = take(parts[i].reg);
  for (unsigned i = 0; i != parts.size(); ++i) {
    if (!parts[i].in_memory) {
      define(op, std::move(results[i]), false, parts[i].part);
      continue;
    }
    if (parts[i].is_x87)
      storeX87Result(op, parts[i]);
    else if (values[op].uses || values[op].is_global)
      store(results[i], parts[i].ty, frame(slotFor(op)).at(parts[i].part * parts[i].ty.size));
  }
}

void DirectCodeGen::callLibrary(std::string_view name, std::span<const OpId> args, OpId op, TypeId result) {
  arg_types.clear();
  for (OpId v : args)
    arg_types.push((*f)[v].type);
  uint32_t size = abi_parts.size();
  lowerCall(computeSignature(result, {}), args, OpId::None, librarySymbol(name), op, /*is_vararg=*/false,
            /*may_throw=*/false, no_pad, /*is_tail=*/false);
  abi_parts.shrink(size);
}

void DirectCodeGen::compileCall(OpId op) {
  const Op &def = (*f)[op];
  const CallInfo &call = m.calls[def.extra];
  OperandRange operands = f->operands(op);
  std::span<const OpId> args = operands.first(operands.size() - 1);
  OpId callee = operands.back();
  if (call.kind != Intrinsic::None && !isLibraryFunction(call.kind)) {
    // An intrinsic does not unwind.
    if (def.opc == Opcode::Invoke)
      return fail("invoke of an intrinsic");
    return compileIntrinsic(op, call, args);
  }
  const ABIInfo &abi = m.abis[call.abi];
  uint32_t size = abi_parts.size();
  Signature s;
  if (signatureOf(def.extra).is_known) {
    s = signatureOf(def.extra);
  } else {
    arg_types.clear();
    for (OpId v : args)
      arg_types.push((*f)[v].type);
    s = computeCallSignature(def.type, call);
    if (!abi.is_vararg)
      signatureOf(def.extra) = s;
  }
  // Nothing may be on the stack, and what it returns is where the caller returns it.
  if (call.must_tail &&
      (def.opc != Opcode::Call || (*f)[f->next(op)].opc != Opcode::Ret || s.stack_size ||
       abi.result != m.abis[info->abi].result ||
       (abi.convention != m.abis[info->abi].convention && m.abis[info->abi].convention != CallConv::PreserveNone)))
    return fail("tail call");
  uint32_t pad = def.opc == Opcode::Invoke ? padFor(f->succs(def.block)[1]) : no_pad;
  lowerCall(s, args, callee, 0, op, abi.is_vararg, call.may_unwind, pad, call.must_tail);
  if (abi.is_vararg)
    abi_parts.shrink(size);
  if (pad != no_pad && !failed())
    compileInvokeEdges(op, pad);
}

//===----------------------------------------------------------------------===//
// Exceptions
//===----------------------------------------------------------------------===//

// The number of the landing pad for invokes that unwind to `unwind`.
uint32_t DirectCodeGen::padFor(BlockId unwind) {
  if (!hasPhis(unwind) && pad_index[unwind] != no_pad)
    return pad_index[unwind];
  OpId lp = firstNonPhi(*f, unwind);
  const char *error = nullptr;
  uint32_t n = out->addLandingPad(*f, m, lp, error);
  if (error)
    fail(error);
  return pad_index[unwind] = n;
}

// If the landing pad has phis, their moves go in a stub that keeps the
// exception pointer and selector registers intact.
void DirectCodeGen::compileInvokeEdges(OpId op, uint32_t pad) {
  BlockId b = (*f)[op].block, normal = f->succs(b)[0], unwind = f->succs(b)[1];
  bool needs_stub = hasPhis(unwind);
  edge(b, normal);
  jumpTo(normal, /*force=*/needs_stub);
  if (!needs_stub)
    return;
  dropRegisters();
  event(CodeEvent::LandingPad, pad);
  valueEvent(ValueEvent::Label, padLabel(pad));
  markJumpTarget();
  RegLock pointer = take(regs.exception), selector = take(regs.selector);
  // The next block is not reached from here, so do not cache values for it.
  on_edge = true;
  edge(b, unwind);
  on_edge = false;
  jumpTo(unwind, /*force=*/true);
}

void DirectCodeGen::compileLandingPad(OpId op) {
  const ValueTy &ty = typeOf(op);
  if (ty.num_parts != 2 || ty.parts[0].is_fp || ty.parts[1].is_fp)
    return fail("landing pad type");
  // No invoke compiled so far may unwind to it, but a later one can.
  if (const BlockId b = (*f)[op].block; !hasPhis(b)) {
    event(CodeEvent::LandingPad, padFor(b)), valueEvent(ValueEvent::Label, padLabel(padFor(b)));
    markJumpTarget();
  }
  RegLock pointer = take(regs.exception), selector = take(regs.selector);
  define(op, std::move(pointer), false, 0);
  define(op, std::move(selector), false, 1);
}

void DirectCodeGen::compileResume(OpId op) {
  RegLock r = useIn(f->operand(op, 0), 0, regs.resumed);
  has_calls = true;
  event(CodeEvent::Throw);
  call(NoReg, librarySymbol("_Unwind_Resume"));
}

//===----------------------------------------------------------------------===//
// First walk
//===----------------------------------------------------------------------===//

bool DirectCodeGen::isDead(OpId op) const {
  const Op &def = (*f)[op];
  return !f->hasUses(op) && m.types[def.type].kind != TypeKind::Void && isRemovable(m, def);
}

// The order of the function without unreachable blocks, except that a block is
// followed by a successor whose only predecessor it is: the target of a branch
// or the normal destination of an invoke, or for a conditional branch, if the
// next block is not a successor, one that does not end in unreachable.
void DirectCodeGen::computeOrder() {
  OwnedVec<bool, BlockId> unplaced;
  unplaced.assign(f->numBlocks(), false);
  OwnedVec<BlockId> worklist;
  worklist.push(BlockId(0));
  unplaced[BlockId(0)] = true;
  while (!worklist.empty())
    for (BlockId s : f->succs(worklist.pop()))
      if (!unplaced[s]) {
        unplaced[s] = true;
        worklist.push(s);
      }
  auto can_follow = [&](BlockId b) { return unplaced[b] && f->numPreds(b) == 1; };
  order.clear();
  chain.assign(f->numBlocks(), BlockId::None);
  uint32_t it = 0;
  for (BlockId b = BlockId(0); b != BlockId::None;) {
    unplaced[b] = false;
    order.push(b);
    if (chain[b] == BlockId::None)
      chain[b] = b;
    while (it != f->numBlocks() && !unplaced[BlockId(it)])
      ++it;
    BlockId next = it != f->numBlocks() ? BlockId(it) : BlockId::None;
    BlockRange succs = f->succs(b);
    Opcode opc = (*f)[f->last(b)].opc;
    if (opc == Opcode::Br || opc == Opcode::Invoke) {
      if (can_follow(succs[0])) {
        next = succs[0];
        if (opc == Opcode::Br)
          chain[next] = chain[b];
      }
    } else if (opc == Opcode::CondBr && succs[0] != next && succs[1] != next) {
      for (BlockId s : succs)
        if (can_follow(s) && (*f)[f->last(s)].opc != Opcode::Unreachable) {
          next = s;
          break;
        }
    }
    b = next;
  }
}

std::optional<bool> DirectCodeGen::nullTest(OpId op) const {
  OpId a = f->operand(op, 0), b = f->operand(op, 1);
  if ((*f)[a].opc == Opcode::ConstNull)
    std::swap(a, b);
  const Pred p = getPred((*f)[op]);
  if ((*f)[op].opc != Opcode::ICmp || (p != Pred::EQ && p != Pred::NE) || (*f)[b].opc != Opcode::ConstNull ||
      (*f)[a].opc != Opcode::ConstSymbol || f->symbolOffset(a) || !m.symbols[(*f)[a].extra].is_non_null)
    return {};
  return p == Pred::NE;
}

// Whether compare `op` is emitted where its only user needs the flags.
bool DirectCodeGen::defersCompare(OpId op) {
  if (!f->hasOneUse(op) || nullTest(op))
    return false;
  UseRef u = *f->uses(op);
  const Op &user = (*f)[u.user];
  return user.block == (*f)[op].block && (user.opc == Opcode::CondBr || (user.opc == Opcode::Select && !u.n));
}

// Whether each user computes the address, usually as its memory operand.
bool DirectCodeGen::defersGEP(OpId op) {
  const Op &def = (*f)[op];
  OpId base = f->operand(op, 0), index = f->operand(op, 1);
  auto is_near = [&](OpId gep) {
    int64_t disp = f->constBits(f->operand(gep, 1)) * (*f)[gep].extra;
    return disp > -(1 << 30) && disp < 1 << 30;
  };
  if ((*f)[index].opc == Opcode::ConstInt) {
    if (!is_near(op))
      return false;
    // The address of a frame object or global is available everywhere.
    for (OpId p = base;; p = f->operand(p, 0)) {
      if (isDeferred(p, Value::FrameObject))
        return true;
      if ((*f)[p].opc == Opcode::ConstSymbol)
        return m.symbols[(*f)[p].extra].is_dso_local;
      if (!isDeferred(p, Value::Address) || (*f)[f->operand(p, 1)].opc != Opcode::ConstInt)
        break;
    }
    for (UseRef u : f->uses(op))
      if ((*f)[u.user].opc == Opcode::Phi || (*f)[u.user].block != def.block)
        return false;
    return true;
  }
  if (!std::has_single_bit(def.extra) || def.extra > 8 || isConstant((*f)[index].opc))
    return false;
  // The only use must end in the address of a load or store, perhaps after an
  // offset is added.
  for (OpId p = op;;) {
    if (!f->hasOneUse(p))
      return false;
    UseRef u = *f->uses(p);
    const Op &user = (*f)[u.user];
    if (user.block != def.block)
      return false;
    if (user.opc == Opcode::GEP && !u.n && (*f)[f->operand(u.user, 1)].opc == Opcode::ConstInt && is_near(u.user)) {
      p = u.user;
      continue;
    }
    return (user.opc == Opcode::Load && typeOf(user.type).isScalar()) ||
           (user.opc == Opcode::Store && u.n == 1 && typeOf(f->operand(u.user, 0)).isScalar());
  }
}

// Lets the operands of a call or return prefer the registers that it needs.
void DirectCodeGen::hintOperands(OpId op) {
  const Op &def = (*f)[op];
  if (def.opc == Opcode::Ret) {
    if (def.numOperands() && sig.num_results && !isConstant((*f)[f->operand(op, 0)].opc))
      values[f->operand(op, 0)].hint = resultsOf(sig)[0].reg;
    return;
  }
  const CallInfo &call = m.calls[def.extra];
  const ABIInfo &abi = m.abis[call.abi];
  for (uint32_t i = 0; i != abi.num_params; ++i)
    if (const ParamInfo &param = m.params[abi.first_param + i]; param.is_byval)
      stack_align = std::max(stack_align, 1u << param.align);
  if ((call.kind != Intrinsic::None && !isLibraryFunction(call.kind)) || abi.is_vararg)
    return;
  if (!signatureOf(def.extra).is_known) {
    arg_types.clear();
    for (OpId v : f->operands(op).first(def.numOperands() - 1))
      arg_types.push((*f)[v].type);
    signatureOf(def.extra) = computeSignature(def.type, abi);
  }
  for (const ABIPart &p : argsOf(signatureOf(def.extra)))
    if (OpId v = f->operand(op, p.value); !p.part && !isConstant((*f)[v].opc))
      values[v].hint = p.reg;
}

// Gives alloca `op` a place in the frame, unless its size is only known at run
// time or its alignment is larger than that of the stack.
bool DirectCodeGen::allocateObject(OpId op) {
  const Op &def = (*f)[op];
  uint64_t size = m.types[TypeId(def.extra)].size, align = uint64_t(1) << (def.flags & AlignMask);
  if (def.numOperands()) {
    OpId count = f->operand(op, 0);
    if ((*f)[count].opc != Opcode::ConstInt || f->constBits(count) > 1u << 28)
      return false;
    size *= f->constBits(count);
  }
  if (align > m.stack_align)
    return false;
  if (size > 1u << 28) {
    fail("alloca size");
    return false;
  }
  values[op].kind = Value::FrameObject;
  values[op].slot = allocFrame(std::max<uint64_t>(size, 1), align);
  return true;
}

// Blocks are laid out in an order in which a use can come before the
// definition, so nothing that a use relies on may be decided in the second walk.
void DirectCodeGen::analyze() {
  auto count_use = [&](OpId v, BlockId b) {
    const Op &def = (*f)[v];
    if (isConstant(def.opc))
      return;
    Value &value = values[v];
    if (value.uses != max_uses)
      ++value.uses;
    if (chain[b] != chain[def.opc == Opcode::Arg ? BlockId(0) : def.block]) {
      value.is_global = true;
      value.stored = 3;
    }
  };
  for (const ABIPart &p : argsOf(sig)) {
    OpId a = OpId(p.value);
    if (p.is_byval)
      values[a].kind = Value::FrameObject;
    else if (p.in_memory)
      values[a].kind = Value::Memory;
  }
  const ABIInfo &abi = m.abis[info->abi];
  for (uint32_t i = 0; i != abi.num_params; ++i)
    if (m.params[abi.first_param + i].is_sret && regs.sret_result != NoReg)
      sret_arg = OpId(i);
  // The entry block comes first, so allocas are known before any GEP.
  for (OpId op : f->ops(BlockId(0)))
    if ((*f)[op].opc == Opcode::Alloca)
      allocateObject(op);

  for (BlockId b : order)
    for (OpId op : f->ops(b)) {
      if (isDead(op))
        continue;
      const Op &def = (*f)[op];
      Value &value = values[op];
      if (typeOf(def.type).in_memory)
        value.kind = Value::Memory;
      if (def.opc == Opcode::Phi) {
        value.is_global = true;
        value.stored = 3;
        for (uint32_t i = 0; i != def.numOperands(); ++i)
          count_use(f->operand(op, i), f->preds(b)[i]);
        continue;
      }
      for (OpId v : f->operands(op))
        count_use(v, b);
      switch (def.opc) {
      case Opcode::Ret:
        if (sret_arg != OpId::None)
          count_use(sret_arg, b);
        [[fallthrough]];
      case Opcode::Call:
      case Opcode::Invoke:
        hintOperands(op);
        break;
      case Opcode::Alloca:
        if (value.kind == Value::Normal) {
          has_dynamic_stack = true;
          value.is_global = true;
          value.stored = 3;
        }
        break;
      case Opcode::ICmp:
      case Opcode::FCmp:
        if (m.types[def.type].kind == TypeKind::Int && defersCompare(op))
          value.kind = Value::Compare;
        break;
      case Opcode::Load:
        // The load must not move past another op.
        if (!(def.flags & Volatile) && f->hasOneUse(op) && (*f->uses(op)).user == f->next(op) &&
            foldsLoad(f->next(op), op))
          value.kind = Value::Load;
        break;
      case Opcode::GEP:
        if (defersGEP(op))
          value.kind = Value::Address;
        break;
      default:
        break;
      }
    }
}

//===----------------------------------------------------------------------===//
// Second walk
//===----------------------------------------------------------------------===//

void DirectCodeGen::assignArguments() {
  // The return address and the saved rbp are in between.
  auto incoming = [](const ABIPart &p) { return int32_t(p.stack_offset + 16); };
  for (const ABIPart &p : argsOf(sig)) {
    Value &value = values[OpId(p.value)];
    if (p.is_byval || (p.in_memory && p.reg == NoReg))
      value.slot = incoming(p);
    else if (value.uses && p.reg != NoReg)
      used |= bit(p.reg);
    if (!p.is_byval)
      p.reg != NoReg ? holds(ValueEvent::Register, p.reg, OpId(p.value))
                     : holds(ValueEvent::Frame, incoming(p), OpId(p.value));
  }
  for (const ABIPart &p : argsOf(sig)) {
    OpId a = OpId(p.value);
    Value &value = values[a];
    if (p.is_byval || !value.uses)
      continue;
    if (p.in_memory) {
      if (p.reg != NoReg) {
        RegLock r(*this, p.reg);
        store(r, v128, frame(slotFor(a)).mem);
      }
      continue;
    }
    // A slot has 8 bytes, but there may be another argument in them.
    if (p.reg == NoReg && typeOf(a).num_parts == 1 && !p.is_packed) {
      value.slot = incoming(p);
      value.stored = 1;
      continue;
    }
    if (p.ty.is_fp && m.no_sse)
      return fail("-mno-sse with floating-point or vector values");
    RegLock r = p.reg == NoReg ? alloc(p.ty.is_fp) : RegLock(*this, p.reg);
    if (p.reg == NoReg)
      load(r, stackTy(p), frame(incoming(p)).mem);
    define(a, std::move(r), false, p.part);
  }
}

void DirectCodeGen::compileBlock(BlockId b) {
  block_offsets[b] = offset();
  valueEvent(ValueEvent::Label, blockLabel(b));
  if (logs_values)
    for (OpId phi : f->phis(b))
      if (values[phi].slot != no_slot)
        holds(ValueEvent::Frame, values[phi].slot, phi);
  logRecords(f->recordsAt(b));
  for (OpId op : f->ops(b)) {
    const Op &def = (*f)[op];
    Value::KindTy kind = values[op].kind;
    if (def.opc == Opcode::Phi)
      continue;
    if ((kind != Value::Normal && kind != Value::Memory) || isDead(op)) {
      logRecords(f->recordsAfter(op));
      continue;
    }
    if (uint32_t loc = f->attachments[op].loc; loc != last_loc) {
      event(CodeEvent::Loc, loc);
      last_loc = loc;
    }
    operands_consumed = false;
    compileOp(op);
    if (failed())
      return;
    if (!operands_consumed && !isTerminator(def.opc))
      consumeOperands(op);
    logRecords(f->recordsAfter(op));
  }
  if (f->succs(b).empty())
    valueEvent(ValueEvent::End);
  if (next_block != BlockId::None && chain[next_block] == chain[b])
    return;
  // Phis have used the others on the edges.
  for (OpId v : block_spills)
    if (values[v].uses)
      free_slots.push(values[v].slot);
  block_spills.clear();
  // Only a block that this one is the only way into can rely on registers, and
  // values that are used only here are dead.
  if (next_block == BlockId::None || f->numPreds(next_block) != 1 || f->preds(next_block)[0] != b || isPad(next_block))
    return dropRegisters();
  for (uint64_t regs = used; regs; regs &= regs - 1)
    if (Reg r = std::countr_zero(regs); owner[r] != no_owner && !values[OpId(owner[r] / 2)].is_global)
      detach(r);
}

void DirectCodeGen::compileRet(OpId op) {
  if (OpId call = f->prev(op);
      call != OpId::None && (*f)[call].opc == Opcode::Call && m.calls[(*f)[call].extra].must_tail)
    return;
  RegLock held[4];
  if ((*f)[op].numOperands()) {
    OpId v = f->operand(op, 0);
    unsigned n = 0;
    const std::span<const ABIPart> parts = resultsOf(sig);
    loadX87Results(v);
    for (const ABIPart &p : parts) {
      if (p.is_x87)
        continue;
      if (p.in_memory) {
        held[n] = claim(p.reg);
        load(held[n++], p.ty, valueAddress(v).at(p.part * p.ty.size));
        continue;
      }
      RegLock r = useIn(v, p.part, p.reg);
      if (p.extension == Extension::Zero)
        zext(r, p.ty);
      else if (p.extension == Extension::Sign)
        sext(r, p.ty);
      held[n++] = std::move(r);
    }
  } else if (sret_arg != OpId::None) {
    held[0] = useIn(sret_arg, 0, regs.sret_result);
  }
  leave();
}

//===----------------------------------------------------------------------===//
// Frame
//===----------------------------------------------------------------------===//

// Gives values that are used in several blocks the same slot if no block has
// both. A value is in its block and in those that it is live into; the slot of
// a phi is written on the edges.
void DirectCodeGen::shareSlots() {
  // With fewer values, the frame is small enough.
  constexpr uint32_t min_values = 64;
  // Values that are live in more blocks have few to share with.
  constexpr uint32_t max_visits = 128;
  uint32_t num_values = 0;
  for (BlockId b : order)
    for (OpId op : f->ops(b)) {
      num_values += values[op].is_global;
      returns_twice |= isCall((*f)[op].opc) && m.calls[(*f)[op].extra].returns_twice;
    }
  if (returns_twice || num_values < min_values)
    return;
  shares_slots = true;

  struct Set {
    uint64_t words[4];
  };
  // The members of slots that values in the block have.
  OwnedVec<Set, BlockId> taken;
  taken.assign(f->numBlocks(), {});
  OwnedVec<int32_t> slots;
  // The last value that was seen in the block.
  OwnedVec<OpId, BlockId> visited;
  visited.assign(f->numBlocks(), OpId::None);
  OwnedVec<BlockId> blocks;
  for (BlockId b : order)
    for (OpId v : f->ops(b)) {
      Value &value = values[v];
      if (!value.is_global || value.kind != Value::Normal || !value.uses || (*f)[v].opc == Opcode::Alloca ||
          typeOf(v).num_parts != 1)
        continue;
      uint32_t num_visits = 0;
      auto visit = [&](BlockId b) {
        ++num_visits;
        if (visited[b] != v)
          visited[b] = v, blocks.push(b);
      };
      blocks.clear();
      visit(b);
      uint32_t i = 1;
      for (UseRef u : f->uses(v)) {
        const BlockId user = (*f)[u.user].block;
        visit((*f)[u.user].opc == Opcode::Phi ? f->preds(user)[u.n] : user);
        for (; i != blocks.size() && num_visits < max_visits; ++i)
          for (BlockId p : f->preds(blocks[i]))
            visit(p);
        if (num_visits >= max_visits)
          break;
      }
      if (num_visits >= max_visits)
        continue;
      for (uint32_t w = 0; w != std::size(Set().words); ++w) {
        uint64_t others = 0;
        for (BlockId b : blocks)
          others |= taken[b].words[w];
        if (!~others)
          continue;
        const uint32_t bit = std::countr_one(others), slot = 64 * w + bit;
        if (slot == slots.size())
          slots.push(allocFrame(8, 8));
        value.slot = slots[slot];
        for (BlockId b : blocks)
          taken[b].words[w] |= uint64_t(1) << bit;
        break;
      }
    }
}

void DirectCodeGen::logRecords(uint32_t list) {
  if (logs_values)
    f->forEachRecord(list, [&](const DebugRecord &r) { valueEvent(ValueEvent::Record, &r - f->allRecords().data()); });
}

void DirectCodeGen::findPlaces() {
  auto frame_address = [&](OpId v) -> std::optional<int64_t> {
    int64_t offset = 0;
    for (; isDeferred(v, Value::Address) && (*f)[f->operand(v, 1)].opc == Opcode::ConstInt; v = f->operand(v, 0))
      offset += f->constBits(f->operand(v, 1)) * (*f)[v].extra;
    if (isDeferred(v, Value::FrameObject))
      return values[v].slot + offset;
    return {};
  };
  findVariablePlaces(*f, m, history, buffer.offset(), frame_address, *out);
}

std::string DirectCodeGen::compile(const Func &func, uint32_t i, FunctionCode &code) {
  f = &func;
  info = &m.functions[i];
  out = &code;
  code.clear();
  events = &code.events;
  failure.clear();
  used = clean = zero_extended = 0;
  std::fill(std::begin(locks), std::end(locks), 0);
  std::fill(std::begin(owner), std::end(owner), no_owner);
  values.assign(f->numOps(), {});
  branches.clear();
  sret_arg = OpId::None;
  frame_size = max_call_frame = last_loc = 0;
  stack_align = m.stack_align;
  alloca_sums.clear();
  has_dynamic_stack = has_calls = on_edge = shares_slots = returns_twice = false;
  copy_slots.clear();
  last_edge = {};
  free_slots.clear();
  block_spills.clear();
  history.clear();
  logs_values = needsValueEvents(func);
  block_offsets.assign(f->numBlocks(), 0);
  pad_index.assign(f->numBlocks(), no_pad);

  // The place is above all variables: a garbage collector that scans the stack from a local variable on finds the
  // registers of the callers.
  saves_registers = (m.uses_preserve_none || !m.assembly.empty()) &&
                    m.abis[info->abi].convention != CallConv::PreserveNone && clobbersCalleeSaved();
  if (saves_registers)
    allocFrame(8 * regs.callee_saved.size(), 8);
  arg_types.clear();
  for (uint32_t a = 0; a != f->num_args; ++a)
    arg_types.push((*f)[OpId(a)].type);
  uint32_t size = abi_parts.size();
  sig = computeSignature(info->result, m.abis[info->abi]);
  if (info->unsupported)
    sig.unsupported = info->unsupported;
  if (sig.unsupported)
    return std::string("function ") + sig.unsupported;

  std::swap(buffer.code, code.bytes);
  std::swap(buffer.fixups, code.fixups);
  std::swap(buffer.extras, code.extras);
  computeOrder();
  analyze();
  shareSlots();
  if (!failed()) {
    next_block = order[0];
    prologue();
    for (unsigned i = 0; saves_registers && i != regs.callee_saved.size(); ++i) {
      const Reg r = regs.callee_saved[i];
      store(r, isFP(r) ? f64 : i64, frame(-8 * int(i + 1)).mem);
      event(CodeEvent::Offset, -16 - 8 * int(i + 1), dwarfNumber(r, m.target.isAArch64()));
    }
    if (sig.convention == CallConv::MS)
      ms_save = allocFrame(16 * regs.ms_callee_saved.size(), 16);
    forEachKeptByMS([&](Reg r, PartTy ty, const Mem &slot) { store(r, ty, slot); });
    assignArguments();
  }
  for (uint32_t j = 0; j != order.size() && !failed(); ++j) {
    next_block = j + 1 != order.size() ? order[j + 1] : BlockId::None;
    compileBlock(order[j]);
  }
  if (!failed())
    finish();
  if (!failed() && f->hasRecords())
    findPlaces();
  std::swap(buffer.code, code.bytes);
  std::swap(buffer.fixups, code.fixups);
  std::swap(buffer.extras, code.extras);
  // Those of variadic calls are gone, those of others are in the cache.
  if (abi_parts.size() == size + sig.num_args + sig.num_results)
    abi_parts.shrink(size);
  return failure;
}

//===----------------------------------------------------------------------===//
// Integer and floating-point operations
//===----------------------------------------------------------------------===//

void DirectCodeGen::compileCast(OpId op) {
  const Op &def = (*f)[op];
  OpId src = f->operand(op, 0);
  const ValueTy from_ty = typeOf(src), to_ty = typeOf(op);
  if (def.opc == Opcode::BitCast) {
    if (from_ty.isScalar() && to_ty.isScalar()) {
      if (from_ty.parts[0].is_fp == to_ty.parts[0].is_fp)
        return define(op, useMut(src, 0, hint(op)));
      RegLock r = alloc(to_ty.parts[0].is_fp, hint(op));
      move(r, use(src));
      return define(op, std::move(r));
    }
    if (from_ty.in_memory)
      return loadValue(op, valueAddress(src));
    Addr a = frame(allocFrame(std::max(from_ty.size, 16u), 16));
    storeValue(src, a);
    return loadValue(op, a);
  }
  bool is_fp_cast = def.opc >= Opcode::FPToUI && def.opc <= Opcode::FPExt;
  if (isWide(src) || isWide(op)) {
    if (from_ty.in_memory || to_ty.in_memory)
      return failType("cast of a", isWide(src) ? (*f)[src].type : def.type);
    if (is_fp_cast) {
      const OpId args[] = {src};
      PartTy fp = isWide(src) ? to_ty.parts[0] : from_ty.parts[0];
      bool is_double = fp.size == 8;
      return callLibrary(def.opc == Opcode::SIToFP   ? is_double ? "__floattidf" : "__floattisf"
                         : def.opc == Opcode::UIToFP ? is_double ? "__floatuntidf" : "__floatuntisf"
                         : def.opc == Opcode::FPToSI ? is_double ? "__fixdfti" : "__fixsfti"
                         : is_double                 ? "__fixunsdfti"
                                                     : "__fixunssfti",
                         args, op, def.type);
    }
    if (isWide(src))
      return def.opc == Opcode::Trunc && !isWide(op) ? define(op, useMut(src, 0, hint(op)))
                                                     : failType("cast of a", (*f)[src].type);
    bool is_signed = def.opc == Opcode::SExt;
    RegLock lo = useExt(src, from_ty.parts[0], is_signed, hint(op)), hi = allocGP();
    if (is_signed) {
      fillSign(hi, lo);
    } else {
      moveImm(hi, 0);
    }
    define(op, std::move(lo), false, 0);
    return define(op, std::move(hi), false, 1);
  }
  PartTy from = scalarTy(src), to = scalarTy(op);
  if (failed())
    return;
  if (is_fp_cast)
    return compileFPCast(op, from, to);
  switch (def.opc) {
  case Opcode::Trunc:
    return define(op, useMut(src, 0, hint(op)));
  case Opcode::PtrToInt:
  case Opcode::PtrToAddr:
  case Opcode::IntToPtr:
    if (to.bits <= from.bits)
      return define(op, useMut(src, 0, hint(op)));
    [[fallthrough]];
  case Opcode::ZExt:
    return define(op, useExt(src, from, /*is_signed=*/false, hint(op)), /*is_zext=*/true);
  case Opcode::SExt:
    return define(op, useExt(src, from, /*is_signed=*/true, hint(op)));
  default:
    return fail("cast");
  }
}

void DirectCodeGen::compileSelect(OpId op) {
  OpId cond = f->operand(op, 0), t = f->operand(op, 1), other = f->operand(op, 2);
  const ValueTy ty = typeOf(op);
  if (m.types[(*f)[cond].type].kind != TypeKind::Int)
    return fail("select condition");
  if (ty.isScalar())
    return compileScalarSelect(op);
  // Both ways write to the slot.
  Addr slot = frame(ty.in_memory ? slotFor(op) : allocFrame(16, 16));
  storeValue(t, slot);
  reserveForEdges();
  Cond c = condition(cond);
  if (failed())
    return;
  on_edge = true;
  uint32_t first = jumpIf(c, BlockId::None), last = branches.size();
  storeValue(other, slot);
  bindBranches(first, last);
  on_edge = false;
  return ty.in_memory ? void() : loadValue(op, slot);
}

void DirectCodeGen::compileFreeze(OpId op) {
  OpId v = f->operand(op, 0);
  const ValueTy ty = typeOf(op);
  if (ty.in_memory)
    return copyMemory(frame(slotFor(op)), valueAddress(v), ty.size);
  for (unsigned p = 0; p != ty.num_parts; ++p)
    define(op, useMut(v, p), false, p);
}

//===----------------------------------------------------------------------===//
// Aggregates and memory
//===----------------------------------------------------------------------===//

// The type and offset of the member of `t` that `path` leads to.
std::pair<TypeId, uint64_t> DirectCodeGen::memberAt(TypeId t, std::span<const uint32_t> path) {
  uint64_t offset = 0;
  for (uint32_t n : path) {
    const TypeInfo &type = m.types[t];
    if (type.kind == TypeKind::Struct) {
      Field field = m.fields[type.first_field + n];
      offset += field.offset;
      t = field.type;
    } else if (type.kind == TypeKind::Array) {
      t = type.element;
      offset += n * m.types[t].size;
    } else {
      failType("member of a", t);
      break;
    }
  }
  return {t, offset};
}

void DirectCodeGen::compileExtractValue(OpId op) {
  OpId agg = f->operand(op, 0);
  const ValueTy ty = typeOf(op), from = typeOf(agg);
  auto [type, offset] = memberAt((*f)[agg].type, f->words(op));
  if (failed())
    return;
  if (from.in_memory)
    return loadValue(op, valueAddress(agg), offset);
  unsigned first = 0;
  while (first != from.num_parts && from.offsets[first] != offset)
    ++first;
  if (ty.in_memory || first + ty.num_parts > from.num_parts)
    return fail("extractvalue");
  for (unsigned p = 0; p != ty.num_parts; ++p) {
    // Take over the register if no other user needs this part.
    if (Reg r = isNormal(agg) ? values[agg].reg[first + p] : Reg(NoReg);
        r != NoReg && !values[agg].is_global && !locks[r] && ty.num_parts == 1) {
      bool is_shared = false;
      for (UseRef u : f->uses(agg))
        is_shared |= u.user != op &&
                     ((*f)[u.user].opc != Opcode::ExtractValue || std::ranges::equal(f->words(u.user), f->words(op)));
      if (!is_shared) {
        RegLock l(*this, r);
        detach(r);
        define(op, std::move(l));
        continue;
      }
    }
    define(op, useMut(agg, first + p, p ? Reg(NoReg) : hint(op)), false, p);
  }
}

// In memory, as the index may be variable.
void DirectCodeGen::compileVectorElement(OpId op) {
  const bool is_insert = (*f)[op].opc == Opcode::InsertElement;
  const OpId vector = f->operand(op, 0), index = f->operand(op, is_insert ? 2 : 1);
  const OpId element = is_insert ? f->operand(op, 1) : op;
  const ValueTy ty = typeOf(vector), element_ty = typeOf(element);
  // Elements that are not bytes have no address.
  if (!element_ty.isScalar() || !element_ty.parts[0].hasExactSize())
    return fail("element type");
  const unsigned size = element_ty.size, log2_count = std::bit_width(ty.size / size) - 1;
  Addr slot = frame(is_insert && ty.in_memory ? slotFor(op) : allocFrame(alignTo(std::max(ty.size, 8u), 16), 16));
  if (is_insert || !ty.in_memory)
    storeValue(vector, slot);
  else
    slot = valueAddress(vector);
  Addr a;
  if ((*f)[index].opc == Opcode::ConstInt) {
    a.mem = slot.mem;
    a.mem.disp += (f->constBits(index) & ((1u << log2_count) - 1)) * size;
  } else {
    RegLock x = allocGP(), base = allocGP();
    // One that is out of range must not write elsewhere.
    extend(x, use(index), PartTy{4, uint8_t(log2_count), false}, /*is_signed=*/false);
    lea(base, slot.mem);
    addScaled(base, base, x, size);
    a = Addr::reg(std::move(base));
  }
  if (!is_insert)
    return loadValue(op, a);
  storeValue(element, a);
  if (!ty.in_memory)
    loadValue(op, slot);
}

void DirectCodeGen::compileInsertValue(OpId op) {
  OpId agg = f->operand(op, 0), v = f->operand(op, 1);
  const ValueTy ty = typeOf(op), member = typeOf(v);
  auto [type, offset] = memberAt((*f)[op].type, f->words(op));
  if (failed())
    return;
  if (ty.in_memory) {
    Opcode opc = (*f)[agg].opc;
    Addr slot = frame(slotFor(op));
    if (opc != Opcode::ConstPoison)
      copyMemory(slot, valueAddress(agg), ty.size);
    return storeValue(v, slot, offset);
  }
  unsigned first = 0;
  while (first != ty.num_parts && ty.offsets[first] != offset)
    ++first;
  if (member.in_memory || first + member.num_parts > ty.num_parts)
    return fail("insertvalue");
  RegLock parts[2];
  for (unsigned p = 0; p != ty.num_parts; ++p)
    parts[p] = p >= first && p < first + member.num_parts ? useMut(v, p - first) : useMut(agg, p);
  for (unsigned p = 0; p != ty.num_parts; ++p)
    define(op, std::move(parts[p]), false, p);
}

void DirectCodeGen::compileStore(OpId v, const Addr &a, bool is_volatile) {
  const Op &def = (*f)[v];
  if (!is_volatile && def.opc == Opcode::ConstPoison)
    return;
  const ValueTy &ty = typeOf(v);
  if (def.opc == Opcode::ConstInt && ty.isScalar() &&
      storeImm(ty.size == 8 ? int64_t(f->constBits(v)) : f->constBits(v), ty.parts[0], a.mem))
    return;
  if (def.opc == Opcode::ConstNull && ty.isScalar() && !ty.parts[0].is_fp && storeImm(0, i64, a.mem))
    return;
  storeValue(v, a);
}

void DirectCodeGen::compileGEP(OpId op) {
  const Op &def = (*f)[op];
  OpId base = f->operand(op, 0), index = f->operand(op, 1);
  if ((*f)[index].opc == Opcode::ConstInt) {
    int64_t disp = f->constBits(index) * def.extra;
    RegLock r = useMut(base, 0, hint(op));
    if (disp)
      addImm(r, r, disp);
    return define(op, std::move(r));
  }
  bool is_scale = std::has_single_bit(def.extra) && def.extra <= 8;
  RegLock x = is_scale ? use(index) : useMut(index);
  RegLock b = use(base);
  RegLock r = allocGP(hint(op));
  addScaled(r, b, x, def.extra);
  define(op, std::move(r));
}

//===----------------------------------------------------------------------===//
// Intrinsics
//===----------------------------------------------------------------------===//

void DirectCodeGen::callMath(const char *name, std::span<const OpId> args, OpId op) {
  // Named after the type of the first argument.
  const ValueTy &ty = typeOf(args[0]);
  std::string_view function = mathFunction(name, ty.is_x87 ? 'l' : scalarTy(args[0]).size == 4 ? 'f' : 0);
  if (failed())
    return;
  if (function.empty())
    return fail("library function");
  callLibrary(function, args, op, (*f)[op].type);
}

void DirectCodeGen::compileIntrinsic(OpId op, const CallInfo &call, std::span<const OpId> args) {
  const TypeId type = (*f)[op].type;
  switch (call.kind) {
  case Intrinsic::LifetimeStart:
  case Intrinsic::LifetimeEnd:
  case Intrinsic::DoNothing:
  case Intrinsic::Assume:
  case Intrinsic::NoAliasScopeDecl:
  case Intrinsic::InvariantEnd:
  case Intrinsic::VaEnd:
    return;
  case Intrinsic::InvariantStart:
    return define(op, allocGP());
  case Intrinsic::Memcpy:
  case Intrinsic::Memmove:
  case Intrinsic::Memset: {
    bool is_const = (*f)[args[2]].opc == Opcode::ConstInt;
    uint64_t size = is_const ? f->constBits(args[2]) : ~0ull;
    if (call.kind == Intrinsic::Memcpy && size <= 64)
      return copyMemory(address(args[0]), address(args[1]), size);
    if (call.kind == Intrinsic::Memset && size <= 64 && (*f)[args[1]].opc == Opcode::ConstInt)
      return fillMemory(address(args[0]), f->constBits(args[1]), size);
    if (typeOf(args[2]).parts[0].bits != 64)
      return fail("memory intrinsic length type");
    return callLibrary(call.kind == Intrinsic::Memset    ? "memset"
                       : call.kind == Intrinsic::Memmove ? "memmove"
                                                         : "memcpy",
                       args.first(3), op, type);
  }
  case Intrinsic::Expect:
  case Intrinsic::ExpectWithProbability:
  case Intrinsic::LaunderInvariantGroup:
    scalarTy(op);
    return failed() ? void() : define(op, useMut(args[0], 0, hint(op)));
  case Intrinsic::IsConstant: {
    RegLock r = allocGP(hint(op));
    Opcode opc = (*f)[args[0]].opc;
    moveImm(r, opc == Opcode::ConstInt || opc == Opcode::ConstFP || opc == Opcode::ConstNull);
    return define(op, std::move(r), true);
  }
  case Intrinsic::TypeIdFor: {
    RegLock r = allocGP(hint(op));
    const char *error = nullptr;
    moveImm(r, out->catchType(*f, args[0], error));
    if (error)
      return fail(error);
    return define(op, std::move(r), true);
  }
  case Intrinsic::StackSave: {
    RegLock r = allocGP(hint(op));
    move(r, regs.stack);
    return define(op, std::move(r));
  }
  case Intrinsic::StackRestore:
    return move(regs.stack, use(args[0]));
  case Intrinsic::ReturnAddress:
  case Intrinsic::FrameAddress: {
    if ((*f)[args[0]].opc != Opcode::ConstInt || f->constBits(args[0]) > 0xffff)
      return fail("frame depth");
    // Every frame has the address of the one above it.
    RegLock r = allocGP(hint(op));
    Reg frame = regs.frame;
    for (uint64_t i = f->constBits(args[0]); i--; frame = r)
      load(r, i64, Mem{.base = frame});
    if (call.kind == Intrinsic::ReturnAddress)
      load(r, i64, Mem{.base = frame, .disp = 8});
    else
      move(r, frame);
    return define(op, std::move(r));
  }
#define INTRINSIC(Name, LLVMName)
#define MATH(Name, LLVMName, Function)                                                                                 \
  case Intrinsic::Name:                                                                                                \
    return callMath(Function, args, op);
#include "IR/Intrinsics.def"
  default:
    return fail("intrinsic");
  }
}

void DirectCodeGen::compileOp(OpId op) {
  const Op &def = (*f)[op];
  if (isBinary(def.opc))
    return compileBinary(op);
  if (isCast(def.opc))
    return compileCast(op);
  switch (def.opc) {
  case Opcode::FNeg:
    return compileFNeg(op);
  case Opcode::ICmp:
  case Opcode::FCmp: {
    if (m.types[def.type].kind != TypeKind::Int)
      return failType("compare giving a", def.type);
    RegLock r = allocGP(hint(op));
    if (const std::optional<bool> known = nullTest(op)) {
      moveImm(r, *known);
      return define(op, std::move(r), true);
    }
    bool is_zext = setCC(r, compare(op));
    return define(op, std::move(r), is_zext);
  }
  case Opcode::Select:
    return compileSelect(op);
  case Opcode::Freeze:
    return compileFreeze(op);
  case Opcode::GEP:
    return compileGEP(op);
  case Opcode::ExtractValue:
    return compileExtractValue(op);
  case Opcode::InsertValue:
    return compileInsertValue(op);
  case Opcode::InsertElement:
  case Opcode::ExtractElement:
    return compileVectorElement(op);
  case Opcode::Alloca:
    return compileDynamicAlloca(op);
  case Opcode::Load:
    return loadValue(op, address(f->operand(op, 0)));
  case Opcode::Store:
    return compileStore(f->operand(op, 0), address(f->operand(op, 1)), def.flags & Volatile);
  case Opcode::Call:
  case Opcode::Invoke:
    return compileCall(op);
  case Opcode::LandingPad:
    return compileLandingPad(op);
  case Opcode::Ret:
    return compileRet(op);
  case Opcode::Br: {
    BlockId to = f->succs(def.block)[0];
    edge(def.block, to);
    return jumpTo(to);
  }
  case Opcode::CondBr:
    return compileCondBr(op);
  case Opcode::Switch:
    return compileSwitch(op);
  case Opcode::Resume:
    return compileResume(op);
  case Opcode::Unreachable:
    return;
  default:
    return fail(getName(def.opc));
  }
}
} // namespace lamvil
