//===- X86ABI.h - Registers of the calling convention -----------*- C++ -*-===//
#pragma once

#include "IR/IR.h"
#include "Support/X86Features.h"
#include "Target/X86/X86Encoder.h"

namespace lamvil {
// Registers for integer arguments.
constexpr Reg arg_gp[] = {RDI, RSI, RDX, RCX, R8, R9};
// Of the attribute preserve_none.
constexpr Reg preserve_none_arg_gp[] = {R12, R13, R14, R15, RDI, RSI, RDX, RCX, R8, R9, R11, RAX};
// Of the attribute ms_abi. Argument i is in register i of these or in xmm i.
constexpr Reg ms_arg_gp[] = {RCX, RDX, R8, R9};
// The registers that a function with the attribute ms_abi must not change, although others may.
constexpr Reg ms_callee_saved[] = {RSI,       RDI,       XMM0 + 6,  XMM0 + 7,  XMM0 + 8,  XMM0 + 9,
                                   XMM0 + 10, XMM0 + 11, XMM0 + 12, XMM0 + 13, XMM0 + 14, XMM0 + 15};
// Returns the immediate with which roundss and roundsd do what `kind` does, or -1. Bit 2 stands for the rounding mode
// of MXCSR, and bit 3 raises no exception for an inexact result.
constexpr int roundingMode(Intrinsic kind) {
  switch (kind) {
  case Intrinsic::RoundEven:
    return 8;
  case Intrinsic::Floor:
    return 9;
  case Intrinsic::Ceil:
    return 10;
  case Intrinsic::FTrunc:
    return 11;
  case Intrinsic::Rint:
    return 4;
  case Intrinsic::NearbyInt:
    return 12;
  default:
    return -1;
  }
}
// As the callee of a call: the address is in r11, and the call needs the prefix notrack.
constexpr uint32_t notrack_callee = ~0u;

// A call of the address in `callee` or a jump to it, or to ModuleInfo::indirect_thunks.
void emitIndirectBranch(X86Encoder &e, const ModuleInfo &m, bool is_call, Reg callee, bool is_notrack);
// ret, or a jump to ModuleInfo::return_thunk.
void emitReturn(X86Encoder &e, const ModuleInfo &m);
} // namespace lamvil
