//===- X86InlineAsm.h - Registers and code of inline assembly ---*- C++ -*-===//
#pragma once

#include "IR/IR.h"
#include "Target/X86/X86Encoder.h"

#include <string>
#include <vector>

namespace lamvil {
struct AsmRegisters {
  // Of each operand, or of its address if it is in memory; NoReg without one.
  std::vector<Reg> regs;
  // One bit for each register that the code uses and that it does not save.
  uint64_t clobbered = 0;
  // Those that a function must not change.
  std::vector<Reg> saved;
  // Why there are none, or empty.
  std::string error;
};
AsmRegisters assignAsmRegisters(const InlineAsm &a);

// Loads the operands from `block`, encodes the text and stores the operands. The result says what is not supported.
std::string encodeInlineAsm(const ModuleInfo &m, X86Encoder &e, const InlineAsm &a, const Mem &block);
} // namespace lamvil
