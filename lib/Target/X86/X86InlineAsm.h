//===- X86InlineAsm.h - Registers and code of inline assembly ---*- C++ -*-===//
#pragma once

#include "CodeGen/AsmReader.h"
#include "CodeGen/MachineIR.h"
#include "Target/X86/X86Encoder.h"

namespace lamvil {
AsmRegisters assignAsmRegisters(const InlineAsm &a, std::span<const AsmConstant> constants = {});

// Those of the operands of an INLINE_ASM with this immediate operand.
std::span<const AsmConstant> asmConstantsOf(const MFunction &in, uint64_t immediate);

// Loads the operands from `block`, unless that is the address of one, encodes the text and stores the operands. The
// result says what is not supported. `constants`: those of findAsmConstants(). `leaves_labels`: for asm goto, whose
// labels then are the next ones in AsmExtras::labels, for the caller to set, and whose last operand is not set.
std::string encodeInlineAsm(const ModuleInfo &m, X86Encoder &e, const InlineAsm &a, const Mem &block,
                            std::span<const AsmConstant> constants, bool leaves_labels = false);
} // namespace lamvil
