//===- AsmWriter.h - The assembly of a module for x86-64 --------*- C++ -*-===//
#pragma once

#include "Object/ElfObjectWriter.h"
#include "Support/DenseMap.h"
#include "Support/TreeMap.h"
#include <set>

namespace lamvil {
// Builds the same file as ElfObjectWriter, and prints its sections as text in Intel syntax.
class AsmWriter final : public ElfObjectWriter {
public:
  AsmWriter(ModuleInfo &m, const ObjectOptions &options) : ElfObjectWriter(m, options) {}
  void addFunction(const Definition &d, const Func &f, const FunctionCode &code) override;
  ByteWriter finish(std::string &error) override;

private:
  struct Function {
    uint32_t section;
    uint64_t offset;
    uint32_t size;
    bool has_frame;
    // FunctionInfo::personality if there is an exception table, otherwise 0.
    uint32_t personality;
    Place table;
    // Slice of events.
    uint32_t first_event, num_events;
  };
  struct ExceptionTable {
    // Index in functions.
    uint32_t function;
    bool has_types;
    uint32_t num_types;
  };
  // A row of the line table.
  struct Row {
    uint64_t offset;
    uint32_t file, line, column;
    bool is_stmt, is_prologue_end;
  };
  // A section and an offset.
  using Position = std::pair<uint32_t, uint64_t>;

  void nameSections();
  void nameSymbols();
  void readLineTable();
  // A name that no symbol has and that begins like `name`.
  std::string unique(std::string name);
  void nameLabels();
  // The label at a position. The first time that the text is printed creates it without a name.
  const std::string &label(Position at) { return labels[at]; }
  // The first element of symbols_of that is at or behind a position.
  std::vector<uint32_t>::const_iterator firstSymbol(Position at) const;
  // What a relocation refers to, with its addend and `bias`, as an expression. `place`: of the relocation in data.
  std::string reference(const Fixup &x, int64_t bias, const Position *place);

  void print(std::string_view line) { out.append(line.data(), line.size()), out.u8('\n'); }
  void printFiles();
  void printSection(uint32_t n);
  // The symbols and labels at a position.
  void printLabels(Position at);
  void printAlignment(const Section &s, uint64_t from, uint64_t to);
  void printCode(uint32_t n);
  void printFunction(const Function &f, bool has_end_labels);
  void printFrameEvent(const CodeEvent &x);
  void printRow(const Row &row);
  void printNops(uint32_t size);
  // Whether the assembler could choose the short form for a jump that is long here.
  bool needsLongForm(uint64_t from, uint64_t to, uint32_t excess) const;
  // Whether the assembler could choose the short form for a long jump to a symbol. `from`: its offset in section `n`.
  bool isNear(uint32_t n, uint64_t from, const Fixup &x) const;
  // The bytes and relocations of a part of section `n`, which has no labels inside.
  void printBytes(uint32_t n, uint64_t begin, uint64_t end, std::string_view comment = {});
  void printPlainBytes(const Section &s, uint64_t begin, uint64_t end);
  // Returns the end of what it printed.
  uint64_t printExceptionTable(uint32_t n, uint64_t begin, const ExceptionTable &table);
  void printUndefinedSymbols();

  std::vector<Function> functions;
  // By section: indices in functions.
  std::vector<std::vector<uint32_t>> functions_of;
  std::vector<CodeEvent> events;
  TreeMap<Position, ExceptionTable> tables;
  std::vector<std::string> section_names;
  // By section: no earlier one has the same name and group.
  std::vector<bool> is_first_section;
  // By index in ElfWriter::symbols; empty for those that are not in the file.
  std::vector<std::string> names;
  std::set<std::string> used_names;
  // The symbols that a relocation refers to.
  std::vector<bool> is_referenced;
  // Symbols that need a second label, as the assembler keeps relocations against global symbols.
  std::set<uint32_t> with_local_label;
  // By section, sorted by offset.
  std::vector<std::vector<uint32_t>> symbols_of;
  TreeMap<Position, std::string> labels;
  DenseMap<Position, std::vector<Row>> rows;
  // In the function that is printed: offsets where the assembler can save bytes, and the sum of these bytes up to
  // there.
  std::vector<std::pair<uint64_t, uint64_t>> savings;
  // Alignment in the function could make the assembler choose a long jump.
  bool has_critical_jump = false;
  // What the last .loc said.
  bool is_stmt = true;
  // The positions that printLabels() got.
  std::set<Position> is_printed;
  // Printed twice. The first time creates the labels, and its text is dropped.
  ByteWriter out;
};
} // namespace lamvil
