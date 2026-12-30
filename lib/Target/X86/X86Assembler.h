//===- X86Assembler.h - The text of inline assembly -------------*- C++ -*-===//
#pragma once

#include "IR/IR.h"
#include "Target/X86/X86Encoder.h"

#include <string>
#include <string_view>
#include <vector>

namespace lamvil {
struct AsmArgument {
  enum KindTy : uint8_t { None, Register, Memory, Immediate } kind = None;
  // In bytes; 0: not known.
  uint8_t size = 0;
  // ah, ch, dh or bh, whose number is that of the register with their value plus 4.
  bool is_high = false;
  // After a *.
  bool is_indirect = false;
  Reg reg = NoReg;
  Mem mem;
  int64_t value = 0;
};

// The register with a name without %, or None.
AsmArgument registerNamed(std::string_view name);
// The condition of je for e, or -1.
int conditionNamed(std::string_view name);

// Encodes AT&T syntax: the instructions of X86Insts.def and a few others, labels that are numbers, and data directives.
class Assembler {
  const ModuleInfo &m;
  X86Encoder &e;
  std::string_view text;
  // With operands, % is written twice before a register.
  std::span<const AsmArgument> operands;
  bool has_operands;
  size_t at = 0;
  std::string error;

  struct Label {
    unsigned number;
    uint32_t offset;
  };
  std::vector<Label> labels;
  // Jumps to labels that come later, with the offset behind the displacement.
  std::vector<Label> jumps;

  void fail(std::string what) {
    if (error.empty())
      error = std::move(what);
  }
  char peek() const { return at < text.size() ? text[at] : '\0'; }
  bool accept(char c);
  void skipSpace();
  std::string_view word();
  int64_t expression();
  AsmArgument reference();
  uint32_t symbol(std::string_view name);
  AsmArgument argument();
  void directive(std::string_view name);
  void defineLabel(unsigned number);
  void jump(int cc, std::string_view label);
  bool encode(X86Inst i, unsigned size, std::span<const AsmArgument> args);
  bool encodeSpecial(std::string_view name, unsigned size, std::span<const AsmArgument> args);
  bool encodeNamed(std::string_view name, unsigned size, std::span<const AsmArgument> args);
  void statement();

public:
  Assembler(const ModuleInfo &m, X86Encoder &e, std::string_view text, std::span<const AsmArgument> operands,
            bool has_operands)
      : m(m), e(e), text(text), operands(operands), has_operands(has_operands) {}
  // Appends the code. The result says what is not supported, or is empty.
  std::string run();
};
} // namespace lamvil
