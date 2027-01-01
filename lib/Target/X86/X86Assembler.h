//===- X86Assembler.h - The text of inline assembly -------------*- C++ -*-===//
#pragma once

#include "CodeGen/AsmReader.h"
#include "Target/X86/X86Encoder.h"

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

// Encodes AT&T syntax: the instructions of X86Insts.def and a few others.
class Assembler final : public AsmReader {
  X86Encoder &e;
  // With operands, % is written twice before a register.
  std::span<const AsmArgument> operands;
  bool has_operands;

  AsmArgument reference();
  AsmArgument argument();
  uint32_t function();
  void jump(int cc);
  bool encode(X86Inst i, unsigned size, std::span<const AsmArgument> args);
  bool encodeSpecial(std::string_view name, unsigned size, std::span<const AsmArgument> args);
  bool encodeNamed(std::string_view name, unsigned size, std::span<const AsmArgument> args);
  int64_t constantOperand() override;
  void instruction(std::string_view name) override;
  void resolve(uint32_t jump, uint32_t to) override;

public:
  Assembler(const ModuleInfo &m, X86Encoder &e, std::string_view text, std::span<const AsmArgument> operands,
            bool has_operands, AsmFile *file = nullptr)
      : AsmReader(m, e, text, '#', file), e(e), operands(operands), has_operands(has_operands) {}
};
} // namespace lamvil
