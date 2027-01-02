//===- ElfObjectWriter.h - The ELF file of a module for x86-64 --*- C++ -*-===//
#pragma once

#include "Object/ElfWriter.h"
#include "Object/ObjectWriter.h"

namespace lamvil {
class ElfObjectWriter : public ObjectWriter {
public:
  ElfObjectWriter(ModuleInfo &m, const ObjectOptions &options);
  void addFunction(const Definition &d, const Func &f, FunctionCode &code) override;
  ByteWriter finish(std::string &error) override;

protected:
  using Section = ElfWriter::Section;
  Section &section(uint32_t n) { return elf.sections[n]; }
  // Section and offset of the exception table of a function.
  struct Place {
    uint32_t section, offset;
  };
  // A pointer to `symbol` in writable memory, for a reference from read-only
  // memory: a symbol and an offset.
  Fixup indirectReference(uint32_t symbol);
  // Adds everything that is no function.
  void complete(std::string &error);

  ElfWriter elf;
  // .eh_frame, or .debug_frame with ModuleInfo::has_debug_frame.
  uint32_t eh_frame = ~0u;

private:
  void syncSymbols();
  uint32_t groupOf(uint32_t comdat);
  uint32_t textSection(const Definition &d);
  // Adds the jump tables of the function at `offset` of `text`, for which it
  // returns the section. `places`: gets the offsets.
  uint32_t addJumpTables(const Definition &d, const FunctionCode &code, uint32_t text, uint64_t offset,
                         OwnedVec<uint64_t> &places);
  // Adds the address of the nops at `offset` of `text` to the section __patchable_function_entries for `text`.
  void addPatchableEntry(uint32_t text, uint64_t offset, uint32_t group);
  uint32_t dataSection(const Definition &d);
  uint32_t addDefinition(const Definition &d, uint32_t section, uint64_t offset, uint64_t size);
  void addVariable(const Definition &d);
  void addAlias(const Definition &d, std::string &error);
  void addConstants();
  void addStructors();
  void addDataRelocs(uint32_t section, uint64_t offset, std::span<const DataReloc> relocs);

  // Unwinding.
  Place addExceptionTable(const Definition &d, const FunctionCode &code);
  uint32_t cieFor(uint32_t personality);
  // `table`: null if the function has none.
  void addFrame(const FunctionInfo &info, uint32_t text, uint64_t offset, const FunctionCode &code, const Place *table);

  void addDebugSections();
  void addAssembly(std::string &error);

  // What the assembly in a function at `offset` of `section`, or outside of functions, adds to the file.
  struct Assembly {
    AsmExtras extras{};
    // Relocations of the code that refer to `extras`.
    OwnedVec<Fixup> fixups{};
    uint32_t section = 0;
    uint64_t offset = 0;
  };
  std::vector<Assembly> assembly;
  // By index in ModuleInfo::comdats; ~0 is none yet.
  OwnedVec<uint32_t> groups;
  // By text section: its __patchable_function_entries, or ~0.
  OwnedVec<uint32_t> entry_sections;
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
