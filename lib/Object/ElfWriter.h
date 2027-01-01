//===- ElfWriter.h - Sections, symbols and relocations ----------*- C++ -*-===//
#pragma once

#include "CodeGen/CodeBuffer.h"
#include "Object/Elf.h"
#include "Support/ByteWriter.h"
#include <string>
#include <unordered_map>
#include <vector>

namespace lamvil {
// A relocatable file for x86-64.
class ElfWriter {
public:
  struct Section {
    // Offset in the string table.
    uint32_t name = 0;
    uint32_t type = SHT_PROGBITS;
    uint64_t flags = 0;
    uint32_t align = 1, entry_size = 0;
    // Index in groups, or ~0.
    uint32_t group = ~0u;
    // With SHF_LINK_ORDER, the section whose place determines the place of this one.
    uint32_t linked_to = ~0u;
    // SHT_NOBITS has a size, and no bytes.
    ByteWriter content;
    uint64_t nobits_size = 0;
    // Fixup::symbol is an index in symbols, or first_section_symbol + a section.
    OwnedVec<Fixup> relocs;

    // Starts an object of 2^log2_align alignment; returns its offset. Padding in
    // code is nops.
    uint64_t begin(unsigned log2_align);
    void relocate(uint64_t offset, uint32_t symbol, int64_t addend, Reloc type) {
      relocs.push({uint32_t(offset), symbol, addend, type});
    }
  };
  struct Symbol {
    // Offset in the string table; 0 if it is not there yet.
    uint32_t name = 0;
    // Index of a section, or one of these.
    uint32_t section = undefined;
    uint64_t value = 0, size = 0;
    uint8_t binding = STB_GLOBAL, type = STT_NOTYPE, visibility = STV_DEFAULT;
    // A local symbol that is only in the file if a relocation needs it.
    bool is_private = false;
    // In the file without a definition or a reference.
    bool is_required = false;
    // PC-relative references go to the definition in this file.
    bool is_bound_locally = false;
  };
  static constexpr uint32_t undefined = ~0u, common = ~1u;
  static constexpr uint32_t first_section_symbol = 1u << 31;

  ElfWriter() { strings.u8(0); }
  std::vector<Section> sections;
  OwnedVec<Symbol> symbols;

  uint32_t addString(std::string_view s);
  // The section with these properties, which is created if there is none.
  uint32_t getSection(std::string_view name, uint32_t type, uint64_t flags, uint32_t entry_size = 0,
                      uint32_t group = ~0u);
  // A new section <prefix>.<name>. `name_offset` is set to the string `name`.
  uint32_t addSection(std::string_view prefix, std::string_view name, uint32_t type, uint64_t flags,
                      uint32_t entry_size, uint32_t group, uint32_t *name_offset = nullptr);
  // `symbol`: its name identifies the group.
  uint32_t addGroup(uint32_t symbol, bool is_comdat) { return groups.push({symbol, is_comdat, 0, 0}); }
  // The complete file.
  ByteWriter write(std::string_view source_name);

private:
  friend class AsmWriter;
  struct Group {
    uint32_t symbol;
    bool is_comdat;
    // The section header and the members, set by write().
    uint32_t header, num_members;
  };
  bool isLocal(const Symbol &s) const { return s.binding == STB_LOCAL; }
  void resolve(uint32_t section);
  // What a relocation refers to: section symbols replace local symbols.
  void useSectionSymbol(Fixup &x) const;

  ByteWriter strings;
  OwnedVec<Group> groups;
  std::unordered_map<std::string, uint32_t> section_ids;
};
} // namespace lamvil
