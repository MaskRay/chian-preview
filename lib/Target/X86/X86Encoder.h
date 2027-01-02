//===- X86Encoder.h - x86-64 instructions as bytes --------------*- C++ -*-===//
#pragma once

#include "CodeGen/CodeBuffer.h"

namespace lamvil {
enum : Reg {
  RAX,
  RCX,
  RDX,
  RBX,
  RSP,
  RBP,
  RSI,
  RDI,
  R8,
  R9,
  R10,
  R11,
  R12,
  R13,
  R14,
  R15,
  RIP,
  EFLAGS,
  XMM0 = first_fp_reg,
};
inline bool isXMM(Reg r) { return isFP(r); }

enum class X86Form : uint8_t {
  RM,
  MR,
  WRM,
  WMR,
  M,
  MCL,
  MI,
  MI8,
  MRI8,
  MRCL,
  WMI8,
  X8,
  X16,
  X32,
  CTL,
  MEM,
  WMEM,
  VV,
  VVS,
  VVI8,
  VG,
  GV,
  GVS,
  GVSI8,
  GX,
  EXT,
  NONE
};
// Whether the lowest bit of the opcode is clear for 8 bits.
constexpr bool hasByteSize(X86Form f) {
  switch (f) {
  case X86Form::RM:
  case X86Form::MR:
  case X86Form::M:
  case X86Form::MCL:
  case X86Form::MI:
  case X86Form::MI8:
    return true;
  default:
    return false;
  }
}
struct X86Inst {
  X86Form form;
  uint8_t prefix, map, byte, ext;
};
namespace x86 {
#define INST(Name, Text, Form, Prefix, Map, Byte, Ext)                                                                 \
  inline constexpr X86Inst Name{X86Form::Form, Prefix, Map, Byte, Ext};
#include "Target/X86/X86Insts.def"
// Whether the operand of ModRM cannot be a register.
constexpr bool needsMemory(X86Inst i) {
  const bool is_half = i.prefix == 0x66 && i.map == 1 && (i.byte == MOVLPDrm.byte || (i.byte & ~1) == MOVHPDrm.byte);
  return i.form == X86Form::MEM || i.form == X86Form::WMEM || (i.byte == LEA.byte && !i.map) || is_half;
}
} // namespace x86

// add r/m, r is opcode 8 * the number, and imm forms have it in the reg field.
enum class AluOp : uint8_t { ADD, OR, ADC, SBB, AND, SUB, XOR, CMP };

// Condition codes by their numbers in jcc, setcc and cmovcc.
enum class CC : uint8_t { O, NO, B, AE, E, NE, BE, A, S, NS, P, NP, L, GE, LE, G };
inline CC invert(CC c) { return CC(uint8_t(c) ^ 1); }

// What an instruction with a VEX or EVEX prefix has in it. `reg`, `other` and the register in the r/m field are
// numbers.
struct VexFields {
  uint8_t prefix, map, byte;
  bool is_evex = false, is_wide = false;
  // The vectors have 16 << length bytes.
  uint8_t length = 0;
  uint8_t reg = 0, other = 0;
  // After EVEX, a displacement of 8 bits counts units of 1 << scale bytes.
  uint8_t scale = 0;
};

// Appends instructions to `code` and relocations to `fixups`. `size` is the
// operand size in bytes; forms without sizes ignore it.
class X86Encoder : public CodeBuffer {
  // Of one instruction with prefixes that this file writes.
  static constexpr uint32_t max_size = 16;

  uint8_t *begin() {
    uint32_t n = code.extend(max_size);
    return &code[n];
  }
  void end(uint8_t *p) { code.shrink(p - code.begin()); }
  uint8_t *writeOpcode(uint8_t *p, X86Inst i, unsigned size, unsigned rex);
  // A displacement of 8 bits counts units of 1 << scale bytes.
  uint8_t *writeMem(uint8_t *p, unsigned reg, const Mem &m, unsigned imm_size, unsigned scale = 0);
  uint8_t *writeRegMem(uint8_t *p, X86Inst i, unsigned size, unsigned rex, unsigned reg, const Mem &rm,
                       unsigned imm_size);

public:
  // `reg` is the operand in the reg field, `rm` the one that may be memory;
  // the form says which one is written. For one operand, `reg` is ignored.
  void inst(X86Inst i, unsigned size, Reg reg, Reg rm);
  void inst(X86Inst i, unsigned size, Reg reg, const Mem &rm);
  void inst(X86Inst i, unsigned size, Reg rm) { inst(i, size, NoReg, rm); }
  void inst(X86Inst i, unsigned size, const Mem &rm) { inst(i, size, NoReg, rm); }
  // With an immediate operand.
  void instImm(X86Inst i, unsigned size, Reg reg, Reg rm, int64_t imm);
  void instImm(X86Inst i, unsigned size, Reg reg, const Mem &rm, int64_t imm);
  void inst(X86Inst i, unsigned size = 4);
  void vex(const VexFields &v, unsigned rm);
  void vex(const VexFields &v, const Mem &rm, unsigned imm_size);

  void alu(AluOp op, unsigned size, Reg dst, Reg src);
  // Changes the flags.
  void zero(Reg r);
  void alu(AluOp op, unsigned size, Reg dst, const Mem &src);
  void alu(AluOp op, unsigned size, const Mem &dst, Reg src);
  void aluImm(AluOp op, unsigned size, Reg dst, int64_t imm);
  void aluImm(AluOp op, unsigned size, const Mem &dst, int64_t imm);
  // dst = src * imm
  void imulImm(unsigned size, Reg dst, Reg src, int64_t imm);
  // The shortest instruction that sets all 64 bits; 0 changes the flags.
  void movImm(Reg dst, uint64_t imm);
  // `dst` = the address of `m`. With fixed addresses that of a symbol is an immediate, which is shorter. A linker needs
  // that also to give a function of a shared library the same address in all files.
  void lea(Reg dst, const Mem &m, bool has_low_addresses);
  void setcc(CC c, Reg dst);
  void cmov(CC c, unsigned size, Reg dst, Reg src);
  void cmov(CC c, unsigned size, Reg dst, const Mem &src);
  void push(Reg r);
  void pop(Reg r);
  void bswap(unsigned size, Reg r);

  // For ModuleInfo::probes_stack. A frame or a call touches the stack at most this many bytes below the last place.
  static constexpr uint32_t stack_page = 4096;
  void touchStack();
  // Subtracts `size`, a multiple of stack_page, from rsp in a loop. `end` has the new rsp.
  void dropPagesTo(Reg end);
  // rsp = to, and touches the pages between if it is lower. Changes the flags.
  void moveStackTo(Reg to);

  // An instruction of form NONE. `rex` has the bits that do not follow from
  // the registers, and `reg` is the content of the reg field.
  void raw(X86Inst i, unsigned rex, unsigned reg, Reg rm);
  void raw(X86Inst i, unsigned rex, unsigned reg, const Mem &rm, unsigned imm_size, bool is_locked = false);
  void imm(int64_t v, unsigned size);
  // call or jmp with a relocation.
  void branch(bool is_call, uint32_t symbol);
  void bytes(std::span<const uint8_t> b);
};
} // namespace lamvil
