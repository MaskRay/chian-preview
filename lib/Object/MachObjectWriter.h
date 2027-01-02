//===- MachObjectWriter.h - The Mach-O file of a module for arm64 -*- C++ -*-=//
#pragma once

#include "Object/ObjectWriter.h"

namespace lamvil {
class MachObjectWriter final : public ObjectWriter {
public:
  MachObjectWriter(ModuleInfo &m, const ObjectOptions &options) : ObjectWriter(m, options) {}
  void addFunction(const Definition &d, const Func &f, FunctionCode &code) override;
  ByteWriter finish(std::string &error) override;

private:
  struct Section {
    std::string segment, name;
    uint32_t flags;
    // Log2.
    uint32_t align = 0;
    ByteWriter content;
    // Of a section without bytes in the file.
    uint64_t zero_size = 0;
    // Fixup::symbol is an index in ModuleInfo::symbols, or first_local_symbol plus one in locals.
    OwnedVec<Fixup> relocs;
    // The address and the number, set by finish().
    uint64_t address = 0;
    uint32_t number = 0;

    bool isZero() const;
    uint64_t begin(unsigned log2_align);
    void relocate(uint64_t offset, uint32_t symbol, int64_t addend, Reloc type) {
      relocs.push({uint32_t(offset), symbol, addend, type});
    }
  };
  struct Symbol {
    uint32_t section = undefined;
    uint64_t value = 0;
    // The linker keeps it.
    bool is_retained = false;
    // It is another name for a place in an object.
    bool is_alternative = false;
    // Common: log2.
    uint8_t align = 0;
  };
  // Symbols that the module does not have. The section may be `undefined`.
  struct LocalSymbol {
    std::string name;
    uint32_t section;
    uint64_t value;
  };
  static constexpr uint32_t undefined = ~0u, common = ~1u;
  static constexpr uint32_t first_local_symbol = 1u << 31;

  Section &section(uint32_t n) { return sections[n]; }
  uint32_t getSection(std::string_view segment, std::string_view name, uint32_t flags);
  uint32_t customSection(std::string_view name, bool is_text);
  uint32_t dataSection(const Definition &d);
  Symbol &symbol(uint32_t n);
  uint32_t addLocal(std::string name, uint32_t section, uint64_t value);
  // The symbols of the tables are the next local ones.
  void addJumpTables(const Definition &d, const FunctionCode &code);
  uint64_t addData(uint32_t section, const Definition &d);
  void addVariable(const Definition &d);
  void addAlias(const Definition &d);
  void addConstants();
  void addStructors();
  void addDebugSections();
  std::string nameOf(uint32_t symbol) const;
  ByteWriter write();

  std::vector<Section> sections;
  OwnedVec<Symbol> symbols;
  std::vector<LocalSymbol> locals;
  uint32_t num_exception_tables = 0, num_jump_tables = 0;
  // The symbol of the function of the dynamic linker that descriptors of thread-local variables begin with, or 0.
  uint32_t tlv_bootstrap = 0;
  std::string error;
};
} // namespace lamvil
