//===- X86AsmConstraints.h - Constraints of inline assembly -----*- C++ -*-===//
#pragma once

#include "HIR/Type.h"
#include "IR/IR.h"

#include <optional>
#include <string_view>

namespace lamvil {
// For rbx and r12 to r15, which a function must not change.
constexpr uint32_t asm_save_size = 40;

// What a constraint lets an operand of this type be; none if lamvil has nothing for it.
std::optional<InlineAsm::Operand> asmOperand(std::string_view constraint, hir::QualType type,
                                             std::optional<int64_t> value, std::string_view register_name);
} // namespace lamvil
