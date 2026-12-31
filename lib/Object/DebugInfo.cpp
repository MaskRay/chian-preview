//===- DebugInfo.cpp - .debug_info and what it refers to -------------------===//
#include "Object/ElfObjectWriter.h"
#include "Support/Containers.h"

namespace lamvil {
// Names and numbers of DWARF 5.
enum : uint8_t {
  tag_compile_unit = 0x11,
  tag_subprogram = 0x2e,
  at_name = 0x03,
  at_stmt_list = 0x10,
  at_low_pc = 0x11,
  at_high_pc = 0x12,
  at_language = 0x13,
  at_comp_dir = 0x1b,
  at_producer = 0x25,
  at_decl_file = 0x3a,
  at_decl_line = 0x3b,
  at_external = 0x3f,
  at_ranges = 0x55,
  at_linkage_name = 0x6e,
  at_addr_base = 0x73,
  form_addr = 0x01,
  form_data2 = 0x05,
  form_string = 0x08,
  form_udata = 0x0f,
  form_sec_offset = 0x17,
  form_flag_present = 0x19,
  form_addrx = 0x1b,
  rle_end_of_list = 0,
  rle_startx_length = 3,
  ut_compile = 1,
};

namespace {
// Writes the entries of .debug_info. Those with the same attributes and forms share an abbreviation.
class DebugInfoWriter {
  ElfWriter::Section &info;
  ByteWriter &abbrevs;
  // The abbreviation of the current entry without its number and end, and the values of the attributes.
  ByteWriter shape, values;
  // Fixup::offset is one in `values`.
  SmallVector<Fixup, 2> value_relocs;
  std::unordered_map<std::string, uint32_t> codes;

  ByteWriter &add(uint16_t attribute, uint8_t form) {
    shape.uleb(attribute), shape.uleb(form);
    return values;
  }

public:
  DebugInfoWriter(ElfWriter::Section &info, ByteWriter &abbrevs) : info(info), abbrevs(abbrevs) {}

  void begin(uint8_t tag, bool has_children) {
    shape.bytes.clear(), values.bytes.clear();
    shape.uleb(tag), shape.u8(has_children);
    value_relocs.clear();
  }
  void string(uint16_t attribute, std::string_view s) { add(attribute, form_string).string(s); }
  void number(uint16_t attribute, uint64_t v) { add(attribute, form_udata).uleb(v); }
  void data2(uint16_t attribute, uint16_t v) { add(attribute, form_data2).u16(v); }
  void flag(uint16_t attribute) { add(attribute, form_flag_present); }
  // `index`: in .debug_addr.
  void address(uint16_t attribute, uint32_t index) { add(attribute, form_addrx).uleb(index); }
  void noAddress(uint16_t attribute) { add(attribute, form_addr).u64(0); }
  void sectionOffset(uint16_t attribute, uint32_t section, uint32_t offset) {
    ByteWriter &out = add(attribute, form_sec_offset);
    value_relocs.push_back({out.size(), ElfWriter::first_section_symbol + section, offset, Reloc::Abs32});
    out.u32(0);
  }
  void end() {
    const std::string key(reinterpret_cast<const char *>(shape.bytes.begin()), shape.size());
    auto [it, is_new] = codes.try_emplace(key, codes.size() + 1);
    if (is_new) {
      abbrevs.uleb(it->second);
      abbrevs.append(shape.bytes.begin(), shape.size());
      abbrevs.u16(0);
    }
    ByteWriter &out = info.content;
    out.uleb(it->second);
    for (const Fixup &x : value_relocs)
      info.relocate(out.size() + x.offset, x.symbol, x.addend, x.type);
    out.append(values.bytes.begin(), values.size());
  }
  // After the last child of an entry.
  void endChildren() { info.content.u8(0); }
};
} // namespace

void ElfObjectWriter::writeDebugInfo() {
  // All sections first: a new one moves the others.
  const uint32_t line_strings = elf.getSection(".debug_line_str", SHT_PROGBITS, SHF_MERGE | SHF_STRINGS, 1);
  const uint32_t lines = elf.getSection(".debug_line", SHT_PROGBITS, 0);
  const uint32_t abbrevs = elf.getSection(".debug_abbrev", SHT_PROGBITS, 0);
  const uint32_t ranges = elf.getSection(".debug_rnglists", SHT_PROGBITS, 0);
  const uint32_t addresses = elf.getSection(".debug_addr", SHT_PROGBITS, 0);
  const uint32_t info = elf.getSection(".debug_info", SHT_PROGBITS, 0);
  writeLineTable(lines, line_strings);

  // Function i of `sequences` has address i.
  ByteWriter &a = section(addresses).content;
  a.u32(0), a.u16(5), a.u8(8), a.u8(0);
  const uint32_t address_base = a.size();
  for (const LineSequence &s : sequences) {
    section(addresses).relocate(a.size(), ElfWriter::first_section_symbol + s.section, s.offset, Reloc::Abs64);
    a.u64(0);
  }
  a.set32(0, a.size() - 4);

  ByteWriter &r = section(ranges).content;
  r.u32(0), r.u16(5), r.u8(8), r.u8(0), r.u32(0);
  const uint32_t unit_ranges = r.size();
  for (uint32_t i = 0; i != sequences.size(); ++i)
    r.u8(rle_startx_length), r.uleb(i), r.uleb(sequences[i].size);
  r.u8(rle_end_of_list);
  r.set32(0, r.size() - 4);

  ByteWriter &d = section(info).content;
  d.u32(0), d.u16(5), d.u8(ut_compile), d.u8(8);
  section(info).relocate(d.size(), ElfWriter::first_section_symbol + abbrevs, 0, Reloc::Abs32);
  d.u32(0);
  DebugInfoWriter w(section(info), section(abbrevs).content);
  const SourceFile &file = m.files[m.unit.file];
  w.begin(tag_compile_unit, /*has_children=*/true);
  w.string(at_producer, m.unit.producer);
  w.data2(at_language, m.unit.language);
  w.string(at_name, file.name);
  w.string(at_comp_dir, file.dir);
  w.sectionOffset(at_stmt_list, lines, 0);
  // Before the first attribute that is an index.
  w.sectionOffset(at_addr_base, addresses, address_base);
  w.noAddress(at_low_pc);
  w.sectionOffset(at_ranges, ranges, unit_ranges);
  w.end();
  for (uint32_t i = 0; i != sequences.size(); ++i) {
    const LineSequence &s = sequences[i];
    const Subprogram &p = m.subprograms[s.subprogram];
    w.begin(tag_subprogram, /*has_children=*/false);
    w.string(at_name, p.name);
    if (!p.linkage_name.empty())
      w.string(at_linkage_name, p.linkage_name);
    w.number(at_decl_file, s.first_row);
    w.number(at_decl_line, p.line);
    w.address(at_low_pc, i);
    w.number(at_high_pc, s.size);
    if (p.is_external)
      w.flag(at_external);
    w.end();
  }
  w.endChildren();
  section(abbrevs).content.u8(0);
  d.set32(0, d.size() - 4);
}
} // namespace lamvil
