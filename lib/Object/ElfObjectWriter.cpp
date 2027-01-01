//===- ElfObjectWriter.cpp - The ELF file of a module for x86-64 ----------===//
#include "Object/ElfObjectWriter.h"
#include "Target/X86/X86Assembler.h"
#include <numeric>
#include <unordered_set>

using namespace lamvil;

ElfObjectWriter::ElfObjectWriter(ModuleInfo &m, const ObjectOptions &options) : ObjectWriter(m, options) {
  syncSymbols();
  groups.assign(m.comdats.size(), ~0u);
}

// Gives the symbols that are new in the module the same index in the file.
void ElfObjectWriter::syncSymbols() {
  for (uint32_t i = elf.symbols.size(); i < m.symbols.size(); ++i) {
    const SymbolInfo &s = m.symbols[i];
    ElfWriter::Symbol e;
    switch (s.linkage) {
    case Linkage::Private:
      e.is_private = true;
      [[fallthrough]];
    case Linkage::Internal:
      e.binding = STB_LOCAL;
      break;
    case Linkage::Weak:
    case Linkage::UndefinedWeak:
      e.binding = STB_WEAK;
      break;
    default:
      break;
    }
    e.is_bound_locally = s.is_bound_locally;
    e.visibility = uint8_t(s.visibility);
    if (s.tls != TLSModel::None)
      e.type = STT_TLS;
    elf.symbols.push(e);
  }
}

uint32_t ElfObjectWriter::groupOf(uint32_t comdat) {
  if (comdat == ~0u)
    return ~0u;
  uint32_t &group = groups[comdat];
  if (group == ~0u) {
    const Comdat &c = m.comdats[comdat];
    ElfWriter::Symbol &symbol = elf.symbols[c.symbol];
    if (!symbol.name)
      symbol.name = elf.addString(m.symbols[c.symbol].name);
    group = elf.addGroup(c.symbol, !c.is_group_only);
  }
  return group;
}

uint32_t ElfObjectWriter::addDefinition(const Definition &d, uint32_t section, uint64_t offset, uint64_t size) {
  ElfWriter::Symbol &s = elf.symbols[d.symbol];
  if (!s.name)
    s.name = elf.addString(m.symbols[d.symbol].name);
  s.section = section, s.value = offset, s.size = size;
  if (s.type != STT_TLS)
    s.type = d.kind == Definition::Function ? STT_FUNC : d.kind == Definition::IFunc ? STT_GNU_IFUNC : STT_OBJECT;
  return section;
}

uint32_t ElfObjectWriter::textSection(const Definition &d) {
  constexpr uint64_t flags = SHF_ALLOC | SHF_EXECINSTR;
  uint64_t retain = d.is_retained ? SHF_GNU_RETAIN : 0;
  uint32_t group = groupOf(d.comdat);
  if (!d.section.empty())
    return elf.getSection(d.section, SHT_PROGBITS, flags | retain, 0, group);
  if (group != ~0u || options.function_sections || retain)
    return elf.addSection(".text", m.symbols[d.symbol].name, SHT_PROGBITS, flags | retain, 0, group,
                          &elf.symbols[d.symbol].name);
  return elf.getSection(".text", SHT_PROGBITS, flags);
}

uint32_t ElfObjectWriter::addJumpTables(const Definition &d, const FunctionCode &code, uint32_t text, uint64_t offset,
                                        OwnedVec<uint64_t> &places) {
  uint32_t group = groupOf(d.comdat);
  uint32_t n = group != ~0u || options.function_sections
                   ? elf.addSection(".rodata", m.symbols[d.symbol].name, SHT_PROGBITS, SHF_ALLOC, 0, group)
                   : elf.getSection(".rodata", SHT_PROGBITS, SHF_ALLOC);
  const bool is_absolute = m.target.has_fixed_addresses;
  for (const MJumpTable &t : code.jump_tables) {
    uint64_t begin = section(n).begin(2);
    places.push(begin);
    section(n).content.fill(4 * t.num_blocks);
    // The target's jumpToTable() reads the entries: absolute without PIC, otherwise relative to the table.
    for (uint32_t i = 0; i != t.num_blocks; ++i)
      section(n).relocate(begin + 4 * i, ElfWriter::first_section_symbol + text,
                          offset + code.table_targets[t.first + i] + (is_absolute ? 0 : 4 * i),
                          !is_absolute                  ? Reloc::PC32
                          : m.target.has_high_addresses ? Reloc::Abs32S
                                                        : Reloc::Abs32);
  }
  return n;
}

void ElfObjectWriter::addFunction(const Definition &d, const Func &f, const FunctionCode &code) {
  OwnedVec<uint32_t> constant_symbols;
  for (const MConstant &c : code.constants)
    constant_symbols.push(constantSymbol(c));
  syncSymbols();
  uint32_t n = textSection(d);
  Section &s = section(n);
  unsigned size_align = std::bit_width(code.bytes.size() - 1);
  s.begin(d.align);
  unsigned align = std::max<unsigned>(d.align, std::countr_zero(code.align));
  uint64_t offset = s.begin(std::max(align, std::min<unsigned>(size_align, d.preferred_align)));
  s.content.append(code.bytes.begin(), code.bytes.size());
  OwnedVec<uint64_t> tables;
  uint32_t table_section = code.jump_tables.empty() ? 0 : addJumpTables(d, code, n, offset, tables);
  for (const Fixup &x : code.fixups) {
    uint32_t symbol = x.symbol;
    int64_t addend = x.addend;
    if (symbol >= first_table_symbol)
      addend += tables[symbol - first_table_symbol], symbol = ElfWriter::first_section_symbol + table_section;
    else if (symbol >= first_constant_symbol)
      symbol = constant_symbols[symbol - first_constant_symbol];
    section(n).relocate(offset + x.offset, symbol, addend, x.type);
  }
  addDefinition(d, n, offset, code.bytes.size());
  const FunctionInfo &info = m.functions[d.function];
  if (!code.pads.empty()) {
    Place table = addExceptionTable(d, code);
    addFrame(info, n, offset, code, &table);
  } else if (info.has_unwind_table) {
    addFrame(info, n, offset, code, nullptr);
  }
  debug.addFunction(info, ElfWriter::first_section_symbol + n, offset, f, code);
}

static bool hasPrefix(std::string_view name, std::string_view prefix) {
  return name == prefix || (name.starts_with(prefix) && name[prefix.size()] == '.');
}

static uint32_t sectionType(std::string_view name) {
  return name.starts_with(".note")           ? SHT_NOTE
         : hasPrefix(name, ".init_array")    ? SHT_INIT_ARRAY
         : hasPrefix(name, ".fini_array")    ? SHT_FINI_ARRAY
         : hasPrefix(name, ".preinit_array") ? SHT_PREINIT_ARRAY
                                             : SHT_PROGBITS;
}

uint32_t ElfObjectWriter::dataSection(const Definition &d) {
  bool is_zero = !d.data && !d.num_relocs && !d.is_constant, is_tls = m.symbols[d.symbol].tls != TLSModel::None;
  // With PIC, the dynamic linker writes constants with addresses.
  bool is_writable = !d.is_constant || (d.num_relocs && !m.target.has_fixed_addresses) || is_tls;
  uint64_t flags =
      SHF_ALLOC | (is_writable ? SHF_WRITE : 0) | (is_tls ? SHF_TLS : 0) | (d.is_retained ? SHF_GNU_RETAIN : 0);
  uint32_t group = groupOf(d.comdat);
  if (!d.section.empty()) {
    bool is_bss = hasPrefix(d.section, ".bss") || hasPrefix(d.section, ".tbss");
    return elf.getSection(d.section, is_zero && is_bss ? uint32_t(SHT_NOBITS) : sectionType(d.section), flags, 0,
                          group);
  }
  std::string name;
  uint32_t entry_size = 0;
  if (is_tls) {
    is_zero = !d.data && !d.num_relocs;
    name = is_zero ? ".tbss" : ".tdata";
  } else if (is_zero) {
    name = ".bss";
  } else if (is_writable) {
    name = d.is_constant ? ".data.rel.ro" : ".data";
  } else {
    name = ".rodata";
    if (d.is_mergeable && d.char_size) {
      entry_size = d.char_size;
      flags |= SHF_MERGE | SHF_STRINGS;
      name += ".str" + std::to_string(entry_size) + "." + std::to_string(1u << d.align);
    } else if (d.is_mergeable && !d.num_relocs && d.size >= 4 && d.size <= 32 && std::has_single_bit(d.size)) {
      entry_size = d.size;
      flags |= SHF_MERGE;
      name += ".cst" + std::to_string(entry_size);
    }
  }
  uint32_t type = is_zero ? SHT_NOBITS : SHT_PROGBITS;
  if (group != ~0u || options.data_sections || d.is_retained)
    return elf.addSection(name, m.symbols[d.symbol].name, type, flags, entry_size, group, &elf.symbols[d.symbol].name);
  return elf.getSection(name, type, flags, entry_size);
}

void ElfObjectWriter::addDataRelocs(uint32_t n, uint64_t offset, std::span<const DataReloc> relocs) {
  for (const DataReloc &r : relocs)
    section(n).relocate(offset + r.offset, r.symbol, r.addend, Reloc::Abs64);
}

void ElfObjectWriter::addVariable(const Definition &d) {
  if (m.symbols[d.symbol].linkage == Linkage::Common) {
    addDefinition(d, ElfWriter::common, uint64_t(1) << d.align, std::max<uint64_t>(d.size, 1));
    return;
  }
  uint32_t n = dataSection(d);
  Section &s = section(n);
  uint64_t offset = s.begin(d.align);
  if (s.type == SHT_NOBITS)
    s.nobits_size += d.size;
  else if (d.data)
    s.content.append(d.data, d.size);
  else
    s.content.fill(d.size);
  addDefinition(d, n, offset, d.size);
  addDataRelocs(n, offset, m.data_relocs.slice(d.first_reloc, d.num_relocs));
}

void ElfObjectWriter::addAlias(const Definition &d, std::string &error) {
  const DataReloc &r = m.data_relocs[d.first_reloc];
  const ElfWriter::Symbol target = elf.symbols[r.symbol];
  if (target.section == ElfWriter::undefined || target.section == ElfWriter::common) {
    error = "alias of something that is not defined";
    return;
  }
  addDefinition(d, target.section, target.value + r.addend, d.size ? d.size : target.size);
  if (d.kind == Definition::Alias)
    elf.symbols[d.symbol].type = target.type;
}

// The constants that code refers to by address.
void ElfObjectWriter::addConstants() {
  OwnedVec<bool> is_used;
  is_used.assign(m.symbols.size(), false);
  for (const Section &s : elf.sections)
    for (const Fixup &x : s.relocs)
      if (x.symbol < is_used.size())
        is_used[x.symbol] = true;
  for (uint32_t i = 0; i != m.symbols.size(); ++i) {
    const SymbolInfo &s = m.symbols[i];
    if (!is_used[i] || !s.name.empty() || !s.data)
      continue;
    Definition d{};
    d.kind = Definition::Variable;
    d.symbol = i;
    d.is_constant = d.is_mergeable = true;
    d.align = s.align, d.size = s.size, d.data = s.data;
    d.first_reloc = s.first_reloc, d.num_relocs = s.num_relocs;
    addVariable(d);
    elf.symbols[i].binding = STB_LOCAL;
    elf.symbols[i].is_private = true;
    elf.symbols[i].name = elf.addString(".Lconst" + std::to_string(i));
  }
}

void ElfObjectWriter::addStructors() {
  constexpr uint32_t default_priority = 65535;
  OwnedVec<Structor> sorted;
  for (const Structor &x : m.structors)
    sorted.push(x);
  std::stable_sort(sorted.begin(), sorted.end(),
                   [](const Structor &a, const Structor &b) { return a.priority < b.priority; });
  for (const Structor &x : sorted) {
    std::string name = x.is_destructor ? ".fini_array" : ".init_array";
    if (x.priority != default_priority)
      name += "." + std::to_string(x.priority);
    uint32_t n = elf.getSection(name, x.is_destructor ? SHT_FINI_ARRAY : SHT_INIT_ARRAY, SHF_ALLOC | SHF_WRITE, 0,
                                groupOf(x.comdat));
    uint64_t offset = section(n).begin(3);
    section(n).content.u64(0);
    section(n).relocate(offset, x.symbol, 0, Reloc::Abs64);
  }
}

void ElfObjectWriter::addDebugSections() {
  debug.write();
  uint32_t numbers[DebugWriter::num_sections];
  for (uint32_t i = 0; i != DebugWriter::num_sections; ++i)
    if (debug.sections[i].content.size()) {
      const bool is_strings = i == DebugWriter::LineStr;
      numbers[i] = elf.getSection(".debug_" + std::string(DebugWriter::names[i]), SHT_PROGBITS,
                                  is_strings ? SHF_MERGE | SHF_STRINGS : 0, is_strings);
    }
  for (uint32_t i = 0; i != DebugWriter::num_sections; ++i)
    if (DebugWriter::Section &s = debug.sections[i]; s.content.size()) {
      for (Fixup &x : s.relocs)
        if (x.type == Reloc::Abs32)
          x.symbol = ElfWriter::first_section_symbol + numbers[x.symbol];
      section(numbers[i]).content = std::move(s.content);
      section(numbers[i]).relocs = std::move(s.relocs);
    }
}

namespace {
// Sections and symbols for assembler outside of functions.
class ElfAsmFile final : public AsmFile {
  ElfWriter &elf;
  // The sections that .pushsection left, and the current one.
  std::vector<uint32_t> sections;
  // Indices in ElfWriter::symbols by name, also of the symbols of the module.
  std::unordered_map<std::string, uint32_t> symbols;
  // The symbols that labels define.
  std::vector<uint32_t> labels;
  // All symbols of the text, with repetitions.
  std::vector<uint32_t> named;
  // The operands of .globl and .weak. Without them, a label is local.
  std::unordered_set<uint32_t> declared;
  // The operands of .symver.
  struct Version {
    uint32_t symbol;
    std::string name;
  };
  std::vector<Version> versions;

  ElfWriter::Section &current() { return elf.sections[sections.back()]; }
  uint64_t offset(const AsmReader &r) { return current().content.size() + r.out.offset(); }
  void addContent(AsmReader &r);
  std::string string(AsmReader &r);
  std::string name(AsmReader &r);
  uint32_t section(AsmReader &r);
  void align(AsmReader &r, bool is_log2);
  void setSize(AsmReader &r);
  bool changeSymbols(AsmReader &r, std::string_view directive);
  void addVersions(AsmReader &r);

public:
  ElfAsmFile(const ModuleInfo &m, ElfWriter &elf);
  uint32_t symbol(std::string_view name) override;
  void defineLabel(AsmReader &r, std::string_view name) override;
  bool directive(AsmReader &r, std::string_view name) override;
  void finish(AsmReader &r) override;
};
} // namespace

ElfAsmFile::ElfAsmFile(const ModuleInfo &m, ElfWriter &elf)
    : elf(elf), sections{elf.getSection(".text", SHT_PROGBITS, SHF_ALLOC | SHF_EXECINSTR)},
      declared(m.required_symbols.begin(), m.required_symbols.end()) {
  for (uint32_t i = 0; i != m.symbols.size(); ++i)
    symbols.try_emplace(std::string(m.symbols[i].name), i);
}

// Creates an undefined symbol if there is none with this name.
uint32_t ElfAsmFile::symbol(std::string_view name) {
  const auto [it, is_new] = symbols.try_emplace(std::string(name), elf.symbols.size());
  if (is_new)
    elf.symbols.push({});
  ElfWriter::Symbol &s = elf.symbols[it->second];
  if (!s.name)
    s.name = elf.addString(name);
  if (is_new && name.starts_with(".L"))
    s.binding = STB_LOCAL, s.is_private = true;
  named.push_back(it->second);
  return it->second;
}

void ElfAsmFile::defineLabel(AsmReader &r, std::string_view name) {
  const uint32_t n = symbol(name);
  ElfWriter::Symbol &s = elf.symbols[n];
  if (s.section != ElfWriter::undefined)
    return r.fail("second definition of '" + std::string(name) + "'");
  s.section = sections.back(), s.value = offset(r);
  labels.push_back(n);
}

// Moves the code and data read so far to the current section.
void ElfAsmFile::addContent(AsmReader &r) {
  r.forgetLabels();
  ElfWriter::Section &s = current();
  for (const Fixup &x : r.out.fixups)
    s.relocate(s.content.size() + x.offset, x.symbol, x.addend, x.type);
  s.content.append(r.out.code.begin(), r.out.code.size());
  r.out.code.clear(), r.out.fixups.clear();
}

std::string ElfAsmFile::string(AsmReader &r) {
  r.skipSpace();
  std::string s;
  if (!r.accept('"'))
    r.fail("string");
  while (r.error.empty() && !r.accept('"')) {
    char c = r.peek();
    if (r.at++ >= r.text.size())
      r.fail("string");
    if (c == '\\') {
      c = r.peek(), ++r.at;
      if (c >= '0' && c <= '7') {
        unsigned value = c - '0';
        for (int i = 0; i != 2 && r.peek() >= '0' && r.peek() <= '7'; ++i)
          value = 8 * value + (r.text[r.at++] - '0');
        c = char(value);
      } else if (const size_t i = std::string_view("bfnrt").find(c); i != std::string_view::npos) {
        c = "\b\f\n\r\t"[i];
      } else if (c != '"' && c != '\\') {
        r.fail("string");
      }
    }
    s += c;
  }
  return s;
}

// Reads a name, which can have quotes, and the space around it.
std::string ElfAsmFile::name(AsmReader &r) {
  r.skipSpace();
  std::string s;
  if (r.peek() == '"')
    s = string(r);
  else
    while (!r.atEnd() && !strchr(" \t,", r.peek()))
      s += r.text[r.at++];
  r.skipSpace();
  return s;
}

// Returns false if `directive` is none for symbols.
bool ElfAsmFile::changeSymbols(AsmReader &r, std::string_view directive) {
  if (directive == ".symver") {
    const uint32_t n = symbol(name(r));
    if (!r.accept(','))
      r.fail("directive '.symver'");
    versions.push_back({n, name(r)});
    return true;
  }
  if (directive == ".type") {
    const uint32_t n = symbol(name(r));
    r.accept(',');
    const std::string type = name(r);
    if (type.size() < 2 || !strchr("@%", type[0]))
      r.fail("directive '.type'");
    else if (type.substr(1) == "function" || type.substr(1) == "object")
      elf.symbols[n].type = type[1] == 'f' ? STT_FUNC : STT_OBJECT;
    else if (type.substr(1) == "gnu_indirect_function")
      elf.symbols[n].type = STT_GNU_IFUNC;
    else
      r.fail("symbol type '" + type + "'");
    return true;
  }
  const bool is_weak = directive == ".weak", is_global = directive == ".globl" || directive == ".global";
  if (!is_weak && !is_global && directive != ".hidden" && directive != ".protected")
    return false;
  do {
    const uint32_t n = symbol(name(r));
    if (!r.error.empty())
      break;
    ElfWriter::Symbol &s = elf.symbols[n];
    // clang refuses the change of a strong definition.
    if (is_weak && s.section != ElfWriter::undefined && s.binding != STB_WEAK)
      return r.fail("directive '.weak'"), true;
    if (is_weak || is_global)
      declared.insert(n), s.is_required = true;
    if (is_weak)
      s.binding = STB_WEAK;
    else if (!is_global)
      s.visibility = directive == ".hidden" ? STV_HIDDEN : STV_PROTECTED;
    else if (s.binding == STB_LOCAL)
      s.binding = STB_GLOBAL, s.is_private = false;
  } while (r.accept(','));
  return true;
}

// .symver SYMBOL, NAME@VERSION gives a definition a second name, and an undefined symbol a new one.
void ElfAsmFile::addVersions(AsmReader &r) {
  for (const Version &v : versions) {
    const size_t version = v.name.find('@');
    if (!r.error.empty() || version == v.name.npos || v.name.find("@@@") != v.name.npos)
      return r.fail("version '" + v.name + "'");
    ElfWriter::Symbol s = elf.symbols[v.symbol];
    const bool is_undefined = s.section == ElfWriter::undefined;
    if (s.section == ElfWriter::common || (is_undefined && v.name[version + 1] == '@'))
      return r.fail("version '" + v.name + "'");
    s.name = elf.addString(v.name);
    if (is_undefined)
      elf.symbols[v.symbol] = s;
    else
      elf.symbols.push(s);
  }
}

// Reads the operands of .section: NAME, "FLAGS", @TYPE, ENTRY_SIZE.
uint32_t ElfAsmFile::section(AsmReader &r) {
  const std::string name = this->name(r);
  if (name.empty() || !r.accept(','))
    return r.fail("section '" + name + "' without flags"), 0;
  uint64_t flags = 0;
  for (const char c : string(r)) {
    constexpr std::string_view letters = "awxMSTR";
    constexpr uint64_t values[] = {SHF_ALLOC,   SHF_WRITE, SHF_EXECINSTR, SHF_MERGE,
                                   SHF_STRINGS, SHF_TLS,   SHF_GNU_RETAIN};
    const size_t i = letters.find(c);
    if (i == letters.npos)
      return r.fail("section flag"), 0;
    flags |= values[i];
  }
  uint32_t type = sectionType(name), entry_size = 0;
  r.skipSpace();
  if (r.accept(',')) {
    r.skipSpace();
    if (!r.accept('@') && !r.accept('%'))
      r.fail("section type");
    const std::string_view t = r.word();
    type = t == "note" ? SHT_NOTE : SHT_PROGBITS;
    if (t != "note" && t != "progbits")
      r.fail("section type");
    r.skipSpace();
  }
  if (flags & SHF_MERGE && (!r.accept(',') || !(entry_size = r.expression())))
    r.fail("section without a size of entries");
  return r.error.empty() ? elf.getSection(name, type, flags, entry_size) : 0;
}

// Reads the operands of .p2align or .balign: ALIGNMENT, VALUE, MAX. The padding of code is always nops, and MAX, which
// is only for speed, is ignored.
void ElfAsmFile::align(AsmReader &r, bool is_log2) {
  const uint64_t n = r.expression();
  const uint64_t alignment = is_log2 && n < 32 ? uint64_t(1) << n : n;
  const bool is_code = current().flags & SHF_EXECINSTR;
  if (!std::has_single_bit(alignment) || alignment > 4096 || (!is_code && r.peek() == ','))
    return r.fail("alignment");
  while (!r.atEnd())
    ++r.at;
  current().align = std::max(current().align, uint32_t(alignment));
  while (offset(r) % alignment)
    r.out.code.push(is_code ? 0x90 : 0);
}

// Reads the operands of .size: NAME, NUMBER or NAME, .-LABEL.
void ElfAsmFile::setSize(AsmReader &r) {
  const uint32_t n = symbol(name(r));
  uint64_t size = 0;
  if (!r.accept(','))
    r.fail("directive '.size'");
  r.skipSpace();
  if (r.accept('.')) {
    r.skipSpace();
    if (!r.accept('-'))
      r.fail("directive '.size'");
    const ElfWriter::Symbol &start = elf.symbols[symbol(name(r))];
    if (start.section != sections.back())
      r.fail("directive '.size'");
    size = offset(r) - start.value;
  } else {
    size = r.expression();
  }
  elf.symbols[n].size = size;
}

bool ElfAsmFile::directive(AsmReader &r, std::string_view name) {
  const bool is_text = name == ".text", is_push = name == ".pushsection";
  if (is_text || is_push || name == ".data" || name == ".section") {
    addContent(r);
    const uint32_t n = is_push || name == ".section"
                           ? section(r)
                           : elf.getSection(name, SHT_PROGBITS, SHF_ALLOC | (is_text ? SHF_EXECINSTR : SHF_WRITE));
    if (!is_push)
      sections.pop_back();
    sections.push_back(n);
  } else if (name == ".popsection") {
    addContent(r);
    if (sections.size() == 1)
      return r.fail("directive '.popsection'"), true;
    sections.pop_back();
  } else if (name == ".ascii" || name == ".asciz" || name == ".string") {
    do {
      const std::string s = string(r);
      for (const char c : s)
        r.out.code.push(c);
      if (name != ".ascii")
        r.out.code.push(0);
    } while (r.accept(','));
  } else if (name.ends_with("align")) {
    align(r, name == ".p2align");
  } else if (name == ".size") {
    setSize(r);
  } else {
    return changeSymbols(r, name);
  }
  return true;
}

void ElfAsmFile::finish(AsmReader &r) {
  addContent(r);
  for (const uint32_t n : labels)
    if (elf.symbols[n].binding == STB_GLOBAL && !declared.contains(n))
      elf.symbols[n].binding = STB_LOCAL;
  for (const uint32_t n : named)
    if (elf.symbols[n].binding == STB_LOCAL && elf.symbols[n].section == ElfWriter::undefined)
      r.fail("local symbol without a definition");
  addVersions(r);
}

void ElfObjectWriter::addAssembler(std::string &error) {
  if (m.assembler.empty())
    return;
  std::string text;
  for (std::string_view s : m.assembler)
    text.append(s) += '\n';
  X86Encoder code;
  ElfAsmFile file(m, elf);
  if (const std::string reason = Assembler(m, code, text, {}, /*has_operands=*/false, &file).run(); !reason.empty())
    error = "assembler outside of functions: " + reason;
}

void ElfObjectWriter::complete(std::string &error) {
  syncSymbols();
  // An empty .text is what tools expect.
  elf.getSection(".text", SHT_PROGBITS, SHF_ALLOC | SHF_EXECINSTR);
  section(0).align = std::max(section(0).align, 1u);
  for (const Definition &d : m.definitions)
    if (d.kind == Definition::Variable)
      addVariable(d);
  addStructors();
  addConstants();
  for (const Definition &d : m.definitions)
    if (d.kind == Definition::Alias || d.kind == Definition::IFunc)
      addAlias(d, error);
  if (eh_frame != ~0u)
    section(eh_frame).content.align(8);
  addDebugSections();
  addAssembler(error);
  if (!m.ident.empty()) {
    Section &s = section(elf.getSection(".comment", SHT_PROGBITS, SHF_MERGE | SHF_STRINGS, 1));
    s.content.u8(0);
    s.content.string(m.ident);
  }
  if (m.cf_protection) {
    Section &s = section(elf.getSection(".note.gnu.property", SHT_NOTE, SHF_ALLOC));
    s.align = 8;
    constexpr uint32_t NT_GNU_PROPERTY_TYPE_0 = 5, GNU_PROPERTY_X86_FEATURE_1_AND = 0xc0000002;
    for (const uint32_t x : {4u, 16u, NT_GNU_PROPERTY_TYPE_0})
      s.content.u32(x);
    s.content.string("GNU");
    for (const uint32_t x : {GNU_PROPERTY_X86_FEATURE_1_AND, 4u, uint32_t(m.cf_protection), 0u})
      s.content.u32(x);
  }
  elf.getSection(".note.GNU-stack", SHT_PROGBITS, 0);
  for (uint32_t n : m.required_symbols) {
    elf.symbols[n].is_required = true;
    if (!elf.symbols[n].name)
      elf.symbols[n].name = elf.addString(m.symbols[n].name);
  }
  for (Section &s : elf.sections)
    for (Fixup &x : s.relocs)
      if (x.symbol < elf.symbols.size() && !elf.symbols[x.symbol].name)
        elf.symbols[x.symbol].name = elf.addString(m.symbols[x.symbol].name);
}

ByteWriter ElfObjectWriter::finish(std::string &error) {
  complete(error);
  return elf.write(m.source_name.substr(m.source_name.rfind('/') + 1));
}
