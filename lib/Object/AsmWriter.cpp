//===- AsmWriter.cpp - The assembly of a module for x86-64 ----------------===//
#include "Object/AsmWriter.h"
#include "Target/X86/X86Printer.h"

#include <cstring>

namespace lamvil {
static bool isPlain(std::string_view name) {
  if (name.empty() || (name[0] >= '0' && name[0] <= '9'))
    return false;
  return std::ranges::all_of(name, [](char c) { return isalnum(uint8_t(c)) || c == '_' || c == '.' || c == '$'; });
}

static std::string quote(std::string_view s) {
  std::string out = "\"";
  for (const char c : s) {
    if (c == '"' || c == '\\') {
      (out += '\\') += c;
    } else if (c == '\n') {
      out += "\\n";
    } else if (c == '\t') {
      out += "\\t";
    } else if (uint8_t(c) < 0x20 || uint8_t(c) >= 0x7f) {
      const uint8_t v = c;
      out += {'\\', char('0' + (v >> 6)), char('0' + (v >> 3 & 7)), char('0' + (v & 7))};
    } else {
      out += c;
    }
  }
  return out + '"';
}
// Where the name is the whole operand. In an expression, a plain name could also be one of a register or an operator.
static std::string quoteIfNeeded(const std::string &name) { return isPlain(name) ? name : quote(name); }

static std::string hex(uint64_t v) {
  char buffer[20];
  snprintf(buffer, sizeof buffer, "0x%llx", static_cast<unsigned long long>(v));
  return buffer;
}

static std::string plus(int64_t addend) {
  return !addend ? "" : addend < 0 ? std::to_string(addend) : "+" + std::to_string(addend);
}

static uint64_t readNumber(const uint8_t *p, unsigned size) {
  uint64_t v = 0;
  memcpy(&v, p, size);
  return v;
}

namespace {
struct ByteReader {
  const uint8_t *data;
  uint64_t at;

  uint8_t u8() { return data[at++]; }
  uint64_t uleb() {
    uint64_t v = 0;
    for (unsigned shift = 0;; shift += 7) {
      const uint8_t x = u8();
      v |= uint64_t(x & 0x7f) << shift;
      if (x < 0x80)
        return v;
    }
  }
  int64_t sleb() {
    uint64_t v = 0;
    for (unsigned shift = 0;;) {
      const uint8_t x = u8();
      v |= uint64_t(x & 0x7f) << shift, shift += 7;
      if (x < 0x80)
        return shift < 64 && x & 0x40 ? v | -(uint64_t(1) << shift) : v;
    }
  }
};
} // namespace

static unsigned sizeOf(Reloc type) {
  return type == Reloc::Abs64 || type == Reloc::DTPOFF64 || type == Reloc::PC64 ? 8 : 4;
}

void AsmWriter::addFunction(const Definition &d, const Func &f, FunctionCode &code) {
  ElfObjectWriter::addFunction(d, f, code);
  const ElfWriter::Symbol &s = elf.symbols[d.symbol];
  const FunctionInfo &info = m.functions[d.function];
  Function x{
      s.section, s.value, code.bytes.size(),       !code.pads.empty() || info.has_unwind_table || m.has_debug_frame,
      0,         {},      uint32_t(events.size()), 0};
  if (!code.pads.empty()) {
    // The last reference of a frame is the one to its table.
    const Fixup &r = section(eh_frame).relocs.back();
    x.table = {r.symbol - ElfWriter::first_section_symbol, uint32_t(r.addend)};
    x.personality = info.personality;
    const bool has_types = !code.catch_types.empty() || !code.filters.empty();
    tables[{x.table.section, x.table.offset}] = {uint32_t(functions.size()), has_types, code.catch_types.size()};
  }
  for (const CodeEvent &e : code.events)
    if (e.kind >= CodeEvent::DefCfa && e.kind <= CodeEvent::Offset)
      events.push_back(e);
  x.num_events = events.size() - x.first_event;
  functions.push_back(x);
}

std::string AsmWriter::unique(std::string name) {
  const size_t size = name.size();
  for (unsigned i = 1; !used_names.insert(name).second; ++i)
    name.resize(size), name += "." + std::to_string(i);
  return name;
}

void AsmWriter::nameSections() {
  std::set<std::pair<std::string, uint32_t>> known;
  for (const Section &s : elf.sections) {
    section_names.emplace_back(reinterpret_cast<const char *>(elf.strings.bytes.begin()) + s.name);
    is_first_section.push_back(known.emplace(section_names.back(), s.group).second);
  }
}

// Two local symbols can share a name in an object, but not in assembly.
void AsmWriter::nameSymbols() {
  names.resize(elf.symbols.size());
  symbols_of.resize(elf.sections.size());
  functions_of.resize(elf.sections.size());
  for (uint32_t i = 0; i != functions.size(); ++i)
    functions_of[functions[i].section].push_back(i);
  for (const bool is_local : {false, true})
    for (uint32_t i = 0; i != elf.symbols.size(); ++i) {
      const ElfWriter::Symbol &s = elf.symbols[i];
      if (!s.name || elf.isLocal(s) != is_local)
        continue;
      std::string name = reinterpret_cast<const char *>(elf.strings.bytes.begin()) + s.name;
      if (s.is_private && !name.starts_with(".L"))
        name = ".L" + name;
      if (is_local)
        name = unique(std::move(name));
      else
        used_names.insert(name);
      names[i] = std::move(name);
    }
  for (uint32_t i = 0; i != elf.symbols.size(); ++i)
    if (const ElfWriter::Symbol &s = elf.symbols[i]; s.section < elf.sections.size())
      symbols_of[s.section].push_back(i);
  for (std::vector<uint32_t> &list : symbols_of)
    std::ranges::stable_sort(list, {}, [&](uint32_t i) { return elf.symbols[i].value; });
}

// Names the labels in the order of their offsets.
void AsmWriter::nameLabels() {
  for (uint32_t i = 0; i != functions.size(); ++i) {
    const Function &f = functions[i];
    unsigned number = 0;
    for (auto it = labels.lower_bound({f.section, f.offset});
         it != labels.end() && it->first <= Position(f.section, f.offset + f.size); ++it)
      it->second = unique(it->first.second == f.offset ? ".Lfunc_begin" + std::to_string(i)
                                                       : ".LBB" + std::to_string(i) + "_" + std::to_string(number++));
  }
  unsigned number = 0;
  for (auto &[at, name] : labels)
    if (!(elf.sections[at.first].flags & SHF_EXECINSTR))
      name = unique(".Ltmp" + std::to_string(number++));
}

std::string AsmWriter::reference(const Fixup &x, int64_t bias, const Position *place) {
  const bool is_pc_relative = x.type == Reloc::PC32 || x.type == Reloc::PLT32 || x.type == Reloc::PC64;
  if (x.symbol >= ElfWriter::first_section_symbol) {
    const uint32_t n = x.symbol - ElfWriter::first_section_symbol;
    if (!place || !is_pc_relative)
      return label({n, uint64_t(x.addend + bias)});
    if (!(elf.sections[n].flags & SHF_EXECINSTR))
      return label({n, uint64_t(x.addend)}) + "-.";
    // The entry of a jump table is relative to the start of the table.
    const auto table = labels.floor(*place);
    return label({n, x.addend - (place->second - table->first.second)}) + "-" + table->second;
  }
  is_referenced[x.symbol] = true;
  const ElfWriter::Symbol &s = elf.symbols[x.symbol];
  const bool is_bound = elf.isLocal(s) || s.is_bound_locally;
  std::string name = names[x.symbol];
  if (!elf.isLocal(s) && is_bound && is_pc_relative && s.section < ElfWriter::common && s.type != STT_GNU_IFUNC)
    with_local_label.insert(x.symbol), name = ".L" + name + "$local";
  name = quote(name);
  switch (x.type) {
  case Reloc::PLT32:
    name += is_bound && s.section != ElfWriter::undefined ? "" : "@PLT";
    break;
  case Reloc::GOTPCREL:
  case Reloc::GOTPCRELX:
  case Reloc::REX_GOTPCRELX:
    name += "@GOTPCREL";
    break;
  case Reloc::TLSGD:
    name += "@TLSGD";
    break;
  case Reloc::GOTTPOFF:
    name += "@GOTTPOFF";
    break;
  case Reloc::TPOFF32:
    name += "@TPOFF";
    break;
  case Reloc::DTPOFF32:
  case Reloc::DTPOFF64:
    name += "@DTPOFF";
    break;
  default:
    break;
  }
  return name + plus(x.addend + bias) + (place && is_pc_relative ? "-." : "");
}

// Finds the rows of each function in the finished .debug_line.
void AsmWriter::readLineTable() {
  for (uint32_t n = 0; n != elf.sections.size(); ++n) {
    if (section_names[n] != ".debug_line" || elf.sections[n].flags & SHF_ALLOC)
      continue;
    const Section &s = elf.sections[n];
    const uint8_t *data = s.content.bytes.begin();
    // Behind the length of the rest of the header. DWARF 5 has two sizes in front of it.
    const uint32_t at = m.unit.dwarf_version == 4 ? 10 : 12;
    ByteReader in{data, at + readNumber(data + at - 4, 4)};
    const int line_base = int8_t(data[at + 3]);
    const unsigned line_range = data[at + 4], opcode_base = data[at + 5];
    DenseMap<uint32_t, const Fixup *> addresses;
    for (const Fixup &x : s.relocs)
      if (x.type == Reloc::Abs64)
        addresses[x.offset] = &x;
    const Row start{0, 1, 1, 0, true, false};
    Row row = start;
    std::vector<Row> *list = nullptr;
    auto add_row = [&] { list->push_back(row), row.is_prologue_end = false; };
    while (in.at < s.content.size()) {
      const uint8_t opcode = in.u8();
      if (opcode >= opcode_base) {
        row.offset += (opcode - opcode_base) / line_range;
        row.line += line_base + int((opcode - opcode_base) % line_range);
        add_row();
        continue;
      }
      switch (opcode) {
      case 0: {
        const uint64_t size = in.uleb();
        if (in.u8() == 2) { // DW_LNE_set_address
          const Fixup &x = *addresses.lookup(in.at);
          list = &rows[{x.symbol - ElfWriter::first_section_symbol, uint64_t(x.addend)}];
          row = start;
        }
        in.at += size - 1;
        break;
      }
      case 1: // DW_LNS_copy
        add_row();
        break;
      case 2: // DW_LNS_advance_pc
        row.offset += in.uleb();
        break;
      case 3: // DW_LNS_advance_line
        row.line += in.sleb();
        break;
      case 4: // DW_LNS_set_file
        row.file = in.uleb();
        break;
      case 5: // DW_LNS_set_column
        row.column = in.uleb();
        break;
      case 6: // DW_LNS_negate_stmt
        row.is_stmt = !row.is_stmt;
        break;
      case 8: // DW_LNS_const_add_pc
        row.offset += (255 - opcode_base) / line_range;
        break;
      case 10: // DW_LNS_set_prologue_end
        row.is_prologue_end = true;
        break;
      default:
        break;
      }
    }
  }
}

void AsmWriter::printFiles() {
  // Without functions there are no rows, but .debug_info refers to the files.
  if (std::ranges::find(section_names, ".debug_line") == section_names.end())
    return;
  // GNU as takes a directory of its own and a file 0 only for DWARF 5.
  const bool is_dwarf4 = m.unit.dwarf_version == 4;
  std::vector<uint32_t> order(m.files.size());
  for (uint32_t i = 0; i != m.files.size(); ++i)
    order[debug.file_number[i] - is_dwarf4] = i;
  const bool has_md5 = !is_dwarf4 && std::ranges::all_of(m.files, [](const SourceFile &f) { return f.has_md5; });
  for (uint32_t i = 0; i != order.size(); ++i) {
    const SourceFile &f = m.files[order[i]];
    std::string line = "\t.file\t" + std::to_string(i + is_dwarf4) + " ";
    if (is_dwarf4)
      line += quote(f.name.starts_with('/') ? std::string(f.name) : std::string(f.dir) + "/" + std::string(f.name));
    else
      line += quote(f.dir) + " " + quote(f.name);
    if (has_md5) {
      line += " md5 0x";
      for (const uint8_t x : f.md5)
        line += {"0123456789abcdef"[x >> 4], "0123456789abcdef"[x & 15]};
    }
    print(line);
  }
}

std::vector<uint32_t>::const_iterator AsmWriter::firstSymbol(Position at) const {
  return std::ranges::lower_bound(symbols_of[at.first], at.second, {},
                                  [&](uint32_t i) { return elf.symbols[i].value; });
}

void AsmWriter::printLabels(Position at) {
  // A function can end where the next one begins.
  if (!is_printed.insert(at).second)
    return;
  const std::vector<uint32_t> &list = symbols_of[at.first];
  for (auto it = firstSymbol(at); it != list.end() && elf.symbols[*it].value == at.second; ++it) {
    const ElfWriter::Symbol &s = elf.symbols[*it];
    const std::string name = quoteIfNeeded(names[*it]);
    if (s.binding != STB_LOCAL)
      print((s.binding == STB_WEAK ? "\t.weak\t" : "\t.globl\t") + name);
    if (s.visibility != STV_DEFAULT)
      print((s.visibility == STV_HIDDEN ? "\t.hidden\t" : "\t.protected\t") + name);
    if (!s.is_private) {
      if (s.type != STT_NOTYPE)
        print("\t.type\t" + name + ", @" +
              (s.type == STT_FUNC        ? "function"
               : s.type == STT_GNU_IFUNC ? "gnu_indirect_function"
                                         : "object"));
      // The sizes of functions follow their code.
      if (s.size && !(elf.sections[at.first].flags & SHF_EXECINSTR))
        print("\t.size\t" + name + ", " + std::to_string(s.size));
    }
    print(name + ":");
    if (with_local_label.contains(*it))
      print(quoteIfNeeded(".L" + names[*it] + "$local") + ":");
  }
  if (const auto found = labels.find(at); found != labels.end())
    print(found->second + ":");
}

static std::string alignmentDirective(unsigned log2) { return "\t.p2align\t" + std::to_string(log2); }

void AsmWriter::printAlignment(const Section &s, uint64_t from, uint64_t to) {
  const unsigned log2 = std::min(std::countr_zero(s.align), to ? std::countr_zero(to) : 63);
  if (to - from >= uint64_t(1) << log2)
    return print((s.flags & SHF_EXECINSTR ? "\t.nops\t" : "\t.zero\t") + std::to_string(to - from));
  if (log2)
    print(alignmentDirective(log2));
}

// Prints numbers of 8, 4 or 1 bytes, or text.
void AsmWriter::printPlainBytes(const Section &s, uint64_t begin, uint64_t end) {
  const uint8_t *data = s.content.bytes.begin();
  while (begin != end) {
    uint64_t zeros = begin;
    while (zeros != end && !data[zeros])
      ++zeros;
    if (zeros - begin > 8 || (zeros != begin && zeros == end)) {
      print("\t.zero\t" + std::to_string(zeros - begin));
      begin = zeros;
      continue;
    }
    uint64_t text = begin;
    while (text != end && ((data[text] >= 0x20 && data[text] < 0x7f) || data[text] == '\n' || data[text] == '\t'))
      ++text;
    const bool has_end = text != end && !data[text], is_string = s.flags & SHF_STRINGS && s.entry_size == 1;
    if (text - begin >= 4 || (is_string && (text != begin || has_end))) {
      // Lines that are not too long.
      const uint64_t size = std::min<uint64_t>(text - begin, 4096);
      const bool is_whole = has_end && size == text - begin;
      print((is_whole ? "\t.asciz\t" : "\t.ascii\t") +
            quote({reinterpret_cast<const char *>(data) + begin, size_t(size)}));
      begin += size + is_whole;
      continue;
    }
    const unsigned size = end - begin >= 8 && begin % 8 == 0 ? 8 : end - begin >= 4 && begin % 4 == 0 ? 4 : 1;
    const uint64_t n = size == 1 ? std::min((end - begin), 4 - begin % 4) : 1;
    std::string line = size == 8 ? "\t.quad\t" : size == 4 ? "\t.long\t" : "\t.byte\t";
    for (uint64_t i = 0; i != n; ++i)
      line += (i ? ", " : "") + hex(readNumber(data + begin + i, size));
    print(line);
    begin += n * size;
  }
}

void AsmWriter::printBytes(uint32_t n, uint64_t begin, uint64_t end, std::string_view comment) {
  const Section &s = elf.sections[n];
  const std::string suffix = comment.empty() ? "" : "\t# " + std::string(comment);
  auto x = std::ranges::lower_bound(s.relocs, begin, {}, [](const Fixup &f) { return uint64_t(f.offset); });
  auto print_plain = [&](uint64_t to) {
    if (!(s.flags & SHF_EXECINSTR))
      return printPlainBytes(s, begin, to);
    if (begin == to)
      return;
    std::string line = "\t.byte\t";
    for (uint64_t i = begin; i != to; ++i)
      line += (i != begin ? ", " : "") + hex(s.content.bytes[i]);
    print(line + suffix);
  };
  for (; x != s.relocs.end() && x->offset < end; ++x) {
    const Position place{n, x->offset};
    print_plain(x->offset);
    const unsigned size = sizeOf(x->type);
    print((size == 8 ? "\t.quad\t" : "\t.long\t") + reference(*x, 0, &place) + suffix);
    begin = x->offset + size;
  }
  print_plain(end);
}

uint64_t AsmWriter::printExceptionTable(uint32_t n, uint64_t begin, const ExceptionTable &table) {
  const Section &s = elf.sections[n];
  const uint8_t *data = s.content.bytes.begin();
  const Function &f = functions[table.function];
  const std::string id = std::to_string(table.function);
  const std::string base = ".Lttbase" + id, base_ref = ".Lttbaseref" + id;
  const std::string sites_begin = ".Lcst_begin" + id, sites_end = ".Lcst_end" + id;
  auto code_label = [&](uint64_t offset) { return label({f.section, f.offset + offset}); };
  ByteReader in{data, begin + 2};
  printBytes(n, begin, in.at);
  uint64_t types_end = 0;
  if (table.has_types) {
    types_end = in.uleb();
    types_end += in.at;
    print("\t.uleb128 " + base + "-" + base_ref);
    print(base_ref + ":");
  }
  printBytes(n, in.at, in.at + 1);
  ++in.at;
  const uint64_t size = in.uleb(), end = in.at + size;
  print("\t.uleb128 " + sites_end + "-" + sites_begin);
  print(sites_begin + ":");
  while (in.at != end) {
    const uint64_t from = in.uleb(), length = in.uleb(), pad = in.uleb();
    const std::string from_label = code_label(from), start = code_label(0);
    print("\t.uleb128 " + from_label + "-" + start);
    print("\t.uleb128 " + code_label(from + length) + "-" + from_label);
    print(pad ? "\t.uleb128 " + code_label(pad) + "-" + start : std::string("\t.byte\t0"));
    const uint64_t action = in.at;
    in.uleb();
    printBytes(n, action, in.at);
  }
  print(sites_end + ":");
  if (!table.has_types)
    return end;
  printBytes(n, end, types_end - 4 * table.num_types);
  print(alignmentDirective(2));
  printBytes(n, types_end - 4 * table.num_types, types_end);
  print(base + ":");
  return types_end;
}

static std::string dwarfRegister(unsigned n) {
  constexpr std::string_view names[] = {"rax", "rdx", "rcx", "rbx", "rsi", "rdi", "rbp", "rsp"};
  return n < 8 ? std::string(names[n]) : n < 16 ? "r" + std::to_string(n) : std::to_string(n);
}

void AsmWriter::printFrameEvent(const CodeEvent &x) {
  const std::string reg = dwarfRegister(x.reg), value = std::to_string(x.value);
  switch (x.kind) {
  case CodeEvent::DefCfa:
    return print("\t.cfi_def_cfa " + reg + ", " + value);
  case CodeEvent::DefCfaRegister:
    return print("\t.cfi_def_cfa_register " + reg);
  case CodeEvent::DefCfaOffset:
    return print("\t.cfi_def_cfa_offset " + value);
  default:
    return print("\t.cfi_offset " + reg + ", " + value);
  }
}

void AsmWriter::printRow(const Row &row) {
  std::string line =
      "\t.loc\t" + std::to_string(row.file) + " " + std::to_string(row.line) + " " + std::to_string(row.column);
  if (row.is_prologue_end)
    line += " prologue_end";
  // is_stmt stays in effect for later rows, also in the next function.
  if (row.is_stmt != is_stmt)
    line += std::string(" is_stmt ") + (row.is_stmt ? "1" : "0");
  is_stmt = row.is_stmt;
  print(line);
}

// Prints instructions, as assemblers ignore a .loc before a directive.
void AsmWriter::printNops(uint32_t size) {
  constexpr std::string_view nops[] = {"nop",
                                       "xchg ax, ax",
                                       "nop dword ptr [rax]",
                                       "{disp8} nop dword ptr [rax]",
                                       "{disp8} nop dword ptr [rax + 1*rax]",
                                       "{disp8} nop word ptr [rax + 1*rax]",
                                       "{disp32} nop dword ptr [rax]",
                                       "{disp32} nop dword ptr [rax + 1*rax]",
                                       "{disp32} nop word ptr [rax + 1*rax]"};
  for (uint32_t n; size; size -= n) {
    n = std::min<uint32_t>(size, std::size(nops));
    print("\t" + std::string(nops[n - 1]));
  }
}

bool AsmWriter::needsLongForm(uint64_t from, uint64_t to, uint32_t excess) const {
  auto saved_before = [&](uint64_t offset) {
    const auto it = std::ranges::lower_bound(savings, offset, {}, &std::pair<uint64_t, uint64_t>::first);
    return it == savings.begin() ? 0 : std::prev(it)->second;
  };
  const uint64_t low = std::min(from, to), high = std::max(from, to);
  return high - low < 136 + excess + saved_before(high) - saved_before(low);
}

bool AsmWriter::isNear(uint32_t n, uint64_t from, const Fixup &x) const {
  if (x.symbol >= ElfWriter::first_section_symbol)
    return true;
  const ElfWriter::Symbol &s = elf.symbols[x.symbol];
  // The assembler starts with short jumps and little padding. Even then, more code than this does not fit.
  constexpr int64_t max_distance = 4096;
  return s.section == n && (elf.isLocal(s) || s.is_bound_locally) && std::abs(int64_t(s.value - from)) < max_distance;
}

void AsmWriter::printFunction(const Function &f, bool has_end_labels) {
  const Section &s = elf.sections[f.section];
  const std::span<const uint8_t> bytes(s.content.bytes.begin() + f.offset, f.size);
  const uint64_t end = f.offset + f.size;
  // Finds what the assembler can make shorter.
  savings.clear(), has_critical_jump = false;
  uint64_t at = 0, saved = 0;
  auto find_relocation = [&](uint64_t offset) {
    const auto x = std::ranges::lower_bound(s.relocs, offset, {}, [](const Fixup &x) { return uint64_t(x.offset); });
    return x != s.relocs.end() && x->offset == offset ? x : nullptr;
  };
  X86References references;
  references.symbol = [&](uint32_t offset, int64_t bias) {
    const Fixup *const x = find_relocation(f.offset + at + offset);
    return x ? reference(*x, bias, nullptr) : std::string();
  };
  references.label = [&](int64_t distance) { return label({f.section, f.offset + at + distance}); };
  auto size_of_nops = [&](uint64_t from) {
    uint32_t total = 0;
    while (const uint32_t n = sizeOfNop(bytes.subspan(from + total)))
      total += n;
    // A single byte is the instruction nop.
    return total > 1 ? total : 0;
  };
  while (at != f.size) {
    uint32_t size = size_of_nops(at);
    uint32_t excess = size;
    if (!size) {
      const PrintedInstruction x = printInstruction(bytes.subspan(at), references);
      size = x.size, excess = x.excess;
      const uint64_t distance = std::abs(x.distance);
      has_critical_jump |= x.is_jump && distance >= 96 && distance <= 135;
    }
    if (excess)
      savings.push_back({at, saved += excess});
    at += size;
  }

  printLabels({f.section, f.offset});
  if (f.has_frame) {
    print("\t.cfi_startproc");
    if (f.personality) {
      const Fixup x = indirectReference(f.personality - 1);
      print("\t.cfi_personality 155, " + reference(x, 0, nullptr));
      print("\t.cfi_lsda 27, " + label({f.table.section, f.table.offset}));
    }
  }
  const auto event_slice = std::span(events).subspan(f.first_event, f.has_frame ? f.num_events : 0);
  const auto row_list = rows.find({f.section, f.offset});
  const std::span<const Row> row_slice = row_list == rows.end() ? std::span<const Row>() : row_list->second;
  auto event = event_slice.begin();
  auto row = row_slice.begin();
  for (at = 0; at != f.size;) {
    if (at)
      printLabels({f.section, f.offset + at});
    for (; event != event_slice.end() && event->offset == at; ++event)
      printFrameEvent(*event);
    bool has_row = false;
    for (; row != row_slice.end() && row->offset == at; ++row)
      printRow(*row), has_row = true;
    // An instruction must not reach past the next label or directive.
    uint64_t limit = end;
    if (const auto next = labels.upper_bound({f.section, f.offset + at});
        next != labels.end() && next->first.first == f.section)
      limit = std::min(limit, next->first.second);
    limit -= f.offset;
    if (event != event_slice.end())
      limit = std::min<uint64_t>(limit, event->offset);
    if (row != row_slice.end())
      limit = std::min(limit, row->offset);

    if (const uint32_t size = std::min<uint64_t>(size_of_nops(at), limit - at)) {
      const unsigned log2 = std::min(std::countr_zero(s.align), std::countr_zero(f.offset + at + size));
      if (has_row)
        printNops(size);
      else if (size < uint64_t(1) << log2 && !has_critical_jump)
        print(alignmentDirective(log2));
      else
        print("\t.nops\t" + std::to_string(size));
      at += size;
      continue;
    }
    PrintedInstruction x = printInstruction(bytes.subspan(at, limit - at), references);
    const bool could_be_short =
        x.excess && (x.is_jump ? needsLongForm(at, at + x.distance, x.excess)
                               : isNear(f.section, f.offset + at, *find_relocation(f.offset + at + x.size - 4)));
    if (could_be_short)
      x.text.insert(x.text.find(' '), ".d32");
    if (x.is_exact)
      print("\t" + x.text);
    else
      printBytes(f.section, f.offset + at, f.offset + at + x.size, x.text);
    at += x.size;
  }
  // Otherwise the next function starts here, and the labels are its own.
  if (has_end_labels)
    printLabels({f.section, end});
  for (; event != event_slice.end(); ++event)
    printFrameEvent(*event);
  for (auto it = firstSymbol({f.section, f.offset}); it != symbols_of[f.section].end(); ++it) {
    const ElfWriter::Symbol &symbol = elf.symbols[*it];
    if (symbol.value >= end)
      break;
    if (!symbol.is_private)
      print("\t.size\t" + quoteIfNeeded(names[*it]) + ", " +
            (symbol.value + symbol.size == end ? ".-" + quote(names[*it]) : std::to_string(symbol.size)));
  }
  if (f.has_frame)
    print("\t.cfi_endproc");
}

void AsmWriter::printSection(uint32_t n) {
  const Section &s = elf.sections[n];
  const std::string &name = section_names[n];
  std::string line = "\t.section\t" + quoteIfNeeded(name) + ",\"";
  constexpr std::pair<uint64_t, char> letters[] = {{SHF_ALLOC, 'a'},     {SHF_WRITE, 'w'},   {SHF_EXECINSTR, 'x'},
                                                   {SHF_MERGE, 'M'},     {SHF_STRINGS, 'S'}, {SHF_TLS, 'T'},
                                                   {SHF_GNU_RETAIN, 'R'}};
  for (const auto &[flag, letter] : letters)
    if (s.flags & flag)
      line += letter;
  line += s.group != ~0u ? "G\",@" : "\",@";
  line += s.type == SHT_NOBITS          ? "nobits"
          : s.type == SHT_NOTE          ? "note"
          : s.type == SHT_INIT_ARRAY    ? "init_array"
          : s.type == SHT_FINI_ARRAY    ? "fini_array"
          : s.type == SHT_PREINIT_ARRAY ? "preinit_array"
                                        : "progbits";
  if (s.flags & SHF_MERGE)
    line += "," + std::to_string(s.entry_size);
  if (s.group != ~0u) {
    const auto &group = elf.groups[s.group];
    line += "," + quoteIfNeeded(names[group.symbol]) + (group.is_comdat ? ",comdat" : "");
  }
  // A name that another section of this group has does not create a second section.
  if (!is_first_section[n])
    line += ",unique," + std::to_string(n);
  const bool is_usual = name == ".text" && s.flags == (SHF_ALLOC | SHF_EXECINSTR) && s.group == ~0u;
  print("");
  print(is_usual ? "\t.text" : line);
  if (s.flags & SHF_EXECINSTR)
    return printCode(n);

  if (s.align > 1)
    print(alignmentDirective(std::countr_zero(s.align)));
  if (name == ".debug_line")
    return printLabels({n, 0});
  const uint64_t size = s.type == SHT_NOBITS ? s.nobits_size : s.content.size();
  // Where something begins, and where the last variable ends.
  uint64_t at = 0, variable_end = 0;
  auto symbol = symbols_of[n].begin();
  while (true) {
    printLabels({n, at});
    for (; symbol != symbols_of[n].end() && elf.symbols[*symbol].value <= at; ++symbol)
      variable_end = std::max(variable_end, at + elf.symbols[*symbol].size);
    uint64_t next = size;
    if (const auto table = tables.find({n, at}); table != tables.end()) {
      at = printExceptionTable(n, at, table->second);
      const auto behind = tables.upper_bound({n, table->first.second});
      next = behind != tables.end() && behind->first.first == n ? behind->first.second : size;
      if (next == size)
        return;
      printAlignment(s, at, next);
      at = next;
      continue;
    }
    if (at == size)
      return;
    if (symbol != symbols_of[n].end())
      next = std::min(next, elf.symbols[*symbol].value);
    if (const auto it = labels.upper_bound({n, at}); it != labels.end() && it->first.first == n)
      next = std::min(next, it->first.second);
    const bool has_padding = symbol != symbols_of[n].end() && next == elf.symbols[*symbol].value && variable_end > at &&
                             variable_end <= next;
    const uint64_t to = has_padding ? variable_end : next;
    if (s.type != SHT_NOBITS)
      printBytes(n, at, to);
    else if (to != at)
      print("\t.zero\t" + std::to_string(to - at));
    if (has_padding)
      printAlignment(s, to, next);
    at = next;
  }
}

void AsmWriter::printCode(uint32_t n) {
  const Section &s = elf.sections[n];
  uint64_t at = 0;
  const auto &list = functions_of[n];
  for (size_t i = 0; i != list.size(); ++i) {
    const Function &f = functions[list[i]];
    if (at)
      print("");
    printAlignment(s, at, f.offset);
    at = f.offset + f.size;
    printFunction(f, i + 1 == list.size() || functions[list[i + 1]].offset != at);
  }
}

void AsmWriter::printUndefinedSymbols() {
  for (uint32_t i = 0; i != elf.symbols.size(); ++i) {
    const ElfWriter::Symbol &s = elf.symbols[i];
    if (names[i].empty())
      continue;
    const std::string name = quoteIfNeeded(names[i]);
    if (s.section == ElfWriter::common)
      print("\t.type\t" + name + ", @object\n\t.comm\t" + name + "," + std::to_string(s.size) + "," +
            std::to_string(s.value));
    else if (s.section != ElfWriter::undefined || (!is_referenced[i] && !s.is_required))
      continue;
    else if (s.binding == STB_WEAK)
      print("\t.weak\t" + name);
    else if (s.is_required)
      print("\t.globl\t" + name);
    if (s.visibility != STV_DEFAULT)
      print((s.visibility == STV_HIDDEN ? "\t.hidden\t" : "\t.protected\t") + name);
  }
}

ByteWriter AsmWriter::finish(std::string &error) {
  // Assemblers read the text of the source themselves, and it must not change symbols before.
  std::string assembler;
  for (const std::string_view s : m.assembler)
    assembler.append(s) += '\n';
  m.assembler.clear();
  complete(error);
  if (m.num_entry_nops)
    error = "-fpatchable-function-entry= with -S";
  for (Section &s : elf.sections)
    std::ranges::stable_sort(s.relocs, {}, &Fixup::offset);
  nameSections();
  nameSymbols();
  readLineTable();
  is_referenced.assign(elf.symbols.size(), false);
  for (const bool is_first : {true, false}) {
    out.bytes.clear();
    is_printed.clear();
    is_stmt = true;
    print("\t.intel_syntax noprefix");
    if (!m.source_name.empty())
      print("\t.file\t" + quote(m.source_name.substr(m.source_name.rfind('/') + 1)));
    printFiles();
    if (m.has_debug_frame)
      print("\t.cfi_sections .debug_frame");
    // The code comes first, as it creates the labels of jump tables.
    for (const bool is_code : {true, false})
      for (uint32_t i = 0; i != elf.sections.size(); ++i)
        if (bool(elf.sections[i].flags & SHF_EXECINSTR) == is_code && i != eh_frame &&
            section_names[i] != ".debug_line_str")
          printSection(i);
    printUndefinedSymbols();
    if (is_first)
      nameLabels();
  }
  if (!assembler.empty())
    print("\n\t.text\n\t.att_syntax prefix\n" + assembler);
  return std::move(out);
}
} // namespace lamvil
