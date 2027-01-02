//===- AArch64AsmConstraints.cpp - Constraints of inline assembly ---------===//
#include "Lower/AsmConstraints.h"
#include <algorithm>

namespace lamvil {
using namespace hir;

// Constants for logical instructions and mov (K to N) are not known here: they go to a register if there is one.
static bool allowsImmediate(char letter, int64_t value) {
  switch (letter) {
  case 'I':
    return value >= 0 && value <= 4095;
  case 'J':
    return value >= -4095 && value <= 0;
  case 'Z':
    return !value;
  default:
    return letter == 'i' || letter == 'n' || letter == 'g' || letter == 'X';
  }
}

std::optional<InlineAsm::Operand> asmOperandOfAArch64(std::string_view constraint, QualType type,
                                                      std::optional<int64_t> value, std::string_view register_name) {
  using Operand = InlineAsm::Operand;
  const uint64_t size = sizeOf(type);
  if (value)
    value = extendImmediate(*value, size);
  const bool is_value = !type->isAggregate() && !type->isComplex();
  const bool is_general = fitsGeneralRegister(type), is_vector = is_value && size >= 4 && size <= 16;
  std::optional<Operand> memory, constant;
  for (;;) {
    const size_t end = constraint.find(',');
    const std::string_view letters = constraint.substr(0, end);
    if (value && std::ranges::any_of(letters, [&](char c) { return allowsImmediate(c, *value); }))
      return Operand{.kind = Operand::Immediate, .value = *value};
    for (char c : letters) {
      if ((c == 'w' && is_vector) || ((c == 'r' || c == 'g' || c == 'X') && is_general)) {
        if (!register_name.empty())
          return Operand{.kind = Operand::Fixed, .name = std::string(register_name)};
        return Operand{.kind = c == 'w' ? Operand::Vector : Operand::General};
      }
      if (std::string_view("moVQgX").find(c) != std::string_view::npos)
        memory = {.kind = Operand::Memory};
      if ((c == 'i' || c == 'n') && is_general)
        constant = {.kind = Operand::Constant};
    }
    if (end == constraint.npos)
      return memory ? memory : constant;
    constraint.remove_prefix(end + 1);
  }
}
} // namespace lamvil
