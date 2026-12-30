//===- Registers.h - Registers and register classes -------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
// Registers are whole ones, by number from 1; 0 is none. The parts of a general
// purpose register are subregisters of it, so no two registers overlap and a
// set of them is a word. Each target has its own classes, but registers of
// several targets have the same number.
#pragma once

#include "Support/Containers.h"

namespace lamvil::mir {
using PhysReg = uint8_t;
constexpr unsigned max_registers = 64;

// Low parts of a register.
enum SubReg : uint8_t { sub_none, sub_8bit, sub_16bit, sub_32bit };

constexpr unsigned no_class = 0xFF;

// A set of registers.
struct RegUnits {
  uint64_t bits = 0;

  constexpr RegUnits() = default;
  constexpr explicit RegUnits(uint64_t bits) : bits(bits) {}
  void set(unsigned i) { bits |= uint64_t(1) << i; }
  bool test(unsigned i) const { return bits >> i & 1; }
  bool any() const { return bits; }
  bool intersects(RegUnits rhs) const { return bits & rhs.bits; }
  bool operator==(const RegUnits &) const = default;
  RegUnits &operator|=(RegUnits rhs) {
    bits |= rhs.bits;
    return *this;
  }
  RegUnits &operator&=(RegUnits rhs) {
    bits &= rhs.bits;
    return *this;
  }
  RegUnits operator|(RegUnits rhs) const { return RegUnits(bits | rhs.bits); }
  RegUnits operator&(RegUnits rhs) const { return RegUnits(bits & rhs.bits); }
  RegUnits operator~() const { return RegUnits(~bits); }
};

// Whether units has all of part.
inline bool contains(RegUnits units, RegUnits part) { return (units & part) == part; }
inline unsigned popcount(RegUnits units) { return std::popcount(units.bits); }
template <typename Fn> void forEachUnit(RegUnits units, Fn f) {
  for (uint64_t bits = units.bits; bits; bits &= bits - 1)
    f(unsigned(std::countr_zero(bits)));
}

struct RegisterClass {
  const char *name;
  // In the order in which allocation tries them.
  std::span<const PhysReg> members;
  RegUnits units;
  // What MIR has values of this class in: the class of the whole registers, and
  // the part of one.
  uint8_t whole;
  SubReg part;
};
// The classes of all targets, by number.
extern const RegisterClass register_classes[];

inline RegUnits getUnits(unsigned reg) { return RegUnits(uint64_t(1) << reg); }
inline ArrayRef<PhysReg> getMembers(unsigned reg_class) { return register_classes[reg_class].members; }
inline RegUnits getClassUnits(unsigned reg_class) { return register_classes[reg_class].units; }
inline bool contains(unsigned reg_class, unsigned reg) { return getClassUnits(reg_class).test(reg); }
// Whether every register of narrow is one of wide.
inline bool isSubClass(unsigned narrow, unsigned wide) { return !(getClassUnits(narrow) & ~getClassUnits(wide)).any(); }
inline const char *getClassName(unsigned reg_class) { return register_classes[reg_class].name; }
} // namespace lamvil::mir
