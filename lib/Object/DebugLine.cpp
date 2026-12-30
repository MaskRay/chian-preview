//===- DebugLine.cpp - .debug_line and what refers to it ------------------===//
// The unit and its functions are the only entries of .debug_info: debuggers find
// source lines and names of functions, but no variables.
#include "Object/ElfObjectWriter.h"

using namespace lamvil;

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
  form_addr = 0x01,
  form_data2 = 0x05,
  form_data4 = 0x06,
  form_string = 0x08,
  form_udata = 0x0f,
  form_sec_offset = 0x17,
  form_flag_present = 0x19,
  form_data16 = 0x1e,
  form_line_strp = 0x1f,
  lnct_path = 1,
  lnct_directory_index = 2,
  lnct_md5 = 5,
  lns_copy = 1,
  lns_advance_pc = 2,
  lns_advance_line = 3,
  lns_set_file = 4,
  lns_set_column = 5,
  lns_negate_stmt = 6,
  lns_const_add_pc = 8,
  lns_set_prologue_end = 10,
  lne_end_sequence = 1,
  lne_set_address = 2,
  rle_start_length = 7,
  rle_end_of_list = 0,
  ut_compile = 1,
};
// Of the special opcodes, which advance both the line and the address.
constexpr int line_base = -5, line_range = 14, opcode_base = 13;

void ElfObjectWriter::addLines(const FunctionInfo &info, uint32_t text, uint64_t offset, const Func &f,
                               const FunctionCode &code) {
  if (info.subprogram == ~0u || !m.unit.dwarf_version)
    return;
  LineSequence s{text, code.bytes.size(), offset, info.subprogram, rows.size(), 0, 0};
  bool has_body = false;
  for (const CodeEvent &x : code.events) {
    if (x.kind != CodeEvent::Loc)
      continue;
    uint32_t loc = x.value;
    while (loc >= Func::first_inlined_loc)
      loc = f.inlined_locs[loc - Func::first_inlined_loc].loc;
    // Without a location, the code belongs to the line before.
    if (!loc || !m.locations[loc].line)
      continue;
    if (!has_body)
      s.body_row = rows.size();
    has_body = true;
    if (rows.size() != s.first_row && rows.back().offset == x.offset)
      rows.back().location = loc;
    else
      rows.push({x.offset, loc});
  }
  if (!has_body)
    s.body_row = ~0u;
  s.num_rows = rows.size() - s.first_row;
  sequences.push(s);
}

void ElfObjectWriter::writeLineTable(uint32_t line_section, uint32_t strings) {
  ByteWriter &out = section(line_section).content;
  auto line_string = [&](std::string_view s) {
    uint32_t offset = section(strings).content.size();
    section(strings).content.string(s);
    section(line_section).relocate(out.size(), ElfWriter::first_section_symbol + strings, offset, Reloc::Abs32);
    out.u32(0);
  };
  out.u32(0);
  out.u16(5);
  out.u8(8); // size of an address
  out.u8(0);
  uint32_t header_length = out.size();
  out.u32(0);
  out.u8(1); // smallest instruction
  out.u8(1); // operations per instruction
  out.u8(1); // rows are statements
  out.u8(line_base), out.u8(line_range), out.u8(opcode_base);
  for (uint8_t num_operands : {0, 1, 1, 1, 1, 0, 0, 0, 1, 0, 0, 1})
    out.u8(num_operands);

  // Directory 0 and file 0 are those of the unit.
  OwnedVec<uint32_t> file_order, file_number, dir_of, dirs;
  file_order.push(m.unit.file);
  for (uint32_t i = 0; i != m.files.size(); ++i)
    if (i != m.unit.file)
      file_order.push(i);
  file_number.assign(m.files.size(), 0);
  bool has_md5 = true;
  for (uint32_t i = 0; i != file_order.size(); ++i) {
    uint32_t n = file_order[i];
    file_number[n] = i;
    has_md5 &= m.files[n].has_md5;
    uint32_t d = 0;
    while (d != dirs.size() && m.files[dirs[d]].dir != m.files[n].dir)
      ++d;
    if (d == dirs.size())
      dirs.push(n);
    dir_of.push(d);
  }
  out.u8(1);
  out.uleb(lnct_path), out.uleb(form_line_strp);
  out.uleb(dirs.size());
  for (uint32_t n : dirs)
    line_string(m.files[n].dir);
  out.u8(has_md5 ? 3 : 2);
  out.uleb(lnct_path), out.uleb(form_line_strp);
  out.uleb(lnct_directory_index), out.uleb(form_udata);
  if (has_md5)
    out.uleb(lnct_md5), out.uleb(form_data16);
  out.uleb(file_order.size());
  for (uint32_t i = 0; i != file_order.size(); ++i) {
    line_string(m.files[file_order[i]].name);
    out.uleb(dir_of[i]);
    if (has_md5)
      out.append(m.files[file_order[i]].md5, 16);
  }
  out.set32(header_length, out.size() - header_length - 4);

  for (const LineSequence &s : sequences) {
    uint32_t address = 0, file = 1, line = 1, column = 0;
    bool is_stmt = true;
    out.u8(0), out.uleb(9), out.u8(lne_set_address);
    section(line_section).relocate(out.size(), ElfWriter::first_section_symbol + s.section, s.offset, Reloc::Abs64);
    out.u64(0);
    auto add_row = [&](uint32_t offset, uint32_t new_file, uint32_t new_line, uint32_t new_column) {
      if (new_file != file)
        out.u8(lns_set_file), out.uleb(file = new_file);
      if (new_column != column)
        out.u8(lns_set_column), out.uleb(column = new_column);
      // Debuggers stop where a new line begins.
      if (bool new_is_stmt = !address || new_line != line; new_is_stmt != is_stmt)
        out.u8(lns_negate_stmt), is_stmt = new_is_stmt;
      int64_t advance = int64_t(new_line) - line;
      if (advance < line_base || advance >= line_base + line_range) {
        out.u8(lns_advance_line), out.sleb(advance);
        advance = 0;
      }
      line = new_line;
      uint32_t delta = offset - address, opcode = advance - line_base + opcode_base;
      address = offset;
      constexpr uint32_t const_add = (255 - opcode_base) / line_range;
      if (opcode + delta * line_range > 255 && delta < 2 * const_add) {
        out.u8(lns_const_add_pc);
        delta -= const_add;
      }
      if (delta <= const_add && opcode + delta * line_range <= 255) {
        out.u8(opcode + delta * line_range);
      } else {
        out.u8(lns_advance_pc), out.uleb(delta);
        out.u8(opcode);
      }
    };
    const Subprogram &p = m.subprograms[s.subprogram];
    if (!s.num_rows || rows[s.first_row].offset)
      add_row(0, file_number[p.file], p.scope_line, 0);
    for (uint32_t i = s.first_row; i != s.first_row + s.num_rows; ++i) {
      const SourceLocation &loc = m.locations[rows[i].location];
      if (i == s.body_row)
        out.u8(lns_set_prologue_end);
      add_row(rows[i].offset, file_number[loc.file], loc.line, loc.column);
    }
    out.u8(lns_advance_pc), out.uleb(s.size - address);
    out.u8(0), out.uleb(1), out.u8(lne_end_sequence);
  }
  out.set32(0, out.size() - 4);

  // .debug_info numbers files in the same way.
  for (LineSequence &s : sequences)
    s.first_row = file_number[m.subprograms[s.subprogram].file];
}

void ElfObjectWriter::writeDebugInfo() {
  uint32_t line_strings = elf.getSection(".debug_line_str", SHT_PROGBITS, SHF_MERGE | SHF_STRINGS, 1);
  uint32_t lines = elf.getSection(".debug_line", SHT_PROGBITS, 0);
  uint32_t abbrevs = elf.getSection(".debug_abbrev", SHT_PROGBITS, 0);
  uint32_t ranges = elf.getSection(".debug_rnglists", SHT_PROGBITS, 0);
  uint32_t info = elf.getSection(".debug_info", SHT_PROGBITS, 0);
  writeLineTable(lines, line_strings);

  ByteWriter &a = section(abbrevs).content;
  auto abbreviation = [&](unsigned code, unsigned tag, bool has_children,
                          std::initializer_list<std::pair<uint8_t, uint8_t>> attributes) {
    a.uleb(code), a.uleb(tag), a.u8(has_children);
    for (auto [name, form] : attributes)
      a.uleb(name), a.uleb(form);
    a.u8(0), a.u8(0);
  };
  enum { unit_code = 1, function_code, static_function_code };
  abbreviation(unit_code, tag_compile_unit, true,
               {{at_producer, form_string},
                {at_language, form_data2},
                {at_name, form_string},
                {at_comp_dir, form_string},
                {at_stmt_list, form_sec_offset},
                {at_low_pc, form_addr},
                {at_ranges, form_sec_offset}});
  for (unsigned code : {function_code, static_function_code}) {
    abbreviation(code, tag_subprogram, false,
                 {{at_name, form_string},
                  {at_linkage_name, form_string},
                  {at_decl_file, form_udata},
                  {at_decl_line, form_udata},
                  {at_low_pc, form_addr},
                  {at_high_pc, form_data4}});
    if (code == function_code) {
      a.bytes.shrink(a.size() - 2);
      a.uleb(at_external), a.uleb(form_flag_present);
      a.u8(0), a.u8(0);
    }
  }
  a.u8(0);

  auto address = [&](uint32_t n, const LineSequence &s) {
    section(n).relocate(section(n).content.size(), ElfWriter::first_section_symbol + s.section, s.offset, Reloc::Abs64);
    section(n).content.u64(0);
  };
  ByteWriter &r = section(ranges).content;
  r.u32(0), r.u16(5), r.u8(8), r.u8(0), r.u32(0);
  uint32_t list = r.size();
  for (const LineSequence &s : sequences) {
    r.u8(rle_start_length);
    address(ranges, s);
    r.uleb(s.size);
  }
  r.u8(rle_end_of_list);
  r.set32(0, r.size() - 4);

  ByteWriter &d = section(info).content;
  auto offset_in = [&](uint32_t n, uint32_t offset) {
    section(info).relocate(d.size(), ElfWriter::first_section_symbol + n, offset, Reloc::Abs32);
    d.u32(0);
  };
  const SourceFile &file = m.files[m.unit.file];
  d.u32(0), d.u16(5), d.u8(ut_compile), d.u8(8);
  offset_in(abbrevs, 0);
  d.uleb(unit_code);
  d.string(m.unit.producer), d.u16(m.unit.language), d.string(file.name), d.string(file.dir);
  offset_in(lines, 0);
  d.u64(0);
  offset_in(ranges, list);
  for (const LineSequence &s : sequences) {
    const Subprogram &p = m.subprograms[s.subprogram];
    d.uleb(p.is_external ? function_code : static_function_code);
    d.string(p.name), d.string(p.linkage_name.empty() ? p.name : p.linkage_name);
    d.uleb(s.first_row), d.uleb(p.line);
    address(info, s);
    d.u32(s.size);
  }
  d.u8(0);
  d.set32(0, d.size() - 4);
}
