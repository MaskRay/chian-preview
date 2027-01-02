//===- X86AsmConstraints.cpp - Constraints of inline assembly -------------===//
#include "Lower/AsmConstraints.h"

namespace lamvil {
using namespace hir;

// Whether a letter stands for an immediate operand with the value. The register of "Jr" is not the same as
// an immediate that is too large: btq takes that modulo 64.
static bool allowsImmediate(char letter, int64_t value) {
  const auto bits = uint64_t(value);
  switch (letter) {
  case 'I':
    return bits <= 31;
  case 'J':
    return bits <= 63;
  case 'K':
    return value == int8_t(value);
  case 'L':
    return bits == 0xff || bits == 0xffff || bits == 0xffffffff;
  case 'M':
    return bits <= 3;
  case 'N':
    return bits <= 255;
  case 'O':
    return bits <= 127;
  case 'e':
    return value == int32_t(value);
  case 'Z':
    return bits == uint32_t(bits);
  default:
    return letter == 'i' || letter == 'n' || letter == 'g' || letter == 'X';
  }
}

// Returns the operand for a register with the immediates that the constraint also allows. They are ranges around 0. Few
// instructions take one of more than 32 bits.
static InlineAsm::Operand withImmediates(InlineAsm::Operand o, std::string_view constraint) {
  auto add = [&](int64_t first, int64_t last) {
    o.first_immediate = std::min(o.first_immediate, first), o.last_immediate = std::max(o.last_immediate, last);
  };
  for (const char c : constraint)
    switch (c) {
    case 'I':
      add(0, 31);
      break;
    case 'J':
      add(0, 63);
      break;
    case 'K':
      add(INT8_MIN, INT8_MAX);
      break;
    case 'M':
      add(0, 3);
      break;
    case 'N':
      add(0, UINT8_MAX);
      break;
    case 'O':
      add(0, INT8_MAX);
      break;
    case 'Z':
      add(0, UINT32_MAX);
      break;
    case 'e':
      add(INT32_MIN, INT32_MAX);
      break;
    case 'i':
    case 'n':
    case 'g':
    case 'X':
      add(INT32_MIN, UINT32_MAX);
      break;
    default:
      break;
    }
  return o;
}

static std::optional<InlineAsm::Operand> operandOf(std::string_view constraint, QualType type,
                                                   std::optional<int64_t> value, std::string_view register_name) {
  using Operand = InlineAsm::Operand;
  static constexpr std::string_view registers = "abcdSD", names[] = {"rax", "rbx", "rcx", "rdx", "rsi", "rdi"};
  const uint64_t size = sizeOf(type);
  const bool is_value = !type->isAggregate() && !type->isComplex() && type->kind != hir::TypeKind::LongDouble;
  const bool is_general = fitsGeneralRegister(type) && type->kind != hir::TypeKind::LongDouble,
             is_vector = is_value && size >= 4 && size <= 16;
  auto in_register = [&](Operand::KindTy kind) {
    return register_name.empty() ? Operand{.kind = kind}
                                 : Operand{.kind = Operand::Fixed, .name = std::string(register_name)};
  };
  if (value)
    value = extendImmediate(*value, size);
  std::optional<Operand> memory, constant;
  for (;;) {
    const size_t end = constraint.find(',');
    bool is_free = false;
    for (char c : constraint.substr(0, end)) {
      if (value && allowsImmediate(c, *value))
        return Operand{.kind = Operand::Immediate, .value = *value};
      if (const size_t i = registers.find(c); i != registers.npos && is_general)
        return Operand{.kind = Operand::Fixed, .name = std::string(names[i])};
      if (c == 'Q' && is_general)
        return Operand{.kind = Operand::HighByte};
      if ((c == 'x' || c == 'v') && is_vector)
        return in_register(Operand::Vector);
      is_free |= std::string_view("rqRlgX").find(c) != std::string_view::npos;
      if (std::string_view("moVgX").find(c) != std::string_view::npos)
        memory = {.kind = Operand::Memory};
      if ((c == 'i' || c == 'n') && is_general)
        constant = {.kind = Operand::Constant};
    }
    if (is_free && is_general)
      return in_register(Operand::General);
    if (end == constraint.npos)
      return memory ? memory : constant;
    constraint.remove_prefix(end + 1);
  }
}

std::optional<InlineAsm::Operand> asmOperandOfX86(std::string_view constraint, QualType type,
                                                  std::optional<int64_t> value, std::string_view register_name) {
  std::optional<InlineAsm::Operand> o = operandOf(constraint, type, value, register_name);
  if (o && o->kind <= InlineAsm::Operand::Fixed && register_name.empty())
    o = withImmediates(*std::move(o), constraint);
  return o;
}
} // namespace lamvil
