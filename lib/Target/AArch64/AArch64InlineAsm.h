//===- AArch64InlineAsm.h - Registers and code of inline assembly -*- C++ -*-=//
#pragma once

#include "CodeGen/AsmReader.h"
#include "Target/AArch64/AArch64Encoder.h"

namespace lamvil {
AsmRegisters assignAArch64AsmRegisters(const InlineAsm &a);

// Loads the operands from `block`, encodes the text and stores the operands. The result says what is not supported.
std::string encodeInlineAsm(const ModuleInfo &m, AArch64Encoder &e, const InlineAsm &a, const Mem &block);
} // namespace lamvil
