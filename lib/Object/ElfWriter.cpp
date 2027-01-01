//===- ElfWriter.cpp - Sections, symbols and relocations ------------------===//
#include "Object/ElfWriter.h"

using namespace lamvil;

static void writeNops(ByteWriter &out, uint32_t n) {
  static constexpr uint32_t max_size = 10;
  static constexpr uint8_t nops[max_size][max_size] = {
      {0x90},
      {0x66, 0x90},
      {0x0f, 0x1f, 0x00},
      {0x0f, 0x1f, 0x40, 0x00},
      {0x0f, 0x1f, 0x44, 0x00, 0x00},
      {0x66, 0x0f, 0x1f, 0x44, 0x00, 0x00},
      {0x0f, 0x1f, 0x80, 0x00, 0x00, 0x00, 0x00},
      {0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00},
      {0x66, 0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00},
      {0x66, 0x2e, 0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00},
  };
  // Prefixes make a nop of up to 15 bytes.
  while (n) {
    uint32_t size = std::min(n, 15u), prefixes = size > max_size ? size - max_size : 0;
    out.fill(prefixes, 0x66);
    out.append(nops[size - prefixes - 1], size - prefixes);
    n -= size;
  }
}

uint64_t ElfWriter::Section::begin(unsigned log2_align) {
  uint32_t a = 1u << log2_align;
  align = std::max(align, a);
  if (type == SHT_NOBITS)
    return nobits_size = (nobits_size + a - 1) & -uint64_t(a);
  if (flags & SHF_EXECINSTR)
    writeNops(content, -content.size() & (a - 1));
  else
    content.align(a);
  return content.size();
}

uint32_t ElfWriter::addString(std::string_view s) {
  if (s.empty())
    return 0;
  uint32_t offset = strings.size();
  strings.string(s);
  return offset;
}

// The name of the section with relocations contains the others.
uint32_t ElfWriter::addSection(std::string_view prefix, std::string_view name, uint32_t type, uint64_t flags,
                               uint32_t entry_size, uint32_t group, uint32_t *name_offset) {
  Section &s = sections.emplace_back();
  strings.append(".rela", 5);
  s.name = strings.size();
  strings.append(prefix.data(), prefix.size());
  if (!name.empty())
    strings.u8('.');
  if (name_offset)
    *name_offset = strings.size();
  strings.string(name);
  s.type = type, s.flags = flags, s.entry_size = entry_size, s.group = group;
  return sections.size() - 1;
}

uint32_t ElfWriter::getSection(std::string_view name, uint32_t type, uint64_t flags, uint32_t entry_size,
                               uint32_t group) {
  std::string key(name);
  for (uint64_t x : {uint64_t(type), flags, uint64_t(entry_size), uint64_t(group)})
    key.append(reinterpret_cast<const char *>(&x), sizeof(x));
  auto [it, is_new] = section_ids.try_emplace(std::move(key), sections.size());
  if (is_new)
    addSection(name, "", type, flags, entry_size, group);
  return it->second;
}

// Applies the relocations against local symbols of the same section.
void ElfWriter::resolve(uint32_t n) {
  Section &s = sections[n];
  uint32_t kept = 0;
  for (const Fixup &x : s.relocs) {
    if (x.symbol < first_section_symbol && (x.type == Reloc::PC32 || x.type == Reloc::PLT32)) {
      const Symbol &target = symbols[x.symbol];
      if (target.section == n && (isLocal(target) || target.is_bound_locally) && target.type != STT_GNU_IFUNC) {
        s.content.set32(x.offset, target.value + x.addend - x.offset);
        continue;
      }
    }
    s.relocs[kept++] = x;
  }
  s.relocs.shrink(kept);
}

void ElfWriter::useSectionSymbol(Fixup &x) const {
  if (x.symbol >= first_section_symbol)
    return;
  const Symbol &s = symbols[x.symbol];
  // GOT entries and TLS need a symbol.
  bool is_pc_relative = x.type == Reloc::PC32 || x.type == Reloc::PLT32;
  if (!is_pc_relative && x.type != Reloc::Abs64 && x.type != Reloc::Abs32 && x.type != Reloc::Abs32S)
    return;
  if (!(isLocal(s) || (s.is_bound_locally && is_pc_relative)) || s.section >= common || s.type == STT_GNU_IFUNC ||
      s.type == STT_TLS)
    return;
  // The linker looks up the piece at the offset, to which the bias of a
  // PC-relative relocation does not belong.
  if ((sections[s.section].flags & SHF_MERGE) && x.addend)
    return;
  x.symbol = first_section_symbol + s.section;
  x.addend += s.value;
}

ByteWriter ElfWriter::write(std::string_view source_name) {
  // The strings of these come first, as the string table must be complete.
  uint32_t strtab_name = addString(".strtab"), symtab_name = addString(".symtab"), group_name = addString(".group");
  uint32_t shndx_name = addString(".symtab_shndx"), file_name = addString(source_name);

  OwnedVec<uint8_t> is_used, is_section_used;
  is_used.assign(symbols.size(), false);
  is_section_used.assign(sections.size(), false);
  for (uint32_t i = 0; i != sections.size(); ++i) {
    resolve(i);
    for (Fixup &x : sections[i].relocs) {
      useSectionSymbol(x);
      if (x.symbol >= first_section_symbol)
        is_section_used[x.symbol - first_section_symbol] = true;
      else
        is_used[x.symbol] = true;
    }
  }
  // Header 1 is the string table. A group precedes its members.
  OwnedVec<uint32_t> header_of;
  uint32_t num_headers = 2;
  for (const Section &s : sections) {
    if (s.group != ~0u && !groups[s.group].header)
      groups[s.group].header = num_headers++;
    header_of.push(num_headers);
    num_headers += s.relocs.empty() ? 1 : 2;
    if (s.group != ~0u)
      groups[s.group].num_members += s.relocs.empty() ? 1 : 2;
  }
  uint32_t symtab_header = num_headers++;
  // Local symbols come first.
  OwnedVec<Elf64_Sym> symtab;
  OwnedVec<uint32_t> long_sections, symbol_index, section_symbol_index;
  bool has_long_sections = false;
  // `section` is the number of a header, or a reserved one negated: a header can have the same number.
  auto add_symbol = [&](uint32_t name, unsigned info, unsigned other, int32_t section, uint64_t value, uint64_t size) {
    bool is_long = section >= int(SHN_LORESERVE);
    section = std::abs(section);
    has_long_sections |= is_long;
    symtab.push({name, uint8_t(info), uint8_t(other), uint16_t(is_long ? SHN_XINDEX : section), value, size});
    long_sections.push(is_long ? section : 0);
    return symtab.size() - 1;
  };
  add_symbol(0, 0, 0, SHN_UNDEF, 0, 0);
  if (file_name)
    add_symbol(file_name, ELF64_ST_INFO(STB_LOCAL, STT_FILE), 0, -int(SHN_ABS), 0, 0);
  section_symbol_index.assign(sections.size(), 0);
  for (uint32_t i = 0; i != sections.size(); ++i)
    if (is_section_used[i])
      section_symbol_index[i] = add_symbol(0, ELF64_ST_INFO(STB_LOCAL, STT_SECTION), 0, header_of[i], 0, 0);
  symbol_index.assign(symbols.size(), 0);
  // A group whose name is no symbol gets a local one.
  for (Group &g : groups) {
    const Symbol &s = symbols[g.symbol];
    if (g.header && s.section == undefined && !is_used[g.symbol])
      symbol_index[g.symbol] = add_symbol(s.name, 0, 0, g.header, 0, 0);
  }
  auto add_symbols = [&](bool is_local) {
    for (uint32_t i = 0; i != symbols.size(); ++i) {
      const Symbol &s = symbols[i];
      if (isLocal(s) != is_local || (!is_used[i] && !s.is_required && (s.section == undefined || s.is_private)))
        continue;
      int32_t section = s.section == undefined ? SHN_UNDEF
                        : s.section == common  ? -int(SHN_COMMON)
                                               : header_of[s.section];
      symbol_index[i] = add_symbol(s.name, ELF64_ST_INFO(s.binding, s.type), s.visibility, section, s.value, s.size);
    }
  };
  add_symbols(/*is_local=*/true);
  uint32_t num_locals = symtab.size();
  add_symbols(/*is_local=*/false);

  uint32_t shndx_header = has_long_sections ? num_headers++ : 0;
  OwnedVec<Elf64_Shdr> headers;
  headers.assign(num_headers, {});
  ByteWriter out;
  uint64_t size = sizeof(Elf64_Ehdr) + strings.size() + 8 + symtab.size() * sizeof(Elf64_Sym) +
                  num_headers * (sizeof(Elf64_Shdr) + 16);
  for (const Section &s : sections)
    size += s.content.size() + s.align + s.relocs.size() * sizeof(Elf64_Rela) + 8;
  // One allocation for all.
  out.bytes.extend(size);
  out.bytes.clear();
  out.fill(sizeof(Elf64_Ehdr));
  auto add_content = [&](uint32_t header, Elf64_Shdr h, const void *data, uint64_t size) {
    out.align(h.sh_addralign);
    h.sh_offset = out.size();
    h.sh_size = size;
    out.append(data, size);
    headers[header] = h;
  };
  std::vector<OwnedVec<uint32_t>> members(groups.size());
  for (uint32_t i = 0; i != groups.size(); ++i)
    members[i].push(groups[i].is_comdat ? GRP_COMDAT : 0);
  OwnedVec<Elf64_Rela> relas;
  for (uint32_t i = 0; i != sections.size(); ++i) {
    Section &s = sections[i];
    uint32_t header = header_of[i];
    Elf64_Shdr h{};
    h.sh_name = s.name, h.sh_type = s.type, h.sh_addralign = s.align, h.sh_entsize = s.entry_size;
    h.sh_flags = s.flags | (s.group != ~0u ? SHF_GROUP : 0);
    h.sh_link = s.linked_to != ~0u ? header_of[s.linked_to] : 0;
    add_content(header, h, s.content.bytes.begin(), s.content.size());
    if (s.type == SHT_NOBITS)
      headers[header].sh_size = s.nobits_size;
    if (s.group != ~0u)
      members[s.group].push(header);
    if (s.relocs.empty())
      continue;
    relas.clear();
    for (const Fixup &x : s.relocs) {
      uint32_t symbol = x.symbol >= first_section_symbol ? section_symbol_index[x.symbol - first_section_symbol]
                                                         : symbol_index[x.symbol];
      relas.push({x.offset, ELF64_R_INFO(uint64_t(symbol), uint32_t(x.type)), x.addend});
    }
    h.sh_name = s.name - 5, h.sh_type = SHT_RELA, h.sh_addralign = 8, h.sh_entsize = sizeof(Elf64_Rela);
    h.sh_flags = SHF_INFO_LINK | (h.sh_flags & SHF_GROUP), h.sh_link = symtab_header, h.sh_info = header;
    add_content(header + 1, h, relas.begin(), relas.size() * sizeof(Elf64_Rela));
    if (s.group != ~0u)
      members[s.group].push(header + 1);
  }
  for (uint32_t i = 0; i != groups.size(); ++i)
    if (groups[i].header) {
      Elf64_Shdr h{};
      h.sh_name = group_name, h.sh_type = SHT_GROUP, h.sh_addralign = 4, h.sh_entsize = 4;
      h.sh_link = symtab_header, h.sh_info = symbol_index[groups[i].symbol];
      add_content(groups[i].header, h, members[i].begin(), members[i].size() * 4);
    }
  Elf64_Shdr h{};
  h.sh_name = symtab_name, h.sh_type = SHT_SYMTAB, h.sh_addralign = 8, h.sh_entsize = sizeof(Elf64_Sym);
  h.sh_link = 1, h.sh_info = num_locals;
  add_content(symtab_header, h, symtab.begin(), symtab.size() * sizeof(Elf64_Sym));
  if (has_long_sections) {
    h = {};
    h.sh_name = shndx_name, h.sh_type = SHT_SYMTAB_SHNDX, h.sh_addralign = 4, h.sh_entsize = 4;
    h.sh_link = symtab_header;
    add_content(shndx_header, h, long_sections.begin(), long_sections.size() * 4);
  }
  h = {};
  h.sh_name = strtab_name, h.sh_type = SHT_STRTAB, h.sh_addralign = 1;
  add_content(1, h, strings.bytes.begin(), strings.size());

  out.align(8);
  Elf64_Ehdr e{};
  memcpy(e.e_ident, ELFMAG, SELFMAG);
  e.e_ident[EI_CLASS] = ELFCLASS64, e.e_ident[EI_DATA] = ELFDATA2LSB, e.e_ident[EI_VERSION] = EV_CURRENT;
  bool is_gnu =
      std::any_of(symbols.begin(), symbols.end(), [](const Symbol &s) { return s.type == STT_GNU_IFUNC; }) ||
      std::any_of(sections.begin(), sections.end(), [](const Section &s) { return s.flags & SHF_GNU_RETAIN; });
  e.e_ident[EI_OSABI] = is_gnu ? ELFOSABI_GNU : ELFOSABI_NONE;
  e.e_type = ET_REL, e.e_machine = EM_X86_64, e.e_version = EV_CURRENT;
  e.e_shoff = out.size(), e.e_ehsize = sizeof(Elf64_Ehdr), e.e_shentsize = sizeof(Elf64_Shdr);
  // Larger numbers are in header 0.
  bool is_large = num_headers >= SHN_LORESERVE;
  e.e_shnum = is_large ? 0 : num_headers, e.e_shstrndx = 1;
  if (is_large)
    headers[0].sh_size = num_headers;
  memcpy(out.bytes.begin(), &e, sizeof(e));
  out.append(headers.begin(), headers.size() * sizeof(Elf64_Shdr));
  return out;
}
