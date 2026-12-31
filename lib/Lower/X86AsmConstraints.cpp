//===- X86AsmConstraints.cpp - Constraints of inline assembly -------------===//
#include "HIR/Layout.h"
#include "Lower/AsmConstraints.h"

namespace lamvil {
using namespace hir;

// Whether a letter stands for an immediate operand with the value. The register of "Jr" is not the same as
// an immediate that is too large: btq takes that modulo 64.
static bool allowsImmediate(char letter, int64_t value, uint64_t size) {
  const uint64_t bits = size < 8 ? uint64_t(value) & ((uint64_t(1) << 8 * size) - 1) : uint64_t(value);
  const int64_t extended = size == 4 ? int32_t(value) : value;
  switch (letter) {
  case 'I':
    return bits <= 31;
  case 'J':
    return bits <= 63;
  case 'K':
    return extended == int8_t(extended);
  case 'L':
    return bits == 0xff || bits == 0xffff || bits == 0xffffffff;
  case 'M':
    return bits <= 3;
  case 'N':
    return bits <= 255;
  case 'O':
    return bits <= 127;
  case 'e':
    return extended == int32_t(extended);
  case 'Z':
    return bits == uint32_t(bits);
  default:
    return letter == 'i' || letter == 'n' || letter == 'g' || letter == 'X';
  }
}

std::optional<InlineAsm::Operand> asmOperandOfX86(std::string_view constraint, QualType type,
                                                  std::optional<int64_t> value, std::string_view register_name) {
  using Operand = InlineAsm::Operand;
  static constexpr std::string_view registers = "abcdSD", names[] = {"rax", "rbx", "rcx", "rdx", "rsi", "rdi"};
  const uint64_t size = sizeOf(type);
  const bool is_value = !type->isAggregate() && !type->isComplex() && type->kind != hir::TypeKind::LongDouble;
  const bool is_general = is_value && size <= 8, is_vector = is_value && size >= 4 && size <= 16;
  auto in_register = [&](Operand::KindTy kind) {
    return register_name.empty() ? Operand{.kind = kind}
                                 : Operand{.kind = Operand::Fixed, .name = std::string(register_name)};
  };
  std::optional<Operand> memory;
  for (;;) {
    const size_t end = constraint.find(',');
    bool is_free = false;
    for (char c : constraint.substr(0, end)) {
      if (value && allowsImmediate(c, *value, size))
        return Operand{.kind = Operand::Immediate};
      if (const size_t i = registers.find(c); i != registers.npos && is_general)
        return Operand{.kind = Operand::Fixed, .name = std::string(names[i])};
      if (c == 'Q' && is_general)
        return Operand{.kind = Operand::HighByte};
      if ((c == 'x' || c == 'v') && is_vector)
        return in_register(Operand::Vector);
      is_free |= std::string_view("rqRlgX").find(c) != std::string_view::npos;
      if (std::string_view("moVgX").find(c) != std::string_view::npos)
        memory = {.kind = Operand::Memory};
    }
    if (is_free && is_general)
      return in_register(Operand::General);
    if (end == constraint.npos)
      return memory;
    constraint.remove_prefix(end + 1);
  }
}
} // namespace lamvil
