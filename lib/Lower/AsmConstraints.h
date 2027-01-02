//===- AsmConstraints.h - Constraints of inline assembly --------*- C++ -*-===//
#pragma once

#include "HIR/Layout.h"
#include "IR/IR.h"

#include <bit>
#include <optional>
#include <string_view>

namespace lamvil {
// What a constraint lets an operand of this type be; none if lamvil has nothing for it. `value` is that of a constant.
std::optional<InlineAsm::Operand> asmOperandOfX86(std::string_view constraint, hir::QualType type,
                                                  std::optional<int64_t> value, std::string_view register_name);
std::optional<InlineAsm::Operand> asmOperandOfAArch64(std::string_view constraint, hir::QualType type,
                                                      std::optional<int64_t> value, std::string_view register_name);
// Whether a general register can have a value of this type. A class of the same size as an integer is in it as that:
// asm("..." : "+r"(pte)) for struct { unsigned long entry; }.
inline bool fitsGeneralRegister(hir::QualType t) {
  const uint64_t size = sizeOf(t);
  return t->isRecord() ? size <= 8 && std::has_single_bit(size) : size <= 8 && !t->isArray() && !t->isComplex();
}
// A constant is printed with the sign that its width gives it, also if the type is unsigned: (unsigned char)200 => -56.
inline int64_t extendImmediate(int64_t value, uint64_t size) {
  const unsigned unused = size < 8 ? 64 - 8 * size : 0;
  return int64_t(uint64_t(value) << unused) >> unused;
}
} // namespace lamvil
