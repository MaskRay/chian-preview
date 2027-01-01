//===- Registers.h - AArch64 registers of the machine IR --------*- C++ -*-===//
#pragma once

#include "Machine/Registers.h"
#include "Target/AArch64/AArch64Encoder.h"

namespace lamvil::mir {
namespace A64 {
// Without those that are never allocated: x16 and x17 belong to the encoder, x18
// to the system, and x29 and x30 to the frame.
enum : PhysReg {
  X0 = 1,
  X1,
  X8 = X0 + 8,
  X15 = X0 + 15,
  X19,
  X28 = X19 + 9,
  SP,
  V0,
  V8 = V0 + 8,
  V15 = V0 + 15,
  V31 = V0 + 31,
  NZCV
};
static_assert(NZCV < max_registers);
// Behind those of x86-64.
enum RegClass : uint8_t {
  GR64 = 8,
  // Those that the address of a tail call may be in.
  GR64_TC,
  FR,
  // Without v8 to v15: a call keeps only their lower halves.
  VR128,
  // Only what instructions declare. A value of one is a part of a GR64, or has
  // the class FR.
  GR32,
  FR32,
  FR64,
  // For the instructions that have the stack pointer where others have zero.
  GR64_SP
};
extern const char *const register_names[];
// Those that a function has to keep, the vector registers as 64 bits.
constexpr PhysReg callee_saved[] = {X19, X19 + 1, X19 + 2, X19 + 3, X19 + 4, X19 + 5, X19 + 6, X19 + 7, X19 + 8,
                                    X28, V8,      V8 + 1,  V8 + 2,  V8 + 3,  V8 + 4,  V8 + 5,  V8 + 6,  V15};
} // namespace A64

inline RegUnits calleeSaved() {
  RegUnits units;
  for (PhysReg r : A64::callee_saved)
    units |= getUnits(r);
  return units;
}
inline Reg encodingOfA64(PhysReg r) {
  assert(r && r < A64::NZCV);
  return r >= A64::V0    ? a64::V0 + (r - A64::V0)
         : r == A64::SP  ? Reg(a64::SP)
         : r >= A64::X19 ? r - A64::X19 + 19
                         : r - 1;
}
inline PhysReg registerOfA64(Reg r) {
  assert(r < 16 || (r >= 19 && r <= 28) || r == a64::SP || isFP(r));
  return isFP(r) ? A64::V0 + (r - a64::V0) : r == a64::SP ? PhysReg(A64::SP) : r >= 19 ? r - 19 + A64::X19 : r + 1;
}
} // namespace lamvil::mir
