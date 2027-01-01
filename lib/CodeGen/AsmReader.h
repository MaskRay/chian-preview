//===- AsmReader.h - What inline assembly of all targets shares -*- C++ -*-===//
#pragma once

#include "CodeGen/CodeBuffer.h"
#include "IR/IR.h"
#include "Support/Vec.h"

#include <optional>
#include <string>
#include <string_view>

namespace lamvil {
class AsmReader;

// What assembler outside of functions has in addition: labels with names, and directives for sections and symbols.
class AsmFile {
public:
  virtual uint32_t symbol(std::string_view name) = 0;
  virtual void defineLabel(AsmReader &r, std::string_view name) = 0;
  // Returns false for a directive that it does not know.
  virtual bool directive(AsmReader &r, std::string_view name) = 0;
  virtual void finish(AsmReader &r) = 0;

protected:
  ~AsmFile() = default;
};

// Reads statements: labels that are numbers, data directives, and instructions, which the target encodes.
class AsmReader {
  struct Label {
    unsigned number;
    uint32_t offset;
  };
  OwnedVec<Label> labels;
  // Jumps to labels that come later.
  OwnedVec<Label> jumps;

  void defineLabel(unsigned number);
  bool atComment() const;
  void directive(std::string_view name);

protected:
  const ModuleInfo &m;
  // Starts a comment up to the end of the line. Another character than ';' leaves that one to separate statements.
  char comment;
  // Null for inline assembly in a function.
  AsmFile *file;

  AsmReader(const ModuleInfo &m, CodeBuffer &out, std::string_view text, char comment, AsmFile *file = nullptr)
      : m(m), comment(comment), file(file), out(out), text(text) {}
  ~AsmReader() = default;

  uint32_t symbol(std::string_view name);
  void statement();
  // The offset of 1b; none for 1f, which resolve() gets later for the jump.
  std::optional<uint32_t> target(std::string_view label, uint32_t jump);

  // The operand at a %, which has to be a constant.
  virtual int64_t constantOperand() = 0;
  virtual void instruction(std::string_view name) = 0;
  // Makes the jump at an offset, as target() got it, one to `to`.
  virtual void resolve(uint32_t jump, uint32_t to) = 0;

public:
  CodeBuffer &out;
  std::string_view text;
  size_t at = 0;
  std::string error;

  void fail(std::string what) {
    if (error.empty())
      error = std::move(what);
  }
  char peek() const { return at < text.size() ? text[at] : '\0'; }
  bool accept(char c);
  void skipSpace();
  std::string_view word();
  // A sum of numbers and operands.
  int64_t expression();
  bool atEnd() const { return at >= text.size() || peek() == '\n' || peek() == ';' || atComment(); }
  // Before `out` is emptied: forgets the labels that are numbers, and fails if a jump waits for one.
  void forgetLabels();
  // Appends the code. The result says what is not supported, or is empty.
  std::string run();
};

// Where the operands of an inline asm are.
struct AsmRegisters {
  // Of each operand, or of its address if it is in memory; NoReg without one.
  OwnedVec<Reg> regs;
  // One bit for each register that the code uses and that it does not save.
  uint64_t clobbered = 0;
  // Those that a function must not change.
  OwnedVec<Reg> saved;
  // Why there are none, or empty.
  std::string error;
};

struct AsmRegisterInfo {
  // The register with a name, or NoReg if it is not known or has a use of its own.
  Reg (*named)(std::string_view name);
  // Those for operands, in this order.
  std::span<const Reg> general;
  uint8_t num_vectors;
  // One bit for each register that a function must not change.
  uint64_t callee_saved;
  // Those that Operand::HighByte may have.
  uint64_t with_high_byte;
};
AsmRegisters assignAsmRegisters(const InlineAsm &a, const AsmRegisterInfo &info);
// The size of the value in the register of operand i: one that is tied to it can be wider.
unsigned asmOperandSize(const InlineAsm &a, size_t i);
} // namespace lamvil
