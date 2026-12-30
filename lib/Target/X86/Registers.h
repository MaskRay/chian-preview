//===- Registers.h - Registers and register classes -------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
#pragma once

#include "Machine/Registers.h"
#include "Target/X86/X86Encoder.h"

namespace lamvil::mir {
namespace X86 {
enum : PhysReg {
  // In the order of their numbers in instructions.
  RAX = 1,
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
  XMM0,
  XMM15 = XMM0 + 15,
  EFLAGS
};
enum RegClass : uint8_t {
  GR64,
  // Those that the address of a tail call may be in.
  GR64_TC,
  VR128,
  // Only what instructions declare. A value of one is a part of a GR64 or a
  // VR128 register.
  GR8,
  GR16,
  GR32,
  FR32,
  FR64
};
extern const char *const register_names[];
} // namespace X86

inline lamvil::Reg encodingOf(PhysReg reg) {
  assert(reg && reg < X86::EFLAGS);
  return reg < X86::XMM0 ? reg - X86::RAX : lamvil::XMM0 + reg - X86::XMM0;
}
inline PhysReg registerOf(lamvil::Reg reg) {
  return lamvil::isXMM(reg) ? X86::XMM0 + reg - lamvil::XMM0 : X86::RAX + reg;
}
inline unsigned getClassSizeInBits(unsigned reg_class) {
  constexpr uint8_t sizes[] = {64, 64, 128, 8, 16, 32, 32, 64};
  return sizes[reg_class];
}
} // namespace lamvil::mir
