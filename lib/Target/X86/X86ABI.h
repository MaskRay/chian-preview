//===- X86ABI.h - Registers of the calling convention -----------*- C++ -*-===//
#pragma once

#include "Target/X86/X86Encoder.h"

namespace lamvil {
// Registers for integer arguments.
constexpr Reg arg_gp[] = {RDI, RSI, RDX, RCX, R8, R9};
// Of the attribute preserve_none.
constexpr Reg preserve_none_arg_gp[] = {R12, R13, R14, R15, RDI, RSI, RDX, RCX, R8, R9, R11, RAX};
} // namespace lamvil
