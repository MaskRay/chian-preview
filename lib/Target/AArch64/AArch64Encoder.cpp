//===- AArch64Encoder.cpp - AArch64 instructions as words -----------------===//
#include "Target/AArch64/AArch64Encoder.h"
#include <bit>

namespace lamvil {
using namespace a64;

std::optional<uint32_t> a64::encodeLogicalImm(uint64_t v, bool is64) {
  if (!is64)
    v = uint32_t(v) | v << 32;
  if (!v || !~v)
    return std::nullopt;
  // The shortest period.
  unsigned size = 64;
  while (size > 2 && v == std::rotr(v, size / 2))
    size /= 2;
  // Turn the run of ones to the lowest bits.
  const uint64_t mask = ~0ull >> (64 - size), element = v & mask;
  const unsigned zeros = std::countl_zero(element << (64 - size));
  // The run wraps around if the lowest and the highest bit are ones.
  const unsigned start =
      zeros || !(element & 1) ? std::countr_zero(element) : size - std::countl_one(element << (64 - size));
  const unsigned ones = std::popcount(element);
  const uint64_t run = ~0ull >> (64 - ones);
  const uint64_t rotated = start ? (element >> start | element << (size - start)) & mask : element;
  if (rotated != run)
    return std::nullopt;
  const uint32_t immr = (size - start) % size, imms = (~(size * 2 - 1) & 0x3f) | (ones - 1);
  return uint32_t(size == 64) << 22 | immr << 16 | imms << 10;
}

std::optional<uint32_t> a64::encodeFPImm(uint64_t bits) {
  const uint64_t exponent = bits >> 54 & 0x1ff;
  if (bits << 16 || (exponent != 0x100 && exponent != 0xff))
    return std::nullopt;
  return (bits >> 56 & 0x80) | (bits >> 48 & 0x7f);
}

void AArch64Encoder::instImm(Inst i, bool is64, Reg rd, Reg rn, int64_t imm) {
  const uint32_t regs = uint32_t(is64) << 31 | rn << 5 | rd;
  if (isLogical(i)) {
    if (std::optional<uint32_t> bits = encodeLogicalImm(imm, is64))
      return word((i & 0x60000000) | 0x12000000 | regs | *bits);
  } else {
    if (!is64)
      imm = int32_t(imm);
    // Adding and subtracting differ in bit 30. A compare with the lowest
    // number must not negate it.
    const bool is_negative = imm < 0 && imm != INT64_MIN && (is64 || imm != INT32_MIN);
    const uint64_t value = is_negative ? -uint64_t(imm) : imm;
    const uint32_t op = ((i & 0x60000000) | 0x11000000 | regs) ^ uint32_t(is_negative) << 30;
    if (value < 4096)
      return word(op | value << 10);
    if (!(value & 0xfff) && value < 1 << 24)
      return word(op | 1 << 22 | value >> 12 << 10);
    // The flags would be those of the second instruction.
    if (value < 1 << 24 && (i == ADD || i == SUB)) {
      word(op | 1 << 22 | value >> 12 << 10);
      return word((op & ~(31 << 5)) | rd << 5 | (value & 0xfff) << 10);
    }
  }
  moveImm(X17, imm);
  // With 31 as the stack pointer, only the form with an extended register works.
  if ((i == ADD || i == SUB) && (rn == SP || rd == SP))
    return word(i | regs | 0x00200000 | X17 << 16 | 3 << 13);
  inst(i, is64, rd, rn, X17);
}

void AArch64Encoder::moveImm(Reg rd, uint64_t imm) {
  unsigned zeros = 0, ones = 0;
  for (unsigned i = 0; i != 64; i += 16) {
    zeros += (imm >> i & 0xffff) == 0;
    ones += (imm >> i & 0xffff) == 0xffff;
  }
  if (zeros < 3 && ones < 3)
    if (std::optional<uint32_t> bits = encodeLogicalImm(imm, true))
      return word(0xb2000000 | *bits | XZR << 5 | rd);
  // Of three or four instructions, two may do: a logical immediate, whose parts mostly are the same, and movk.
  if (zeros < 2 && ones < 2)
    for (unsigned i = 0; i != 64; i += 16)
      for (unsigned j = 0; j != 64; j += 16)
        if (std::optional<uint32_t> bits =
                encodeLogicalImm((imm & ~(uint64_t(0xffff) << i)) | (imm >> j & 0xffff) << i, true)) {
          word(0xb2000000 | *bits | XZR << 5 | rd);
          return word(0xf2800000 | i << 17 | uint32_t(imm >> i & 0xffff) << 5 | rd);
        }
  // movz or movn, then movk for each part that differs.
  const bool is_inverted = ones > zeros;
  const uint32_t rest = is_inverted ? 0xffff : 0;
  bool is_first = true;
  for (unsigned i = 0; i != 4; ++i) {
    const uint32_t part = imm >> 16 * i & 0xffff;
    if (part == rest)
      continue;
    const uint32_t value = is_first && is_inverted ? ~part & 0xffff : part;
    word((is_first ? is_inverted ? 0x92800000 : 0xd2800000 : 0xf2800000) | i << 21 | value << 5 | rd);
    is_first = false;
  }
  if (is_first)
    word((is_inverted ? 0x92800000 : 0xd2800000) | rd);
}

void AArch64Encoder::bitfield(bool is_signed, bool is64, Reg rd, Reg rn, unsigned lsb, unsigned width) {
  word((is_signed ? 0x13000000 : 0x53000000) | (is64 ? 0x80400000 : 0) | lsb << 16 | (lsb + width - 1) << 10 | rn << 5 |
       rd);
}

void AArch64Encoder::shiftLeft(bool is64, Reg rd, Reg rn, unsigned n) {
  const unsigned bits = is64 ? 64 : 32;
  word(0x53000000 | (is64 ? 0x80400000 : 0) | (-n & (bits - 1)) << 16 | (bits - 1 - n) << 10 | rn << 5 | rd);
}

bool AArch64Encoder::isValid(const Mem &a, unsigned size) {
  if (a.reloc != Reloc::None)
    return false;
  if (a.index != NoReg)
    return !a.disp && (a.scale == 1 || a.scale == size);
  return (a.disp >= -256 && a.disp < 256) || (a.disp >= 0 && a.disp < int64_t(4096 * size) && !(a.disp & (size - 1)));
}

void AArch64Encoder::access(Access kind, Reg r, unsigned size, const Mem &a) {
  uint32_t i = uint32_t(kind) << 22;
  if (size == 16)
    i |= 2 << 22;
  else
    i |= uint32_t(std::countr_zero(size)) << 30;
  i |= uint32_t(isFP(r)) << 26 | a.base << 5 | (r & 31);
  if (a.reloc != Reloc::None) {
    reloc(a.reloc, a.symbol, a.disp);
    return word(i | 0x39000000);
  }
  if (a.index != NoReg)
    return word(i | 0x38200800 | a.index << 16 | uint32_t(a.extension ? a.extension : 3) << 13 |
                uint32_t(a.scale != 1) << 12);
  if (a.disp >= 0 && !(a.disp & (size - 1)))
    return word(i | 0x39000000 | uint32_t(a.disp / size) << 10);
  word(i | 0x38000000 | (uint32_t(a.disp) & 0x1ff) << 12);
}

void AArch64Encoder::symbolPage(Reg rd, uint32_t symbol, int64_t addend, Reloc type) {
  reloc(type, symbol, addend);
  word(0x90000000 | rd);
}

void AArch64Encoder::symbolAddress(Reg rd, uint32_t symbol, int64_t addend) {
  symbolPage(rd, symbol, addend, Reloc::Page21);
  reloc(Reloc::PageOff12, symbol, addend);
  word(0x91000000 | rd << 5 | rd);
}

void AArch64Encoder::branch(bool is_call, uint32_t symbol) {
  reloc(Reloc::Branch26, symbol, 0);
  word(is_call ? BL : B);
}
} // namespace lamvil
