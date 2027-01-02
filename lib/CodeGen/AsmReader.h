//===- AsmReader.h - What inline assembly of all targets shares -*- C++ -*-===//
#pragma once

#include "CodeGen/CodeBuffer.h"
#include "IR/IR.h"
#include "Support/Vec.h"

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace lamvil {
// The value of an expression: a number, plus a symbol or place, minus a place.
struct AsmValue {
  struct Place {
    // 0: the code around the assembly, otherwise an element of AsmExtras::sections + 1.
    uint32_t section, offset;
    // Index in AsmExtras::labels if `section` is 0.
    uint32_t label = 0;
    // A label of asm goto whose place is not known yet.
    bool is_outside = false;
  };
  int64_t number = 0;
  // As in Fixup::symbol, or ~0. Then `plus` is its place if the text defines it.
  uint32_t symbol = ~0u;
  std::optional<Place> plus{}, minus{};
  bool isNumber() const { return symbol == ~0u && !plus && !minus; }
};

// Reads the text again until the labels that expressions use ahead of their definitions have the values of the pass
// before.
class AsmReader {
  // A label that is a number.
  struct Label {
    unsigned number;
    AsmValue::Place place;
  };
  // The labels of this pass so far, and all labels of the pass before.
  std::vector<Label> labels, known_labels;
  // A label or the operand of .set.
  struct Definition {
    AsmValue value;
    bool is_variable = false;
    // The pass that defined it, or 0 if it was only used.
    unsigned pass = 0;
  };
  std::unordered_map<std::string, Definition> definitions;
  // The index in AsmExtras::labels of the first label outside of the text.
  uint32_t first_outside = 0;
  // Names that are in AsmExtras::names.
  std::unordered_map<std::string, uint32_t> names;
  unsigned pass = 0;
  // An expression used a label that was not defined yet, and a label has another value than in the pass before.
  bool reads_ahead = false, is_changed = false;
  // Why the values of this pass are not allowed. Those of the next one may be.
  std::string value_error;

  struct Macro {
    std::vector<std::string> parameters;
    std::string body;
  };
  std::unordered_map<std::string, Macro> macros;
  // The number of macros and blocks that the text is in.
  unsigned expansion_depth = 0;

  struct SectionState {
    uint32_t current = 0, previous = 0;
  };
  SectionState section;
  std::vector<SectionState> stack;
  // What `out` has for section 0 while the text is in another one.
  OwnedVec<uint8_t> main_code;
  OwnedVec<Fixup> main_fixups;

  bool atComment() const;
  std::string_view line() const;
  void badValue(std::string_view what);
  AsmValue::Place findLabel(std::string_view name);
  void defineLabel(std::string_view name);
  AsmValue::Place here();
  AsmValue primary();
  AsmValue binary(unsigned min_precedence);
  AsmValue sum(AsmValue l, const AsmValue &r, bool is_difference);
  void enter(uint32_t n);
  void readSection();
  void align(bool is_log2);
  void fill(int64_t size);
  void data(unsigned size);
  void setVariable();
  void includeFile();
  bool changeSymbol(std::string_view directive);
  void directive(std::string_view name);
  std::string string();
  std::string name();
  std::string_view block(std::string_view begin, std::string_view end);
  std::string macroArgument();
  void expand(std::string_view body, std::span<const std::string> parameters, std::span<const std::string> arguments);
  void defineMacro();
  void expandMacro(const Macro &macro);
  bool conditional(std::string_view name);
  void statements();
  void readAll();

protected:
  const ModuleInfo &m;
  // Starts a comment up to the end of the line. Another character than ';' leaves that one to separate statements.
  char comment;
  // Outside of functions.
  bool is_file;

  AsmReader(const ModuleInfo &m, CodeBuffer &out, std::string_view text, char comment, bool is_file = false)
      : m(m), comment(comment), is_file(is_file), out(out), text(text) {}
  ~AsmReader() = default;

  uint32_t symbol(std::string_view name);
  void statement();
  AsmValue value() { return binary(1); }
  // Returns the symbol, and the offset from it, of the part of `v` without `minus`.
  std::pair<uint32_t, int64_t> target(const AsmValue &v);
  // The distance from the place `offset` in the current section to `v`, if it does not need a relocation.
  std::optional<int64_t> distance(const AsmValue &v, uint32_t offset) const;

  // The operand at a %, which has to be a constant.
  virtual int64_t constantOperand() = 0;
  virtual void instruction(std::string_view name) = 0;

public:
  CodeBuffer &out;
  std::string_view text;
  size_t at = 0;
  // The number of labels of asm goto that the text does not define. They are the first in AsmExtras::labels, for the
  // caller to set.
  uint32_t num_outside = 0;
  std::string error;

  void fail(std::string what) {
    if (error.empty())
      error = std::move(what);
  }
  // Adds the line.
  void failHere(std::string_view what);
  char peek() const { return at < text.size() ? text[at] : '\0'; }
  bool accept(char c);
  void skipSpace();
  std::string_view word();
  // An expression that is a number.
  int64_t expression();
  bool atEnd() const { return at >= text.size() || peek() == '\n' || peek() == ';' || atComment(); }
  // Appends the code. The result says what is not supported, or is empty.
  std::string run();
};

// Appends an AsmConstant for each operand of a call: the value of a Constant one, that of another one which can be an
// immediate, and the address of a Memory one or the symbol ~0 if that has to be in a register. Returns false if the
// argument of a Constant operand is no constant.
bool findAsmConstants(const ModuleInfo &m, const Func &f, const InlineAsm &a, std::span<const OpId> args,
                      OwnedVec<AsmConstant> &constants);

// Where the operands of an inline asm are.
struct AsmRegisters {
  // Of each operand, or of its address if it is in memory; NoReg without one.
  OwnedVec<Reg> regs;
  // One bit for each register that the code uses, also if a function must not change it.
  uint64_t clobbered = 0;
  // Why there are none, or empty.
  std::string error;
};

struct AsmRegisterInfo {
  // The register with a name, or NoReg if it is not known or has a use of its own.
  Reg (*named)(std::string_view name);
  // Those for operands, in this order.
  std::span<const Reg> general;
  uint8_t num_vectors;
  // Those that Operand::HighByte may have.
  uint64_t with_high_byte;
};
// `constants`: those of findAsmConstants(). The operands that need a register have one without them.
AsmRegisters assignAsmRegisters(const InlineAsm &a, const AsmRegisterInfo &info,
                                std::span<const AsmConstant> constants = {});
} // namespace lamvil
