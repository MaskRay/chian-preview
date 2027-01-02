//===- AArch64Encoder.h - AArch64 instructions as words ---------*- C++ -*-===//
#pragma once

#include "CodeGen/CodeBuffer.h"
#include <optional>

namespace lamvil {
namespace a64 {
// Xn is n, and Vn is V0 + n.
enum : Reg {
  X0 = 0,
  X1 = 1,
  X7 = 7,
  X8 = 8,
  X9 = 9,
  // The linker may change these at a call. The encoder uses them for addresses
  // and constants that do not fit into an instruction.
  X16 = 16,
  X17 = 17,
  X29 = 29,
  X30 = 30,
  // An instruction takes 31 as one or the other.
  SP = 31,
  XZR = 31,
  V0 = first_fp_reg,
  // The first of up to four consecutive registers of a table, LD3 and the like. Arguments and results are in others.
  V16 = V0 + 16,
};

// Condition codes by their numbers. The lowest bit inverts one.
enum class CC : uint8_t { EQ, NE, HS, LO, MI, PL, VS, VC, HI, LS, GE, LT, GT, LE };

// Instructions without their operands. Bit 31 selects 64 bits, and bit 22
// double precision.
enum Inst : uint32_t {
  // rd, rn, rm
  ADD = 0x0b000000,
  ADDS = 0x2b000000,
  SUB = 0x4b000000,
  SUBS = 0x6b000000,
  AND = 0x0a000000,
  ORR = 0x2a000000,
  ORN = 0x2a200000,
  EOR = 0x4a000000,
  ANDS = 0x6a000000,
  ADC = 0x1a000000,
  ADCS = 0x3a000000,
  SBC = 0x5a000000,
  SBCS = 0x7a000000,
  UDIV = 0x1ac00800,
  SDIV = 0x1ac00c00,
  LSLV = 0x1ac02000,
  LSRV = 0x1ac02400,
  ASRV = 0x1ac02800,
  RORV = 0x1ac02c00,
  // rd, rn, rm, ra
  MADD = 0x1b000000,
  MSUB = 0x1b008000,
  SMADDL = 0x1b200000,
  UMADDL = 0x1ba00000,
  SMULH = 0x1b407c00,
  UMULH = 0x1bc07c00,
  // rd, rn
  RBIT = 0x5ac00000,
  REV32 = 0x5ac00800,
  REV64 = 0x5ac00c00,
  CLZ = 0x5ac01000,
  // rd, rn, rm and a condition
  CSEL = 0x1a800000,
  CSINC = 0x1a800400,
  // Scalars of floating point.
  FADD = 0x1e202800,
  FSUB = 0x1e203800,
  FMUL = 0x1e200800,
  FDIV = 0x1e201800,
  FMAXNM = 0x1e206800,
  FMINNM = 0x1e207800,
  FMADD = 0x1f000000,
  FCSEL = 0x1e200c00,
  FMOV = 0x1e204000,
  FABS = 0x1e20c000,
  FNEG = 0x1e214000,
  FSQRT = 0x1e21c000,
  FRINTN = 0x1e244000,
  FRINTP = 0x1e24c000,
  FRINTM = 0x1e254000,
  FRINTZ = 0x1e25c000,
  FRINTA = 0x1e264000,
  FRINTX = 0x1e274000,
  FRINTI = 0x1e27c000,
  // To double and to single precision.
  FCVTds = 0x1e22c000,
  FCVTsd = 0x1e624000,
  FCMP = 0x1e202000,
  // Between general-purpose and floating-point registers.
  SCVTF = 0x1e220000,
  UCVTF = 0x1e230000,
  FMOVtoGP = 0x1e260000,
  FMOVtoFP = 0x1e270000,
  FCVTZS = 0x1e380000,
  FCVTZU = 0x1e390000,
  // Vectors of 8 bytes.
  CNT = 0x0e205800,
  ADDV = 0x0e31b800,
  // Atomic operations with acquire and release semantics: rs, rt, [rn]. The
  // size is in bits 30 and 31.
  CASAL = 0x08e0fc00,
  LDADDAL = 0x38e00000,
  LDCLRAL = 0x38e01000,
  LDEORAL = 0x38e02000,
  LDSETAL = 0x38e03000,
  LDSMAXAL = 0x38e04000,
  LDSMINAL = 0x38e05000,
  LDUMAXAL = 0x38e06000,
  LDUMINAL = 0x38e07000,
  SWPAL = 0x38e08000,
  // rt, [rn]
  LDAR = 0x08dffc00,
  STLR = 0x089ffc00,
  // Without operands.
  B = 0x14000000,
  BL = 0x94000000,
  Bcond = 0x54000000,
  RET = 0xd65f03c0,
  YIELD = 0xd503203f,
  DMB_ISH = 0xd5033bbf,
  BRK = 0xd4200000,
};

// The logical operations that have an immediate form.
constexpr bool isLogical(Inst i) { return i == AND || i == ORR || i == EOR || i == ANDS; }
// The bits N, immr and imms of an instruction for the constant `v`, whose
// upper half repeats the lower one for 32 bits; none if it is no repeated run
// of ones.
std::optional<uint32_t> encodeLogicalImm(uint64_t v, bool is64);
// The 8 bits of the immediate of fmov for the double `bits`: a sign, 3 bits of an
// exponent around 0 and 4 of the mantissa.
std::optional<uint32_t> encodeFPImm(uint64_t bits);

// The last two extend to 64 and to 32 bits.
enum class Access : uint8_t { Store, Load, LoadSigned, LoadSigned32 };
} // namespace a64

class AArch64Encoder : public CodeBuffer {
public:
  void word(uint32_t w) {
    const uint32_t n = code.extend(4);
    memcpy(&code[n], &w, 4);
  }
  void setWord(uint32_t offset, uint32_t w) { memcpy(&code[offset], &w, 4); }
  uint32_t getWord(uint32_t offset) const {
    uint32_t w;
    memcpy(&w, &code[offset], 4);
    return w;
  }

  // Registers of both kinds; bit 5 of a number is not in the instruction.
  void inst(a64::Inst i, bool is64, Reg rd, Reg rn, Reg rm = 0, Reg ra = 0) {
    word(i | uint32_t(is64) << 31 | (rm & 31) << 16 | (ra & 31) << 10 | (rn & 31) << 5 | (rd & 31));
  }
  // rd = rn op (rm << shift)
  void shifted(a64::Inst i, bool is64, Reg rd, Reg rn, Reg rm, unsigned shift) {
    inst(a64::Inst(i | shift << 10), is64, rd, rn, rm);
  }
  void fp(a64::Inst i, bool is_double, Reg rd, Reg rn, Reg rm = 0, Reg ra = 0) {
    inst(a64::Inst(i | uint32_t(is_double) << 22), false, rd, rn, rm, ra);
  }
  // Between a general-purpose register of 64 bits, if is64, and a scalar.
  void convert(a64::Inst i, bool is64, bool is_double, Reg rd, Reg rn) {
    inst(a64::Inst(i | uint32_t(is_double) << 22), is64, rd, rn);
  }
  // rd = cc ? rn : rm, or rm + 1 for CSINC.
  void select(a64::Inst i, bool is64, Reg rd, Reg rn, Reg rm, uint8_t cc) {
    inst(a64::Inst(i | uint32_t(cc) << 12), is64, rd, rn, rm);
  }
  void fpSelect(bool is_double, Reg rd, Reg rn, Reg rm, uint8_t cc) {
    fp(a64::Inst(a64::FCSEL | uint32_t(cc) << 12), is_double, rd, rn, rm);
  }
  void atomic(a64::Inst i, unsigned size, Reg rs, Reg rt, Reg rn) {
    word(i | uint32_t(std::countr_zero(size)) << 30 | rs << 16 | rn << 5 | rt);
  }

  // rd = rn op imm, through x17 if the constant does not fit. `i` is ADD, SUB,
  // ADDS, SUBS or a logical operation.
  void instImm(a64::Inst i, bool is64, Reg rd, Reg rn, int64_t imm);
  void moveImm(Reg rd, uint64_t imm);
  // Bits [lsb, lsb + width) of `rn`, extended.
  void bitfield(bool is_signed, bool is64, Reg rd, Reg rn, unsigned lsb, unsigned width);
  void shiftLeft(bool is64, Reg rd, Reg rn, unsigned n);
  void rotateRight(bool is64, Reg rd, Reg rn, Reg rm, unsigned n) {
    word(0x13800000 | (is64 ? 0x80400000 : 0) | rm << 16 | n << 10 | rn << 5 | rd);
  }

  // A load or store of `size` bytes with a valid operand: [base, index] with
  // the index scaled or not, or [base, disp].
  static bool isValid(const Mem &a, unsigned size);
  void access(a64::Access kind, Reg r, unsigned size, const Mem &a);
  void pair(uint32_t i, Reg r, Reg r2, Reg base, int64_t disp) {
    word(i | (uint32_t(disp / 8) & 0x7f) << 15 | r2 << 10 | base << 5 | r);
  }
  // rd = the address of symbol + addend, or its entry in the GOT.
  void symbolAddress(Reg rd, uint32_t symbol, int64_t addend);
  void symbolPage(Reg rd, uint32_t symbol, int64_t addend, Reloc type);
  void branch(bool is_call, uint32_t symbol);

private:
  void reloc(Reloc type, uint32_t symbol, int64_t addend) { fixups.push({offset(), symbol, addend, type}); }
};
} // namespace lamvil
