//===- X86InlineAsm.h - Registers and code of inline assembly ---*- C++ -*-===//
#pragma once

#include "CodeGen/AsmReader.h"
#include "Target/X86/X86Encoder.h"

namespace lamvil {
AsmRegisters assignAsmRegisters(const InlineAsm &a);

// Loads the operands from `block`, encodes the text and stores the operands. The result says what is not supported.
// `constants`: those of findAsmConstants(). `leaves_labels`: for asm goto, whose labels then are the next ones in
// AsmExtras::labels, for the caller to set, and whose last operand is not set.
std::string encodeInlineAsm(const ModuleInfo &m, X86Encoder &e, const InlineAsm &a, const Mem &block,
                            std::span<const AsmConstant> constants, bool leaves_labels = false);
} // namespace lamvil
