//===- X86AsmConstraints.cpp - Constraints of inline assembly -------------===//
#include "Lower/X86AsmConstraints.h"
#include "HIR/Layout.h"

namespace lamvil {
using namespace hir;

std::optional<InlineAsm::Operand> asmOperand(std::string_view constraint, QualType type, bool is_constant,
                                             std::string_view register_name) {
  using Operand = InlineAsm::Operand;
  static constexpr std::string_view registers = "abcdSD", names[] = {"rax", "rbx", "rcx", "rdx", "rsi", "rdi"};
  const uint64_t size = sizeOf(type);
  const bool is_value = !type->isAggregate() && !type->isComplex() && type->kind != hir::TypeKind::LongDouble;
  const bool is_general = is_value && size <= 8, is_vector = is_value && size >= 4 && size <= 16;
  std::optional<Operand> memory;
  for (;;) {
    const size_t end = constraint.find(',');
    bool is_free = false;
    for (char c : constraint.substr(0, end)) {
      if (is_constant && std::string_view("inIJKLMNOeZsgX").find(c) != std::string_view::npos)
        return Operand{.kind = Operand::Immediate};
      if (const size_t i = registers.find(c); i != registers.npos && is_general)
        return Operand{.kind = Operand::Fixed, .name = std::string(names[i])};
      if (c == 'Q' && is_general)
        return Operand{.kind = Operand::HighByte};
      if ((c == 'x' || c == 'v') && is_vector)
        return Operand{.kind = Operand::Vector};
      is_free |= std::string_view("rqRlgX").find(c) != std::string_view::npos;
      if (std::string_view("moVgX").find(c) != std::string_view::npos)
        memory = {.kind = Operand::Memory};
    }
    if (is_free && is_general)
      return register_name.empty() ? Operand{.kind = Operand::General}
                                   : Operand{.kind = Operand::Fixed, .name = std::string(register_name)};
    if (end == constraint.npos)
      return memory;
    constraint.remove_prefix(end + 1);
  }
}
} // namespace lamvil
