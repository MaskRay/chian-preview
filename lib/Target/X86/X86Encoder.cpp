//===- X86Encoder.cpp - x86-64 instructions as bytes ----------------------===//
#include "Target/X86/X86Encoder.h"

namespace lamvil {
static bool isInt8(int64_t v) { return v == int8_t(v); }

static uint8_t *write32(uint8_t *p, int64_t v) {
  uint32_t u = v;
  memcpy(p, &u, 4);
  return p + 4;
}

static uint8_t *writeImm(uint8_t *p, int64_t imm, unsigned size) {
  size = std::min(size, 4u);
  memcpy(p, &imm, 4);
  return p + size;
}

// Whether `size`, where it is 8, needs REX.W.
static bool usesRexW(X86Form f) {
  switch (f) {
  case X86Form::CTL:
  case X86Form::MEM:
  case X86Form::VV:
  case X86Form::VVS:
  case X86Form::VVI8:
  case X86Form::GX:
  case X86Form::EXT:
  case X86Form::NONE:
    return false;
  default:
    return true;
  }
}

// Without the prefix, 4 to 7 are ah, ch, dh and bh.
static unsigned rexForByte(Reg r) { return r >= RSP && r <= RDI ? 0x40 : 0; }

// `rex`: the bits R, X and B, or 0x40 if the prefix is needed without them.
uint8_t *X86Encoder::writeOpcode(uint8_t *p, X86Inst i, unsigned size, unsigned rex) {
  if (size == 2 && usesRexW(i.form))
    *p++ = 0x66;
  if (i.prefix)
    *p++ = i.prefix;
  if (size == 8 && usesRexW(i.form))
    rex |= 8;
  if (rex)
    *p++ = 0x40 | rex;
  if (i.map) {
    *p++ = 0x0f;
    if (i.map > 1)
      *p++ = i.map == 2 ? 0x38 : 0x3a;
  }
  *p++ = size == 1 && hasByteSize(i.form) ? i.byte & ~1 : i.byte;
  return p;
}

// `imm_size`: the bytes that follow, which a pc-relative address counts from.
uint8_t *X86Encoder::writeMem(uint8_t *p, unsigned reg, const Mem &m, unsigned imm_size, unsigned scale) {
  assert(m.disp == int32_t(m.disp));
  unsigned r = (reg & 7) << 3;
  auto fixup = [&](int64_t addend) {
    fixups.push({uint32_t(p - code.begin()), m.symbol, addend, m.reloc});
    return write32(p, 0);
  };
  if (m.base == RIP) {
    *p++ = r | 5;
    return m.reloc == Reloc::None ? write32(p, m.disp) : fixup(m.disp - 4 - int64_t(imm_size));
  }
  if (m.base == NoReg) {
    *p++ = r | 4;
    *p++ = std::countr_zero(m.scale) << 6 | (m.index == NoReg ? 4 : m.index & 7) << 3 | 5;
    return m.reloc == Reloc::None ? write32(p, m.disp) : fixup(m.disp);
  }
  // rbp and r13 without a displacement mean something else.
  const int64_t units = m.disp >> scale;
  const bool is_short = units << scale == m.disp && isInt8(units);
  unsigned mod = m.reloc != Reloc::None ? 2 : !m.disp && (m.base & 7) != RBP ? 0 : is_short ? 1 : 2;
  if (m.index != NoReg || (m.base & 7) == RSP) {
    unsigned index = m.index == NoReg ? 4 : m.index & 7;
    *p++ = mod << 6 | r | 4;
    *p++ = std::countr_zero(m.scale) << 6 | index << 3 | (m.base & 7);
  } else {
    *p++ = mod << 6 | r | (m.base & 7);
  }
  if (m.reloc != Reloc::None)
    return fixup(m.disp);
  if (mod == 1)
    *p++ = units;
  else if (mod == 2)
    p = write32(p, m.disp);
  return p;
}

uint8_t *X86Encoder::writeRegMem(uint8_t *p, X86Inst i, unsigned size, unsigned rex, unsigned reg, const Mem &m,
                                 unsigned imm_size) {
  if (m.segment != Segment::None)
    *p++ = m.segment == Segment::FS ? 0x64 : 0x65;
  rex |= reg >> 1 & 4;
  if (m.base != NoReg && m.base != RIP)
    rex |= m.base >> 3 & 1;
  if (m.index != NoReg)
    rex |= m.index >> 2 & 2;
  if (size == 1 && (i.form == X86Form::RM || i.form == X86Form::MR))
    rex |= rexForByte(reg);
  return writeMem(writeOpcode(p, i, size, rex), reg, m, imm_size);
}

void X86Encoder::raw(X86Inst i, unsigned rex, unsigned reg, Reg rm) {
  unsigned m = isXMM(rm) ? rm - XMM0 : rm;
  uint8_t *p = writeOpcode(begin(), i, 0, rex | (reg >> 1 & 4) | m >> 3);
  *p++ = 0xc0 | (reg & 7) << 3 | (m & 7);
  end(p);
}

void X86Encoder::raw(X86Inst i, unsigned rex, unsigned reg, const Mem &rm, unsigned imm_size, bool is_locked) {
  uint8_t *p = begin();
  if (is_locked)
    *p++ = 0xf0;
  end(writeRegMem(p, i, 0, rex, reg, rm, imm_size));
}

void X86Encoder::imm(int64_t v, unsigned size) {
  uint8_t *p = begin();
  memcpy(p, &v, 8);
  end(p + size);
}

// The content of the reg field.
static unsigned regField(X86Inst i, Reg reg) { return reg == NoReg ? i.ext : isXMM(reg) ? reg - XMM0 : reg; }

void X86Encoder::inst(X86Inst i, unsigned size, Reg reg, Reg rm) {
  unsigned r = regField(i, reg), m = isXMM(rm) ? rm - XMM0 : rm;
  unsigned rex = (r >> 1 & 4) | m >> 3;
  if (i.form == X86Form::X8)
    rex |= rexForByte(rm);
  else if (size == 1 && hasByteSize(i.form))
    rex |= rexForByte(rm) | (reg == NoReg ? 0 : rexForByte(reg));
  uint8_t *p = writeOpcode(begin(), i, size, rex);
  *p++ = 0xc0 | (r & 7) << 3 | (m & 7);
  end(p);
}

void X86Encoder::inst(X86Inst i, unsigned size, Reg reg, const Mem &rm) {
  end(writeRegMem(begin(), i, size, 0, regField(i, reg), rm, 0));
}

static unsigned immSize(X86Inst i, unsigned size) { return i.form == X86Form::MI ? std::min(size, 4u) : 1; }

void X86Encoder::instImm(X86Inst i, unsigned size, Reg reg, Reg rm, int64_t imm) {
  if (i.form == X86Form::MI && rm == RAX && i.byte == x86::TESTmi.byte) {
    uint8_t *p = writeOpcode(begin(), {X86Form::MI, 0, 0, 0xa9, 0}, size, 0);
    return end(writeImm(p, imm, size));
  }
  // Shifts by 1 have their own opcode.
  if (i.form == X86Form::MI8 && imm == 1 && i.byte == 0xc1) {
    i.byte = 0xd1;
    return inst(i, size, reg, rm);
  }
  inst(i, size, reg, rm);
  uint8_t *p = begin();
  end(writeImm(p, imm, immSize(i, size)));
}

void X86Encoder::instImm(X86Inst i, unsigned size, Reg reg, const Mem &rm, int64_t imm) {
  if (i.form == X86Form::MI8 && imm == 1 && i.byte == 0xc1) {
    i.byte = 0xd1;
    return inst(i, size, reg, rm);
  }
  unsigned imm_size = immSize(i, size);
  end(writeImm(writeRegMem(begin(), i, size, 0, regField(i, reg), rm, imm_size), imm, imm_size));
}

void X86Encoder::inst(X86Inst i, unsigned size) {
  uint8_t *p = begin();
  if (i.prefix)
    *p++ = i.prefix;
  if (size == 8)
    *p++ = 0x48;
  if (i.map)
    *p++ = 0x0f;
  *p++ = i.byte;
  if (i.form == X86Form::EXT)
    *p++ = i.ext;
  end(p);
}

// The prefix and the opcode. `xb`: the bits X and B, which extend the operand in the r/m field.
static uint8_t *writeVex(uint8_t *p, const VexFields &v, unsigned xb) {
  const unsigned rxb = (v.reg >> 1 & 4) | xb;
  const unsigned simd = v.prefix == 0x66 ? 1 : v.prefix == 0xf3 ? 2 : v.prefix == 0xf2 ? 3 : 0;
  // The registers are inverted.
  const unsigned last = (~v.other & 15) << 3 | simd;
  if (v.is_evex) {
    *p++ = 0x62;
    *p++ = (~rxb & 7) << 5 | (~v.reg & 16) | v.map;
    *p++ = v.is_wide << 7 | last | 4;
    *p++ = v.length << 5 | (~v.other & 16) >> 1;
  } else if (v.map == 1 && !xb && !v.is_wide) {
    *p++ = 0xc5;
    *p++ = (~rxb & 4) << 5 | v.length << 2 | last;
  } else {
    *p++ = 0xc4;
    *p++ = (~rxb & 7) << 5 | v.map;
    *p++ = v.is_wide << 7 | v.length << 2 | last;
  }
  *p++ = v.byte;
  return p;
}

void X86Encoder::vex(const VexFields &v, unsigned rm) {
  uint8_t *p = writeVex(begin(), v, rm >> 3);
  *p++ = 0xc0 | (v.reg & 7) << 3 | (rm & 7);
  end(p);
}

void X86Encoder::vex(const VexFields &v, const Mem &rm, unsigned imm_size) {
  const unsigned b = rm.base != NoReg && rm.base != RIP ? rm.base >> 3 : 0, x = rm.index != NoReg ? rm.index >> 3 : 0;
  end(writeMem(writeVex(begin(), v, x << 1 | b), v.reg, rm, imm_size, v.is_evex ? v.scale : 0));
}

static X86Inst aluMR(AluOp op) { return {X86Form::MR, 0, 0, uint8_t(uint8_t(op) * 8 + 1), 0}; }
static X86Inst aluRM(AluOp op) { return {X86Form::RM, 0, 0, uint8_t(uint8_t(op) * 8 + 3), 0}; }

void X86Encoder::zero(Reg r) {
  if (isXMM(r))
    inst(x86::XORPS, 4, r, r);
  else
    alu(AluOp::XOR, 4, r, r);
}

void X86Encoder::alu(AluOp op, unsigned size, Reg dst, Reg src) { inst(aluMR(op), size, src, dst); }
void X86Encoder::alu(AluOp op, unsigned size, Reg dst, const Mem &src) { inst(aluRM(op), size, dst, src); }
void X86Encoder::alu(AluOp op, unsigned size, const Mem &dst, Reg src) { inst(aluMR(op), size, src, dst); }

void X86Encoder::aluImm(AluOp op, unsigned size, Reg dst, int64_t imm) {
  bool is_short = isInt8(imm);
  if (dst == RAX && (size == 1 || !is_short)) {
    uint8_t *p = writeOpcode(begin(), {X86Form::MI, 0, 0, uint8_t(uint8_t(op) * 8 + 5), 0}, size, 0);
    return end(writeImm(p, imm, size));
  }
  if (is_short && size != 1)
    return instImm({X86Form::MI8, 0, 0, 0x83, uint8_t(op)}, size, NoReg, dst, imm);
  instImm({X86Form::MI, 0, 0, 0x81, uint8_t(op)}, size, NoReg, dst, imm);
}

void X86Encoder::aluImm(AluOp op, unsigned size, const Mem &dst, int64_t imm) {
  if (isInt8(imm) && size != 1)
    return instImm({X86Form::MI8, 0, 0, 0x83, uint8_t(op)}, size, NoReg, dst, imm);
  instImm({X86Form::MI, 0, 0, 0x81, uint8_t(op)}, size, NoReg, dst, imm);
}

void X86Encoder::imulImm(unsigned size, Reg dst, Reg src, int64_t imm) {
  bool is_short = isInt8(imm);
  inst({X86Form::RM, 0, 0, uint8_t(is_short ? 0x6b : 0x69), 0}, size, dst, src);
  uint8_t *p = begin();
  end(writeImm(p, imm, is_short ? 1 : size));
}

void X86Encoder::movImm(Reg dst, uint64_t imm) {
  if (!imm)
    return alu(AluOp::XOR, 4, dst, dst);
  if (imm >> 32 && int64_t(imm) == int32_t(imm))
    return instImm(x86::MOVmi, 8, NoReg, dst, imm);
  uint8_t *p = begin();
  bool is_wide = imm >> 32;
  if (unsigned rex = is_wide * 8 | dst >> 3)
    *p++ = 0x40 | rex;
  *p++ = 0xb8 | (dst & 7);
  memcpy(p, &imm, 8);
  end(p + (is_wide ? 8 : 4));
}

void X86Encoder::lea(Reg dst, const Mem &m, bool has_low_addresses) {
  // lea rax, [rsp] => mov rax, rsp
  if (m.base != NoReg && m.index == NoReg && m.reloc == Reloc::None && !m.disp)
    return inst(x86::MOVmr, 8, m.base, dst);
  if (!has_low_addresses || m.reloc != Reloc::PC32 || m.disp < 0)
    return inst(x86::LEA, 8, dst, m);
  uint8_t *p = begin();
  if (dst >> 3)
    *p++ = 0x41;
  *p++ = 0xb8 | (dst & 7);
  fixups.push({uint32_t(p - code.begin()), m.symbol, m.disp, Reloc::Abs32});
  end(write32(p, 0));
}

static X86Inst withCC(uint8_t byte, CC c, X86Form form) { return {form, 0, 1, uint8_t(byte | uint8_t(c)), 0}; }

void X86Encoder::setcc(CC c, Reg dst) {
  uint8_t *p = begin();
  if (dst >= RSP)
    *p++ = 0x40 | dst >> 3;
  *p++ = 0x0f;
  *p++ = 0x90 | uint8_t(c);
  *p++ = 0xc0 | (dst & 7);
  end(p);
}
void X86Encoder::cmov(CC c, unsigned size, Reg dst, Reg src) { inst(withCC(0x40, c, X86Form::RM), size, dst, src); }
void X86Encoder::cmov(CC c, unsigned size, Reg dst, const Mem &src) {
  inst(withCC(0x40, c, X86Form::RM), size, dst, src);
}

static uint8_t *writeShort(uint8_t *p, uint8_t byte, Reg r) {
  if (r >= R8)
    *p++ = 0x41;
  *p++ = byte | (r & 7);
  return p;
}
void X86Encoder::push(Reg r) { end(writeShort(begin(), 0x50, r)); }
void X86Encoder::pop(Reg r) { end(writeShort(begin(), 0x58, r)); }

void X86Encoder::touchStack() { aluImm(AluOp::OR, 8, Mem{.base = RSP}, 0); }

void X86Encoder::dropPagesTo(Reg end) {
  const uint32_t loop = offset();
  aluImm(AluOp::SUB, 8, RSP, stack_page);
  touchStack();
  alu(AluOp::CMP, 8, RSP, end);
  imm(0x75, 1); // jne
  imm(int64_t(loop) - (offset() + 1), 1);
}

void X86Encoder::moveStackTo(Reg to) {
  alu(AluOp::CMP, 8, RSP, to);
  imm(0x72, 2); // jb
  const uint32_t loop = offset();
  touchStack();
  aluImm(AluOp::SUB, 8, RSP, stack_page);
  alu(AluOp::CMP, 8, RSP, to);
  // If both are equal, go on: a call would touch 8 bytes more than a page below.
  imm(0x73, 1); // jae
  imm(int64_t(loop) - (offset() + 1), 1);
  code[loop - 1] = offset() - loop;
  inst(x86::MOVmr, 8, to, RSP);
}

void X86Encoder::bswap(unsigned size, Reg r) {
  uint8_t *p = begin();
  if (unsigned rex = (size == 8) * 8 | r >> 3)
    *p++ = 0x40 | rex;
  *p++ = 0x0f;
  *p++ = 0xc8 | (r & 7);
  end(p);
}

void X86Encoder::branch(bool is_call, uint32_t symbol) {
  uint8_t *p = begin();
  *p++ = is_call ? 0xe8 : 0xe9;
  fixups.push({uint32_t(p - code.begin()), symbol, -4, Reloc::PLT32});
  end(write32(p, 0));
}

void X86Encoder::bytes(std::span<const uint8_t> b) {
  uint32_t n = code.extend(b.size());
  std::copy(b.begin(), b.end(), code.begin() + n);
}
} // namespace lamvil
