//===- X86Assembler.h - The text of inline assembly -------------*- C++ -*-===//
#pragma once

#include "CodeGen/AsmReader.h"
#include "Target/X86/X86Encoder.h"

namespace lamvil {
struct AsmArgument {
  enum KindTy : uint8_t {
    None,
    Register,
    Memory,
    Immediate,
    // `reg` is the number of a control, debug or segment register.
    Control,
    Debug,
    Segment,
    // mm0 to mm7
    MMX,
    // ymm, zmm and the xmm registers from 16 on, which only instructions with a VEX or EVEX prefix have.
    Vector,
    // k0 to k7
    Mask
  } kind = None;
  // In bytes; 0: not known.
  uint8_t size = 0;
  // ah, ch, dh or bh, whose number is that of the register with their value plus 4.
  bool is_high = false;
  // After a *.
  bool is_indirect = false;
  Reg reg = NoReg;
  Mem mem{};
  // Immediate: `value`, or the address of a symbol plus it. The symbol is as in Fixup::symbol, or ~0.
  int64_t value = 0;
  uint32_t symbol = ~0u;
};

// The register with a name without %, or None.
AsmArgument registerNamed(std::string_view name);
// The condition of je for e, or -1.
int conditionNamed(std::string_view name);
// Replaces %0 and the like by the operands, as a compiler writes them for an assembler, and %% by %. A symbol gets
// its number in place of its name: \1123\1. Sets `error` for what is not supported.
std::string expandOperands(std::string_view text, std::span<const AsmArgument> operands, std::string &error);

struct VexRow;
// Encodes AT&T syntax: the instructions of X86Insts.def and a few others.
class Assembler final : public AsmReader {
  X86Encoder &e;

  AsmArgument reference();
  AsmArgument argument();
  Mem address();
  AsmValue function();
  void relativeTo(const AsmValue &v);
  bool encode(X86Inst i, unsigned size, std::span<const AsmArgument> args);
  bool encodeSpecial(std::string_view name, unsigned size, std::span<const AsmArgument> args);
  bool encodeSystem(std::string_view name, unsigned size, std::span<const AsmArgument> args);
  bool encodeVex(const VexRow &r, unsigned size, std::span<const AsmArgument> args);
  bool encodeWithStack(std::string_view name);
  bool encodeNamed(std::string_view name, unsigned size, std::span<const AsmArgument> args);
  int64_t constantOperand() override;
  void instruction(std::string_view name) override;

public:
  Assembler(const ModuleInfo &m, X86Encoder &e, std::string_view text, bool is_file)
      : AsmReader(m, e, text, '#', is_file), e(e) {}
};
} // namespace lamvil
