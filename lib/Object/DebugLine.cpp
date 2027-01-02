//===- DebugLine.cpp - .debug_line -----------------------------------------===//
#include "Object/DebugWriter.h"

using namespace lamvil;

// Names and numbers of DWARF 4 and 5.
enum : uint8_t {
  form_udata = 0x0f,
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
};
// Of the special opcodes, which advance both the line and the address.
constexpr int line_base = -5, line_range = 14, opcode_base = 13;

// Returns Row::call.
uint32_t DebugWriter::addInlinedCall(const Func &f, uint32_t call) {
  if (uint32_t number = call_numbers[call])
    return number;
  const InlinedLoc l = f.getInlinedLoc(f.inlined_calls[call]);
  const InlinedCall c{l.loc, l.call == ~0u ? 0 : addInlinedCall(f, l.call)};
  return call_numbers[call] = inlined_calls.push(c) + 1;
}

void DebugWriter::addFunction(const FunctionInfo &info, uint32_t symbol, uint64_t addend, const Func &f,
                              const FunctionCode &code) {
  if (info.subprogram == ~0u || !m.unit.dwarf_version)
    return;
  LineSequence s{symbol,
                 code.bytes.size(),
                 addend,
                 info.subprogram,
                 rows.size(),
                 0,
                 0,
                 variables.size(),
                 code.variables.size(),
                 calls.size(),
                 code.calls.size(),
                 uint32_t(&info - m.functions.begin())};
  s.has_cfa_places = code.has_cfa_places;
  call_numbers.assign(f.inlined_calls.size(), 0);
  for (VariablePlace v : code.variables) {
    uint32_t &loc = v.variable.loc;
    loc = loc < Func::first_inlined_loc ? 0 : addInlinedCall(f, f.getInlinedLoc(loc).call);
    variables.push(v);
  }
  for (CallSite c : code.calls) {
    c.first_argument += call_arguments.size();
    calls.push(c);
  }
  call_arguments.append(code.call_arguments.slice(0, code.call_arguments.size()));
  bool has_body = false;
  InlinedLoc l{};
  // The inlined calls that begin at `entry_block` or behind it.
  OwnedVec<uint32_t> entered;
  uint32_t entry_block = 0;
  auto find_entries = [&](uint32_t offset) {
    for (uint32_t i = entered.size(); i--;) {
      uint32_t call = l.call;
      while (call != ~0u && call != entered[i])
        call = f.getInlinedLoc(f.inlined_calls[call]).call;
      if (call != ~0u)
        inlined_calls[addInlinedCall(f, call) - 1].entry = offset, entered[i] = entered.back(), entered.pop();
    }
  };
  for (const CodeEvent &x : code.events) {
    if (x.kind == CodeEvent::InlinedCallEntry) {
      if (std::exchange(entry_block, x.offset) != x.offset)
        entered.clear();
      entered.push(x.value);
      find_entries(x.offset);
      continue;
    }
    if (x.kind != CodeEvent::Loc && x.kind != CodeEvent::OtherLoc)
      continue;
    l = x.kind == CodeEvent::Loc ? f.getInlinedLoc(x.value) : f.mergeLoc(l, x.value);
    // Without a location, the code belongs to the line before.
    if (!l.loc || !m.locations[l.loc].line)
      continue;
    if (!has_body)
      s.body_row = rows.size();
    has_body = true;
    if (rows.size() == s.first_row || rows.back().offset != x.offset)
      rows.push({});
    rows.back() = {x.offset, l.loc, l.call == ~0u ? 0 : addInlinedCall(f, l.call), l.other_loc};
    find_entries(x.offset);
  }
  if (!has_body)
    s.body_row = ~0u;
  s.num_rows = rows.size() - s.first_row;
  sequences.push(s);
}

void DebugWriter::writeLineTable() {
  Section &lines = sections[Line];
  ByteWriter &out = lines.content;
  auto line_string = [&](std::string_view s) {
    ByteWriter &strings = sections[LineStr].content;
    lines.relocate(LineStr, strings.size(), Reloc::Abs32);
    strings.string(s);
    out.u32(0);
  };
  const bool is_dwarf4 = isDwarf4();
  out.u32(0);
  out.u16(m.unit.dwarf_version);
  if (!is_dwarf4)
    out.u8(8), out.u8(0); // size of an address and of a segment selector
  uint32_t header_length = out.size();
  out.u32(0);
  out.u8(1); // smallest instruction
  out.u8(1); // operations per instruction
  out.u8(1); // rows are statements
  out.u8(line_base), out.u8(line_range), out.u8(opcode_base);
  for (uint8_t num_operands : {0, 1, 1, 1, 1, 0, 0, 0, 1, 0, 0, 1})
    out.u8(num_operands);

  // Directory 0 and file 0 are those of the unit.
  OwnedVec<uint32_t> file_order, dir_of, dirs;
  file_order.push(m.unit.file);
  for (uint32_t i = 0; i != m.files.size(); ++i)
    if (i != m.unit.file)
      file_order.push(i);
  file_number.assign(m.files.size(), 0);
  bool has_md5 = true;
  for (uint32_t i = 0; i != file_order.size(); ++i) {
    uint32_t n = file_order[i];
    file_number[n] = i + is_dwarf4;
    has_md5 &= m.files[n].has_md5;
    uint32_t d = 0;
    while (d != dirs.size() && m.files[dirs[d]].dir != m.files[n].dir)
      ++d;
    if (d == dirs.size())
      dirs.push(n);
    dir_of.push(d);
  }
  if (is_dwarf4) {
    // The directory of the unit is not in the list.
    for (uint32_t i = 1; i != dirs.size(); ++i)
      out.string(m.files[dirs[i]].dir);
    out.u8(0);
    for (uint32_t i = 0; i != file_order.size(); ++i) {
      out.string(m.files[file_order[i]].name);
      out.uleb(dir_of[i]);
      out.u8(0), out.u8(0); // neither time nor size
    }
    out.u8(0);
  } else {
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
    // The file register of a line number program starts with 1, and BFD rejects a table without that file.
    const uint32_t num_entries = std::max<uint32_t>(file_order.size(), 2);
    out.uleb(num_entries);
    for (uint32_t i = 0; i != num_entries; ++i) {
      const uint32_t n = i % file_order.size();
      line_string(m.files[file_order[n]].name);
      out.uleb(dir_of[n]);
      if (has_md5)
        out.append(m.files[file_order[n]].md5, 16);
    }
  }
  out.set32(header_length, out.size() - header_length - 4);

  for (const LineSequence &s : sequences) {
    uint32_t address = 0, file = 1, line = 1, column = 0;
    bool is_stmt = true;
    out.u8(0), out.uleb(9), out.u8(lne_set_address);
    lines.relocate(s.symbol, s.addend, Reloc::Abs64);
    out.u64(0);
    auto add_row = [&](uint32_t offset, uint32_t new_file, uint32_t new_line, uint32_t new_column) {
      if (new_file != file)
        out.u8(lns_set_file), out.uleb(file = new_file);
      if (new_column != column)
        out.u8(lns_set_column), out.uleb(column = new_column);
      // Debuggers stop where a new line begins.
      if (bool new_is_stmt = new_line && (!address || new_line != line); new_is_stmt != is_stmt)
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
      SourceLocation loc = m.locations[rows[i].location];
      // Line 0 means that the code cannot be attributed to one source line.
      if (const uint32_t other = rows[i].other_location) {
        loc.column = 0;
        if (other == ~0u || m.locations[other].line != loc.line)
          loc.line = 0;
      }
      // Another scope on the same line.
      if (i != s.first_row && i != s.body_row && file == file_number[loc.file] && line == loc.line &&
          column == loc.column)
        continue;
      if (i == s.body_row)
        out.u8(lns_set_prologue_end);
      add_row(rows[i].offset, file_number[loc.file], loc.line, loc.column);
    }
    out.u8(lns_advance_pc), out.uleb(s.size - address);
    out.u8(0), out.uleb(1), out.u8(lne_end_sequence);
  }
  out.set32(0, out.size() - 4);
}
