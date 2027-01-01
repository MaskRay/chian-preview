//===- DebugWriter.h - The DWARF sections of a module -----------*- C++ -*-===//
#pragma once

#include "CodeGen/MachineCode.h"
#include "IR/IR.h"
#include "Support/ByteWriter.h"
#include <array>

namespace lamvil {
// Collects the lines, inlined calls and variables of functions. What it writes does not depend on the object format.
class DebugWriter {
public:
  enum SectionId : uint32_t { LineStr, Line, Abbrev, RngLists, LocLists, Addr, Info, num_sections };
  // Without the prefix ".debug_" or "__debug_".
  static constexpr std::string_view names[] = {"line_str", "line", "abbrev", "rnglists", "loclists", "addr", "info"};
  struct Section {
    ByteWriter content;
    // Those of type Abs32 are offsets in section `symbol`. All others refer to what an object file has: a function as
    // addFunction() got it, or an index in ModuleInfo::symbols.
    OwnedVec<Fixup> relocs;
    void relocate(uint32_t symbol, int64_t addend, Reloc type) { relocs.push({content.size(), symbol, addend, type}); }
  };

  explicit DebugWriter(ModuleInfo &m) : m(m) {}
  // The code of `f` begins at `symbol` + `addend`.
  void addFunction(const FunctionInfo &info, uint32_t symbol, uint64_t addend, const Func &f, const FunctionCode &code);
  // Fills the sections. One without contents is not needed.
  void write();
  std::array<Section, num_sections> sections;

private:
  friend class AsmWriter;
  friend class DebugInfoWriter;
  struct Row {
    uint32_t offset, location;
    // Index + 1 in inlined_calls, or 0.
    uint32_t call;
    // InlinedLoc::other_loc.
    uint32_t other_location;
  };
  // Of which there is code. parent: as Row::call.
  struct InlinedCall {
    uint32_t location, parent;
    // The offset where it begins, or ~0 if its code is in one block.
    uint32_t entry = ~0u;
  };
  struct LineSequence {
    uint32_t symbol, size;
    uint64_t addend;
    uint32_t subprogram;
    // Slice of rows.
    uint32_t first_row, num_rows;
    // Index of the first row after the prologue.
    uint32_t body_row;
    // Slice of variables.
    uint32_t first_variable, num_variables;
    // Slice of calls.
    uint32_t first_call, num_calls;
    // Index in ModuleInfo::functions.
    uint32_t function;
    // FunctionCode::has_cfa_places.
    bool has_cfa_places = false;
  };
  uint32_t addInlinedCall(const Func &f, uint32_t call);
  void writeLineTable();

  ModuleInfo &m;
  OwnedVec<Row> rows;
  OwnedVec<InlinedCall> inlined_calls;
  // By index in Func::inlined_calls of the last function: Row::call, or 0 if it is not known yet.
  OwnedVec<uint32_t> call_numbers;
  OwnedVec<LineSequence> sequences;
  // VariableInstance::loc is as Row::call.
  OwnedVec<VariablePlace> variables;
  // CallSite::first_argument is in call_arguments here.
  OwnedVec<CallSite> calls;
  OwnedVec<CallArgument> call_arguments;
  // By index in ModuleInfo::files: the number in the line table.
  OwnedVec<uint32_t> file_number;
};
} // namespace lamvil
