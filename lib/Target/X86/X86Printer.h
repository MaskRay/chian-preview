//===- X86Printer.h - Machine code as text ----------------------*- C++ -*-===//
#pragma once

#include <cstdint>
#include <functional>
#include <span>
#include <string>

namespace lamvil {
// How the text names what the bytes of an instruction refer to.
struct X86References {
  // The symbol of the relocation at an offset of the instruction with its addend, to which `bias` is added, or an empty
  // string without a relocation.
  std::function<std::string(uint32_t at, int64_t bias)> symbol;
  // The label at a distance from the start of the instruction.
  std::function<std::string(int64_t distance)> label;
};

struct PrintedInstruction {
  // In Intel syntax without prefixes of registers. Empty if the bytes are not known.
  std::string text;
  uint32_t size = 1;
  // Whether assemblers make the same bytes from the text.
  bool is_exact = false;
  // For a jump to a label: the distance from the start of the instruction.
  bool is_jump = false;
  int64_t distance = 0;
  // For a jump to a label or a symbol: the bytes that the short form saves, or 0 if this is the short form.
  uint32_t excess = 0;
};

// Reads the instruction at the start of `bytes`.
PrintedInstruction printInstruction(std::span<const uint8_t> bytes, const X86References &references);
// The size of the nop at the start of `bytes`, or 0.
uint32_t sizeOfNop(std::span<const uint8_t> bytes);
} // namespace lamvil
