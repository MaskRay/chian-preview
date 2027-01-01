//===- AsmConstraints.h - Constraints of inline assembly --------*- C++ -*-===//
#pragma once

#include "HIR/Type.h"
#include "IR/IR.h"

#include <optional>
#include <string_view>

namespace lamvil {
// What a constraint lets an operand of this type be; none if lamvil has nothing for it. `value` is that of a constant.
std::optional<InlineAsm::Operand> asmOperandOfX86(std::string_view constraint, hir::QualType type,
                                                  std::optional<int64_t> value, std::string_view register_name);
std::optional<InlineAsm::Operand> asmOperandOfAArch64(std::string_view constraint, hir::QualType type,
                                                      std::optional<int64_t> value, std::string_view register_name);
// A constant is printed with the sign that its width gives it, also if the type is unsigned: (unsigned char)200 => -56.
inline int64_t extendImmediate(int64_t value, uint64_t size) {
  const unsigned unused = size < 8 ? 64 - 8 * size : 0;
  return int64_t(uint64_t(value) << unused) >> unused;
}
// For the registers that a function must not change: rbx and r12 to r15, or x19 to x28, x30 and d8 to d15.
constexpr uint32_t asmSaveSize(const Triple &target) { return target.isAArch64() ? 152 : 40; }
} // namespace lamvil
