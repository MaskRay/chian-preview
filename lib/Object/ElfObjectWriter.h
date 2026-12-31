//===- ElfObjectWriter.h - The ELF file of a module for x86-64 --*- C++ -*-===//
#pragma once

#include "Object/ElfWriter.h"
#include "Object/ObjectWriter.h"

namespace lamvil {
class ElfObjectWriter final : public ObjectWriter {
public:
  ElfObjectWriter(ModuleInfo &m, const ObjectOptions &options);
  void addFunction(const Definition &d, const Func &f, const FunctionCode &code) override;
  ByteWriter finish(std::string &error) override;

private:
  using Section = ElfWriter::Section;
  Section &section(uint32_t n) { return elf.sections[n]; }

  void syncSymbols();
  uint32_t groupOf(uint32_t comdat);
  uint32_t textSection(const Definition &d);
  // Adds the jump tables of the function at `offset` of `text`, for which it
  // returns the section. `places`: gets the offsets.
  uint32_t addJumpTables(const Definition &d, const FunctionCode &code, uint32_t text, uint64_t offset,
                         OwnedVec<uint64_t> &places);
  uint32_t dataSection(const Definition &d);
  uint32_t addDefinition(const Definition &d, uint32_t section, uint64_t offset, uint64_t size);
  void addVariable(const Definition &d);
  void addAlias(const Definition &d, std::string &error);
  void addConstants();
  void addStructors();
  void addDataRelocs(uint32_t section, uint64_t offset, std::span<const DataReloc> relocs);

  // Unwinding.
  // Section and offset of the exception table of a function.
  struct Place {
    uint32_t section, offset;
  };
  Place addExceptionTable(const Definition &d, const FunctionCode &code);
  uint32_t cieFor(uint32_t personality);
  // `table`: null if the function has none.
  void addFrame(const FunctionInfo &info, uint32_t text, uint64_t offset, const FunctionCode &code, const Place *table);
  // A pointer to `symbol` in writable memory, for a reference from read-only
  // memory: a symbol and an offset.
  Fixup indirectReference(uint32_t symbol);

  // Lines and debug info.
  friend class DebugInfoWriter;
  struct Row {
    uint32_t offset, location;
    // Index + 1 in inlined_calls, or 0.
    uint32_t call;
  };
  // Of which there is code. parent: as Row::call.
  struct InlinedCall {
    uint32_t location, parent;
  };
  struct LineSequence {
    uint32_t section, size;
    uint64_t offset;
    uint32_t subprogram;
    // Slice of rows.
    uint32_t first_row, num_rows;
    // Index of the first row after the prologue.
    uint32_t body_row;
    // Slice of variables.
    uint32_t first_variable, num_variables;
    // FunctionCode::has_cfa_places.
    bool has_cfa_places = false;
  };
  void addLines(const FunctionInfo &info, uint32_t text, uint64_t offset, const Func &f, const FunctionCode &code);
  uint32_t addInlinedCall(const Func &f, uint32_t call);
  void writeDebugInfo();
  void writeLineTable(uint32_t line_section, uint32_t strings);
  OwnedVec<Row> rows;
  OwnedVec<InlinedCall> inlined_calls;
  // By index in Func::inlined_calls of the last function: Row::call, or 0 if it is not known yet.
  OwnedVec<uint32_t> call_numbers;
  OwnedVec<LineSequence> sequences;
  // VariableInstance::loc is as Row::call.
  OwnedVec<VariablePlace> variables;
  // By index in ModuleInfo::files: the number in the line table.
  OwnedVec<uint32_t> file_number;

  ElfWriter elf;
  // By index in ModuleInfo::comdats; ~0 is none yet.
  OwnedVec<uint32_t> groups;
  uint32_t eh_frame = ~0u;
  // Offsets of the CIEs, by symbol of the personality function + 1.
  struct CIE {
    uint32_t personality, offset;
  };
  OwnedVec<CIE> cies;
  struct Reference {
    uint32_t symbol;
    Fixup target;
  };
  OwnedVec<Reference> references;
};
} // namespace lamvil
