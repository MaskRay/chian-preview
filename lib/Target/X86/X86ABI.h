//===- X86ABI.h - Registers of the calling convention -----------*- C++ -*-===//
#pragma once

#include "Target/X86/X86Encoder.h"

namespace lamvil {
// Registers for integer arguments.
constexpr Reg arg_gp[] = {RDI, RSI, RDX, RCX, R8, R9};
} // namespace lamvil
