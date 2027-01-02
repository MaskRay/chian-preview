//===- DebugInfo.cpp - .debug_info and what it refers to -------------------===//
#include "Object/DebugWriter.h"
#include "Support/Containers.h"
#include "Support/DenseMap.h"

namespace lamvil {
// Names and numbers of DWARF 5, and the GNU extensions that stand for some of them in DWARF 4.
enum : uint16_t {
  tag_array_type = 0x01,
  tag_class_type = 0x02,
  tag_enumeration_type = 0x04,
  tag_formal_parameter = 0x05,
  tag_lexical_block = 0x0b,
  tag_member = 0x0d,
  tag_pointer_type = 0x0f,
  tag_reference_type = 0x10,
  tag_compile_unit = 0x11,
  tag_structure_type = 0x13,
  tag_subroutine_type = 0x15,
  tag_typedef = 0x16,
  tag_union_type = 0x17,
  tag_unspecified_parameters = 0x18,
  tag_inheritance = 0x1c,
  tag_inlined_subroutine = 0x1d,
  tag_ptr_to_member_type = 0x1f,
  tag_subrange_type = 0x21,
  tag_base_type = 0x24,
  tag_const_type = 0x26,
  tag_enumerator = 0x28,
  tag_subprogram = 0x2e,
  tag_template_type_parameter = 0x2f,
  tag_template_value_parameter = 0x30,
  tag_variable = 0x34,
  tag_volatile_type = 0x35,
  tag_restrict_type = 0x37,
  tag_namespace = 0x39,
  tag_imported_module = 0x3a,
  tag_unspecified_type = 0x3b,
  tag_rvalue_reference_type = 0x42,
  tag_atomic_type = 0x47,
  tag_call_site = 0x48,
  tag_call_site_parameter = 0x49,
  tag_gnu_call_site = 0x4109,
  tag_gnu_call_site_parameter = 0x410a,
};
enum : uint16_t {
  at_location = 0x02,
  at_name = 0x03,
  at_byte_size = 0x0b,
  at_bit_size = 0x0d,
  at_stmt_list = 0x10,
  at_low_pc = 0x11,
  at_high_pc = 0x12,
  at_language = 0x13,
  at_import = 0x18,
  at_comp_dir = 0x1b,
  at_const_value = 0x1c,
  at_containing_type = 0x1d,
  at_inline = 0x20,
  at_producer = 0x25,
  at_prototyped = 0x27,
  at_abstract_origin = 0x31,
  at_artificial = 0x34,
  at_calling_convention = 0x36,
  at_count = 0x37,
  at_data_member_location = 0x38,
  at_decl_file = 0x3a,
  at_decl_line = 0x3b,
  at_declaration = 0x3c,
  at_encoding = 0x3e,
  at_external = 0x3f,
  at_frame_base = 0x40,
  at_specification = 0x47,
  at_type = 0x49,
  at_virtuality = 0x4c,
  at_vtable_elem_location = 0x4d,
  at_ranges = 0x55,
  at_call_column = 0x57,
  at_call_file = 0x58,
  at_call_line = 0x59,
  at_data_bit_offset = 0x6b,
  at_enum_class = 0x6d,
  at_linkage_name = 0x6e,
  at_addr_base = 0x73,
  at_rnglists_base = 0x74,
  at_call_all_calls = 0x7a,
  at_call_return_pc = 0x7d,
  at_call_value = 0x7e,
  at_call_origin = 0x7f,
  at_call_tail_call = 0x82,
  at_call_target = 0x83,
  at_loclists_base = 0x8c,
  at_export_symbols = 0x89,
  at_gnu_vector = 0x2107,
  at_gnu_call_site_value = 0x2111,
  at_gnu_call_site_target = 0x2113,
  at_gnu_tail_call = 0x2115,
  at_gnu_all_call_sites = 0x2117,
};
enum : uint8_t {
  form_addr = 0x01,
  form_data2 = 0x05,
  form_string = 0x08,
  form_data1 = 0x0b,
  form_sdata = 0x0d,
  form_udata = 0x0f,
  form_ref4 = 0x13,
  form_sec_offset = 0x17,
  form_exprloc = 0x18,
  form_flag_present = 0x19,
  form_addrx = 0x1b,
  form_loclistx = 0x22,
  form_rnglistx = 0x23,
  // Both of .debug_rnglists and .debug_loclists.
  list_end = 0,
  list_base_addressx = 1,
  list_offset_pair = 4,
  rle_startx_length = 3,
  op_addr = 0x03,
  op_deref = 0x06,
  op_const8u = 0x0e,
  op_constu = 0x10,
  op_consts = 0x11,
  op_dup = 0x12,
  op_minus = 0x1c,
  op_plus = 0x22,
  op_plus_uconst = 0x23,
  op_lit0 = 0x30,
  op_reg0 = 0x50,
  op_breg0 = 0x70,
  op_regx = 0x90,
  op_fbreg = 0x91,
  op_bregx = 0x92,
  op_piece = 0x93,
  op_form_tls_address = 0x9b,
  op_call_frame_cfa = 0x9c,
  op_implicit_value = 0x9e,
  op_stack_value = 0x9f,
  op_addrx = 0xa1,
  op_entry_value = 0xa3,
  op_gnu_push_tls_address = 0xe0,
  op_gnu_entry_value = 0xf3,
  ut_compile = 1,
  inl_inlined = 1,
  virtuality_virtual = 1,
  cc_pass_by_reference = 4,
  cc_pass_by_value = 5,
};
// The size of the headers of .debug_addr, and of .debug_rnglists and .debug_loclists.
constexpr uint32_t address_header = 8, list_header = 12;

using Entry = DebugEntry;

// By kind.
static constexpr uint8_t tags[] = {
    tag_compile_unit,
    tag_base_type,
    tag_unspecified_type,
    tag_pointer_type,
    tag_reference_type,
    tag_rvalue_reference_type,
    tag_ptr_to_member_type,
    tag_const_type,
    tag_volatile_type,
    tag_restrict_type,
    tag_atomic_type,
    tag_typedef,
    tag_array_type,
    tag_array_type,
    tag_subrange_type,
    tag_subroutine_type,
    tag_unspecified_parameters,
    tag_structure_type,
    tag_class_type,
    tag_union_type,
    tag_enumeration_type,
    tag_enumerator,
    tag_member,
    tag_member,
    tag_inheritance,
    tag_inheritance,
    tag_namespace,
    tag_imported_module,
    tag_template_type_parameter,
    tag_template_value_parameter,
    tag_subprogram,
    tag_lexical_block,
    tag_formal_parameter,
    tag_variable,
};
static_assert(std::size(tags) == Entry::Variable + 1);
// By EncodingTy. DWARF has no complex integers.
static constexpr uint8_t encodings[] = {0x05, 0x07, 0x06, 0x08, 0x02, 0x04, 0x03, 0x80, 0x10};
static_assert(std::size(encodings) == Entry::Character + 1);

static void describeRegister(ByteWriter &out, uint8_t reg) {
  if (reg < 32)
    out.u8(op_reg0 + reg);
  else
    out.u8(op_regx), out.uleb(reg);
}

// Returns the GNU extension that DWARF 4 uses for `attribute`, or `attribute` itself: debuggers ignore what they do not
// know.
static uint16_t dwarf4Attribute(uint16_t attribute) {
  switch (attribute) {
  case at_call_all_calls:
    return at_gnu_all_call_sites;
  case at_call_return_pc:
    return at_low_pc;
  case at_call_value:
    return at_gnu_call_site_value;
  case at_call_origin:
    return at_abstract_origin;
  case at_call_tail_call:
    return at_gnu_tail_call;
  case at_call_target:
    return at_gnu_call_site_target;
  default:
    return attribute;
  }
}

// Entries with the same attributes and forms share an abbreviation.
class DebugInfoWriter {
  DebugWriter &w;
  ModuleInfo &m;
  DebugWriter::Section &info, &addresses;
  ByteWriter &abbrevs;
  const bool is_dwarf4;
  // Whether there is .debug_loclists or .debug_loc.
  const bool has_place_lists;

  // The abbreviation of the current entry without its number and end, and the values of the attributes.
  ByteWriter shape, values;
  // Fixup::offset is one in `values`.
  SmallVector<Fixup, 2> value_relocs;
  // The relocations of the expression that is being built; Fixup::offset is relative to its begin. moveRelocs() empties
  // it.
  SmallVector<Fixup, 2> expression_relocs;
  // Offsets in `values`, and the entries whose offsets belong there.
  SmallVector<std::pair<uint32_t, uint32_t>, 2> value_references;
  std::unordered_map<std::string, uint32_t> codes;

  ByteWriter &add(uint16_t attribute, uint8_t form) {
    shape.uleb(is_dwarf4 ? dwarf4Attribute(attribute) : attribute), shape.uleb(form);
    return values;
  }
  void begin(uint16_t tag, bool has_children) {
    shape.bytes.clear(), values.bytes.clear();
    shape.uleb(tag), shape.u8(has_children);
    value_relocs.clear();
    value_references.clear();
  }
  void string(uint16_t attribute, std::string_view s) { add(attribute, form_string).string(s); }
  void number(uint16_t attribute, uint64_t v) { add(attribute, form_udata).uleb(v); }
  void flag(uint16_t attribute) { add(attribute, form_flag_present); }
  // `index`: a result of addAddress().
  void address(uint16_t attribute, uint32_t index) {
    if (!is_dwarf4)
      return add(attribute, form_addrx).uleb(index);
    ByteWriter &out = add(attribute, form_addr);
    value_relocs.push_back(addresses.relocs[index]);
    value_relocs.back().offset = out.size();
    out.u64(0);
  }
  void describeIndexed(ByteWriter &out, uint32_t index) {
    if (!is_dwarf4)
      return out.u8(op_addrx), out.uleb(index);
    out.u8(op_addr);
    expression_relocs.push_back(addresses.relocs[index]);
    expression_relocs.back().offset = out.size();
    out.u64(0);
  }
  // Calls `add_to` for each relocation of the expression, which now begins at `offset`.
  template <class T> void moveRelocs(uint32_t offset, T add_to) {
    for (Fixup x : expression_relocs)
      x.offset += offset, add_to(x);
    expression_relocs.clear();
  }
  void sectionOffset(uint16_t attribute, DebugWriter::SectionId section, uint32_t offset) {
    ByteWriter &out = add(attribute, form_sec_offset);
    value_relocs.push_back({out.size(), section, offset, Reloc::Abs32});
    out.u32(0);
  }
  void reference(uint16_t attribute, uint32_t entry) {
    ByteWriter &out = add(attribute, form_ref4);
    value_references.push_back({out.size(), entry});
    out.u32(0);
  }
  void expression(uint16_t attribute, const ByteWriter &e) {
    ByteWriter &out = add(attribute, form_exprloc);
    out.uleb(e.size());
    moveRelocs(out.size(), [&](const Fixup &x) { value_relocs.push_back(x); });
    out.append(e.bytes.begin(), e.size());
  }
  void end();

  // The tree, by index in ModuleInfo::debug_entries; 0 is none.
  OwnedVec<uint32_t> first_child, next_sibling;
  OwnedVec<bool> is_needed;
  OwnedVec<uint32_t> worklist;
  // Where the entry is in .debug_info, and behind all entries, where the function of each symbol is.
  OwnedVec<uint32_t> offsets;
  // The symbols of functions that are called.
  OwnedVec<uint32_t> callees;
  OwnedVec<bool> is_called;
  // By index in `sequences`: where the entry with the code is.
  OwnedVec<uint32_t> code_offsets;
  // Offsets in .debug_info, and the entries whose offsets belong there.
  std::vector<std::pair<uint32_t, uint32_t>> references;
  // Index + 1 of a function in `sequences`.
  OwnedVec<uint32_t> sequence_of;
  // The elements of `variables` for a variable, sorted, by Row::call << 32 | entry.
  DenseMap<uint64_t, Slice> places;
  // By symbol: whether this file has the variable.
  OwnedVec<bool> is_defined;

  // A function, a block or an inlined call that has code: a tree for each function, whose root has the number of the
  // function in `sequences`. 0 is no child or sibling, and in `call`, as Row::call, none.
  struct Scope {
    // The Block or Function.
    uint32_t entry, call;
    uint32_t parent, first_child = 0, next_sibling = 0;
    // Its ranges are a cycle that this enters at its end.
    uint32_t last_range = 0;
  };
  OwnedVec<Scope> scopes;
  // Those of the last function, by call << 32 | entry.
  DenseMap<uint64_t, uint32_t> scope_numbers;
  // By entry: whether there is an inlined call of the function; whether the block has code somewhere.
  OwnedVec<bool> is_inlined, has_code;
  struct Range {
    uint32_t begin, end, next;
  };
  OwnedVec<Range> ranges;
  // DWARF 5: what is behind the header and the offsets of the lists. DWARF 4: the whole section.
  DebugWriter::Section range_lists, place_lists;
  OwnedVec<uint32_t> range_offsets, place_offsets;
  // Begins a list whose ranges are relative to a function.
  void beginList(DebugWriter::Section &list, uint32_t sequence) {
    ByteWriter &out = list.content;
    if (!is_dwarf4)
      return out.u8(list_base_addressx), out.uleb(sequence);
    out.u64(~uint64_t(0));
    list.relocate(w.sequences[sequence].symbol, w.sequences[sequence].addend, Reloc::Abs64);
    out.u64(0);
  }
  void addRange(DebugWriter::Section &list, uint32_t begin, uint32_t end) {
    ByteWriter &out = list.content;
    if (is_dwarf4)
      out.u64(begin), out.u64(end);
    else
      out.u8(list_offset_pair), out.uleb(begin), out.uleb(end);
  }
  void endList(DebugWriter::Section &list) { list.content.fill(is_dwarf4 ? 16 : 1, list_end); }
  // `offset`: in range_lists or place_lists.
  void listOffset(uint16_t attribute, uint32_t offset) {
    const bool is_range = attribute == at_ranges;
    if (is_dwarf4)
      return sectionOffset(attribute, is_range ? DebugWriter::RngLists : DebugWriter::LocLists, offset);
    OwnedVec<uint32_t> &offsets = is_range ? range_offsets : place_offsets;
    add(attribute, is_range ? form_rnglistx : form_loclistx).uleb(offsets.size());
    offsets.push(offset);
  }

  // Returns the index in .debug_addr. In DWARF 4, addresses.relocs is only a list, which never gets to the file.
  uint32_t addAddress(uint32_t symbol, int64_t addend) {
    addresses.relocate(symbol, addend, Reloc::Abs64);
    addresses.content.u64(0);
    return addresses.relocs.size() - 1;
  }
  uint32_t scopeOf(uint32_t call, uint32_t entry, uint32_t root);
  void findScopes();
  void need(uint32_t entry) {
    if (entry && !std::exchange(is_needed[entry], true))
      worklist.push(entry);
  }
  void findNeeded();
  bool isPart(uint32_t entry) const;
  bool declares(uint32_t block) const;
  void findPlaces();
  void writeUnit();
  void describeFunction(const Subprogram &p, uint32_t entry);
  void describeCode(uint32_t sequence);
  void describeRanges(uint32_t scope, uint32_t sequence);
  void writeFunction(uint32_t entry);
  void writeCode(uint32_t sequence);
  void writeInlinedCall(uint32_t scope, uint32_t sequence);
  bool isDescribed(const ValuePlace &p) const;
  void writeCalls(uint32_t sequence);
  void writeCallees();
  // What is in a scope. `has_origin`: another entry describes it, and this one only has places.
  void writeScope(uint32_t scope, uint32_t sequence, bool has_origin);
  // The function around a variable, or 0.
  uint32_t functionOf(uint32_t entry) const;
  std::span<const VariablePlace> placesOf(uint32_t call, uint32_t entry) const {
    const auto it = places.find(uint64_t(call) << 32 | entry);
    return it != places.end() ? w.variables.slice(it->second.begin, it->second.size) : std::span<const VariablePlace>();
  }
  void writePlace(uint32_t call, uint32_t entry, uint32_t sequence);
  void writeConstant(const Entry &e);
  void writeVariable(uint32_t entry);
  void writeLocation(uint32_t call, uint32_t entry, uint32_t sequence);
  uint8_t dwarfRegister(Reg r) const { return dwarfNumber(r, m.target.isAArch64()); }
  void describeAddress(ByteWriter &out, const ValuePlace &p);
  void describePlace(ByteWriter &out, const VariablePlace &p);
  void describePlaces(ByteWriter &out, std::span<const VariablePlace *const> pieces);
  void writePlaces(std::span<const VariablePlace> all, uint32_t sequence);
  // Of the scope whose variables are written: where its first range begins and its last one ends.
  struct {
    uint32_t begin, end;
  } extent = {};
  void writeEntry(uint32_t entry);
  void writeChildren(uint32_t entry);

public:
  explicit DebugInfoWriter(DebugWriter &w)
      : w(w), m(w.m), info(w.sections[DebugWriter::Info]), addresses(w.sections[DebugWriter::Addr]),
        abbrevs(w.sections[DebugWriter::Abbrev].content), is_dwarf4(w.isDwarf4()),
        has_place_lists(std::ranges::any_of(
            w.variables, [](const VariablePlace &p) { return p.begin || p.end != VariablePlace::whole_function; })) {}
  void run();
};

void DebugInfoWriter::end() {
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
    info.relocs.push({out.size() + x.offset, x.symbol, x.addend, x.type});
  for (const auto &[offset, entry] : value_references)
    references.push_back({out.size() + offset, entry});
  out.append(values.bytes.begin(), values.size());
}

uint32_t DebugInfoWriter::scopeOf(uint32_t call, uint32_t entry, uint32_t root) {
  const bool is_block = m.debug_entries[entry].kind == Entry::Block;
  if (!call && !is_block)
    return root;
  auto [it, is_new] = scope_numbers.try_emplace(uint64_t(call) << 32 | entry, 0);
  if (!is_new)
    return it->second;
  uint32_t parent;
  if (is_block) {
    has_code[entry] = true;
    parent = scopeOf(call, m.debug_entries[entry].parent, root);
  } else {
    is_inlined[entry] = true;
    const auto &c = w.inlined_calls[call - 1];
    parent = scopeOf(c.parent, m.locations[c.location].scope, root);
  }
  const uint32_t scope = scopes.push({entry, call, parent});
  scopes[scope].next_sibling = std::exchange(scopes[parent].first_child, scope);
  return scope_numbers[uint64_t(call) << 32 | entry] = scope;
}

// Each row belongs to its scope and those around it.
void DebugInfoWriter::findScopes() {
  ranges.push({});
  is_inlined.assign(m.debug_entries.size(), false);
  has_code.assign(m.debug_entries.size(), false);
  for (const auto &s : w.sequences)
    scopes.push({m.subprograms[s.subprogram].entry, 0, 0});
  for (uint32_t root = 0; root != w.sequences.size(); ++root) {
    const auto &s = w.sequences[root];
    // Without entries there are no scopes.
    if (!scopes[root].entry)
      continue;
    scope_numbers.clear();
    // The last row's, and its keys.
    uint32_t innermost = root, call = 0, entry = scopes[root].entry;
    for (uint32_t i = s.first_row, e = s.first_row + s.num_rows; i != e; ++i) {
      const auto &row = w.rows[i];
      const uint32_t begin = row.offset, end = i + 1 != e ? w.rows[i + 1].offset : s.size;
      if (begin == end)
        continue;
      if (const uint32_t scope = m.locations[row.location].scope; row.call != call || scope != entry)
        call = row.call, entry = scope, innermost = scopeOf(call, entry, root);
      for (uint32_t x = innermost; x != root; x = scopes[x].parent) {
        uint32_t &last = scopes[x].last_range;
        if (last && ranges[last].end == begin) {
          ranges[last].end = end;
          continue;
        }
        const uint32_t first = last ? ranges[last].next : ranges.size();
        const uint32_t r = ranges.push({begin, end, first});
        if (last)
          ranges[last].next = r;
        last = r;
      }
    }
  }
}

// Functions with code and variables that the file defines are written, and what they lead to.
void DebugInfoWriter::findNeeded() {
  const uint32_t num_entries = m.debug_entries.size();
  first_child.assign(num_entries, 0);
  next_sibling.assign(num_entries, 0);
  is_needed.assign(num_entries, false);
  offsets.assign(num_entries + m.symbols.size(), 0);
  is_called.assign(m.symbols.size(), false);
  code_offsets.assign(w.sequences.size(), 0);
  sequence_of.assign(num_entries, 0);
  is_defined.assign(m.symbols.size(), false);
  for (const Definition &d : m.definitions)
    is_defined[d.symbol] = d.kind == Definition::Variable;
  for (uint32_t i = num_entries; i-- > 1;)
    next_sibling[i] = std::exchange(first_child[m.debug_entries[i].parent], i);
  for (uint32_t i = 0; i != w.sequences.size(); ++i) {
    const auto &s = w.sequences[i];
    const uint32_t entry = m.subprograms[s.subprogram].entry;
    if (entry)
      sequence_of[entry] = i + 1, need(entry);
  }
  for (uint32_t i = 0; i != num_entries; ++i) {
    const Entry &e = m.debug_entries[i];
    if (is_inlined[i] || e.kind == Entry::UsingNamespace)
      need(i);
    const Entry::KindTy scope = m.debug_entries[e.parent].kind;
    // A dead variable has no place.
    if (e.kind == Entry::Variable && !(e.flags & Entry::HasValue) && e.value &&
        (is_defined[e.value - 1] || m.symbols[e.value - 1].is_dead) && scope != Entry::Function &&
        scope != Entry::Block)
      need(i);
  }
  while (!worklist.empty()) {
    const uint32_t i = worklist.pop();
    const Entry &e = m.debug_entries[i];
    need(e.parent);
    need(e.type);
    if (e.kind == Entry::MemberPointer || (e.kind == Entry::Range && !(e.flags & Entry::HasValue)))
      need(e.extra);
    // A function without code is only the scope of a type.
    if (e.kind != Entry::Namespace &&
        (e.kind != Entry::Function || e.flags & Entry::Declaration || sequence_of[i] || is_inlined[i]))
      for (uint32_t c = first_child[i]; c; c = next_sibling[c])
        if (isPart(c))
          need(c);
  }
}

// Whether what the entry is in is not complete without it.
bool DebugInfoWriter::isPart(uint32_t entry) const {
  const Entry &e = m.debug_entries[entry];
  switch (e.kind) {
  case Entry::Struct:
  case Entry::Class:
  case Entry::Union:
  case Entry::Enum:
    return false;
  case Entry::Function:
    return e.flags & Entry::Declaration;
  case Entry::Variable:
    // The number of elements of an array has no name.
    return !e.name.empty();
  case Entry::Block:
    return has_code[entry];
  default:
    return true;
  }
}

void DebugInfoWriter::findPlaces() {
  auto key = [](const VariablePlace &p) { return uint64_t(p.variable.loc) << 32 | p.variable.variable; };
  for (const auto &s : w.sequences) {
    VariablePlace *begin = w.variables.begin() + s.first_variable, *end = begin + s.num_variables;
    std::sort(begin, end, [&](const VariablePlace &a, const VariablePlace &b) {
      return std::tuple(key(a), a.begin, a.fragment_begin) < std::tuple(key(b), b.begin, b.fragment_begin);
    });
    for (VariablePlace *p = begin, *next; p != end; p = next) {
      next = std::find_if(p, end, [&](const VariablePlace &x) { return key(x) != key(*p); });
      places[key(*p)] = {uint32_t(p - w.variables.begin()), uint32_t(next - p)};
    }
  }
}

void DebugInfoWriter::writeUnit() {
  const SourceFile &file = m.files[m.unit.file];
  begin(tag_compile_unit, /*has_children=*/true);
  string(at_producer, m.unit.producer);
  add(at_language, form_data2).u16(m.unit.language);
  string(at_name, file.name);
  string(at_comp_dir, file.dir);
  sectionOffset(at_stmt_list, DebugWriter::Line, 0);
  // The bases come before the first attribute that is an index.
  if (!is_dwarf4) {
    sectionOffset(at_addr_base, DebugWriter::Addr, address_header);
    if (!w.sequences.empty())
      sectionOffset(at_rnglists_base, DebugWriter::RngLists, list_header);
    if (has_place_lists)
      sectionOffset(at_loclists_base, DebugWriter::LocLists, list_header);
  }
  if (!w.sequences.empty()) {
    add(at_low_pc, form_addr).u64(0);
    listOffset(at_ranges, 0);
    ByteWriter &out = range_lists.content;
    for (uint32_t i = 0; i != w.sequences.size(); ++i) {
      const auto &s = w.sequences[i];
      if (!is_dwarf4) {
        out.u8(rle_startx_length), out.uleb(i), out.uleb(s.size);
        continue;
      }
      for (const uint32_t offset : {0u, s.size})
        range_lists.relocate(s.symbol, s.addend + offset, Reloc::Abs64), out.u64(0);
    }
    endList(range_lists);
  }
  end();
}

void DebugInfoWriter::describeFunction(const Subprogram &p, uint32_t entry) {
  const Entry *e = entry ? &m.debug_entries[entry] : nullptr;
  const bool has_declaration = e && e->flags & Entry::Definition;
  if (has_declaration)
    reference(at_specification, e->type);
  else
    string(at_name, p.name);
  if (!p.linkage_name.empty())
    string(at_linkage_name, p.linkage_name);
  number(at_decl_file, w.file_number[p.file]);
  number(at_decl_line, p.line);
  if (e && e->type && !has_declaration)
    reference(at_type, e->type);
  if (e && e->flags & Entry::HasPrototype)
    flag(at_prototyped);
  if (p.is_external && !has_declaration)
    flag(at_external);
  if (e && e->flags & Entry::Artificial)
    flag(at_artificial);
}

void DebugInfoWriter::describeCode(uint32_t sequence) {
  const auto &s = w.sequences[sequence];
  address(at_low_pc, sequence);
  number(at_high_pc, s.size);
  if (s.num_calls)
    flag(at_call_all_calls);
  if (s.num_variables || s.num_calls) {
    ByteWriter base;
    base.u8(s.has_cfa_places ? op_call_frame_cfa : op_reg0 + (m.target.isAArch64() ? 29 : dwarf_rbp));
    expression(at_frame_base, base);
  }
}

// With or without code. If it is inlined somewhere, its code refers to this.
void DebugInfoWriter::writeFunction(uint32_t entry) {
  const uint32_t sequence = sequence_of[entry] - 1;
  offsets[entry] = info.content.size();
  begin(tag_subprogram, /*has_children=*/true);
  describeFunction(m.subprograms[m.debug_entries[entry].value - 1], entry);
  if (is_inlined[entry])
    add(at_inline, form_data1).u8(inl_inlined);
  else
    describeCode(sequence);
  end();
  if (is_inlined[entry])
    return writeChildren(entry);
  code_offsets[sequence] = offsets[entry];
  writeScope(sequence, sequence, /*has_origin=*/false);
  writeCalls(sequence);
  info.content.u8(0);
}

// Of a function without an entry or one that is inlined somewhere.
void DebugInfoWriter::writeCode(uint32_t sequence) {
  const Subprogram &p = m.subprograms[w.sequences[sequence].subprogram];
  code_offsets[sequence] = info.content.size();
  begin(tag_subprogram, p.entry);
  if (p.entry)
    reference(at_abstract_origin, p.entry);
  else
    describeFunction(p, 0);
  describeCode(sequence);
  end();
  if (p.entry) {
    writeScope(sequence, sequence, /*has_origin=*/true);
    writeCalls(sequence);
    info.content.u8(0);
  }
}

// Whether describeAddress() can describe it. An address has to be that of a variable that is here for certain, and
// dsymutil moves it only as far as the function.
bool DebugInfoWriter::isDescribed(const ValuePlace &p) const {
  return p.kind != ValuePlace::Symbol || (is_defined[p.place] && !m.target.isMacOS());
}

void DebugInfoWriter::writeCalls(uint32_t sequence) {
  const DebugWriter::LineSequence &s = w.sequences[sequence];
  ByteWriter location, value;
  for (const CallSite &call : w.calls.slice(s.first_call, s.num_calls)) {
    std::span<const CallArgument> arguments = w.call_arguments.slice(call.first_argument, call.num_arguments);
    const CallArgument *target = call.has_target ? &arguments[0] : nullptr;
    arguments = arguments.subspan(call.has_target);
    const auto rows = w.rows.slice(s.first_row, s.num_rows);
    const auto row = std::ranges::lower_bound(rows, call.return_offset, {}, &DebugWriter::Row::offset);
    const bool is_inlined = row != rows.begin() && row[-1].call;
    auto is_known = [&](const CallArgument &a) {
      // The same fault of gdb as in PlaceFinder::knownValue(), if this function inlined the code with the call.
      return isDescribed(a.value) && !(is_inlined && a.value.kind == ValuePlace::EntryValue);
    };
    const bool has_children = std::ranges::any_of(arguments, is_known);
    begin(is_dwarf4 ? tag_gnu_call_site : tag_call_site, has_children);
    address(at_call_return_pc, addAddress(s.symbol, s.addend + call.return_offset));
    if (call.is_tail)
      flag(at_call_tail_call);
    if (call.symbol != CallSite::no_symbol) {
      if (!std::exchange(is_called[call.symbol], true))
        callees.push(call.symbol);
      reference(at_call_origin, m.debug_entries.size() + call.symbol);
    } else if (target && is_known(*target)) {
      value.bytes.clear();
      describeAddress(value, target->value);
      expression(at_call_target, value);
    }
    end();
    if (!has_children)
      continue;
    for (const CallArgument &a : arguments) {
      if (!is_known(a))
        continue;
      location.bytes.clear(), value.bytes.clear();
      begin(is_dwarf4 ? tag_gnu_call_site_parameter : tag_call_site_parameter, /*has_children=*/false);
      describeRegister(location, dwarfRegister(a.reg));
      expression(at_location, location);
      describeAddress(value, a.value);
      expression(at_call_value, value);
      end();
    }
    info.content.u8(0);
  }
}

// Finds the entries of the functions that are called. Debuggers look for one that is in another file by its name.
void DebugInfoWriter::writeCallees() {
  OwnedVec<uint32_t> sequence_of_function;
  sequence_of_function.assign(m.functions.size(), ~0u);
  for (uint32_t i = 0; i != w.sequences.size(); ++i)
    sequence_of_function[w.sequences[i].function] = i;
  for (uint32_t symbol : callees) {
    uint32_t &offset = offsets[m.debug_entries.size() + symbol];
    const SymbolInfo &s = m.symbols[symbol];
    if (s.function != ~0u && sequence_of_function[s.function] != ~0u) {
      offset = code_offsets[sequence_of_function[s.function]];
      continue;
    }
    offset = info.content.size();
    begin(tag_subprogram, /*has_children=*/false);
    string(s.name.starts_with("_Z") ? at_linkage_name : at_name, s.name);
    flag(at_external);
    flag(at_declaration);
    end();
  }
}

// Whether something other than blocks is directly in it.
bool DebugInfoWriter::declares(uint32_t block) const {
  for (uint32_t c = first_child[block]; c; c = next_sibling[c])
    if (m.debug_entries[c].kind != Entry::Block)
      return true;
  return false;
}

void DebugInfoWriter::describeRanges(uint32_t scope, uint32_t sequence) {
  listOffset(at_ranges, range_lists.content.size());
  beginList(range_lists, sequence);
  auto add_range = [&](uint32_t begin, uint32_t end) {
    if (begin != end)
      addRange(range_lists, begin, end);
  };
  const Scope &at = scopes[scope];
  const uint32_t last = at.last_range;
  const uint32_t entry = m.debug_entries[at.entry].kind == Entry::Function ? w.inlined_calls[at.call - 1].entry : ~0u;
  auto has_entry = [&](uint32_t r) { return ranges[r].begin <= entry && entry < ranges[r].end; };
  // gdb stops at the first range for a breakpoint at the function.
  for (uint32_t r = ranges[last].next;; r = ranges[r].next) {
    if (has_entry(r))
      add_range(entry, ranges[r].end);
    if (r == last)
      break;
  }
  for (uint32_t r = ranges[last].next;; r = ranges[r].next) {
    add_range(ranges[r].begin, has_entry(r) ? entry : ranges[r].end);
    if (r == last)
      break;
  }
  endList(range_lists);
}

void DebugInfoWriter::writeInlinedCall(uint32_t scope, uint32_t sequence) {
  const SourceLocation &at = m.locations[w.inlined_calls[scopes[scope].call - 1].location];
  begin(tag_inlined_subroutine, /*has_children=*/true);
  reference(at_abstract_origin, scopes[scope].entry);
  describeRanges(scope, sequence);
  number(at_call_file, w.file_number[at.file]);
  number(at_call_line, at.line);
  number(at_call_column, at.column);
  end();
  writeScope(scope, sequence, /*has_origin=*/true);
  info.content.u8(0);
}

// A variable that has its description elsewhere.
void DebugInfoWriter::writePlace(uint32_t call, uint32_t entry, uint32_t sequence) {
  begin(tags[m.debug_entries[entry].kind], /*has_children=*/false);
  reference(at_abstract_origin, entry);
  writeLocation(call, entry, sequence);
  end();
}

void DebugInfoWriter::writeScope(uint32_t scope, uint32_t sequence, bool has_origin) {
  const Scope s = scopes[scope];
  for (uint32_t c = first_child[s.entry]; c; c = next_sibling[c]) {
    if (!is_needed[c] || m.debug_entries[c].kind == Entry::Block)
      continue;
    // A class before this one can have written functions of its own.
    extent = {0, w.sequences[sequence].size};
    if (s.last_range)
      extent = {ranges[ranges[s.last_range].next].begin, ranges[s.last_range].end};
    if (!has_origin)
      writeEntry(c);
    else if (!placesOf(s.call, c).empty())
      writePlace(s.call, c, sequence);
  }
  for (uint32_t c = s.first_child; c; c = scopes[c].next_sibling) {
    if (m.debug_entries[scopes[c].entry].kind == Entry::Function) {
      writeInlinedCall(c, sequence);
    } else if (declares(scopes[c].entry)) {
      begin(tag_lexical_block, /*has_children=*/true);
      if (has_origin)
        reference(at_abstract_origin, scopes[c].entry);
      describeRanges(c, sequence);
      end();
      writeScope(c, sequence, has_origin);
      info.content.u8(0);
    } else {
      // What is in a block without declarations is in the one around it.
      writeScope(c, sequence, has_origin);
    }
  }
}

uint32_t DebugInfoWriter::functionOf(uint32_t entry) const {
  while (m.debug_entries[entry].kind != Entry::Function && entry)
    entry = m.debug_entries[entry].parent;
  return entry;
}

void DebugInfoWriter::writeConstant(const Entry &e) {
  if (e.extra)
    number(at_const_value, e.value);
  else
    add(at_const_value, form_sdata).sleb(e.value);
}

void DebugInfoWriter::writeVariable(uint32_t entry) {
  const Entry &e = m.debug_entries[entry];
  if (e.flags & Entry::HasValue)
    return writeConstant(e);
  // That of a function that is inlined somewhere has places where there is code.
  if (const uint32_t function = functionOf(entry); e.value || !is_inlined[function])
    writeLocation(0, entry, sequence_of[function] - 1);
}

// Without the operation that makes it a value.
void DebugInfoWriter::describeAddress(ByteWriter &out, const ValuePlace &p) {
  switch (p.kind) {
  case VariablePlace::FrameAddress:
    out.u8(op_fbreg), out.sleb(p.place + p.offset);
    return;
  case VariablePlace::FrameWord:
    out.u8(op_fbreg), out.sleb(p.place), out.u8(op_deref);
    break;
  case VariablePlace::Register: {
    const uint8_t reg = dwarfRegister(p.place);
    if (reg < 32)
      out.u8(op_breg0 + reg);
    else
      out.u8(op_bregx), out.uleb(reg);
    out.sleb(p.offset);
    return;
  }
  case VariablePlace::EntryValue: {
    const uint8_t reg = dwarfRegister(p.place);
    out.u8(is_dwarf4 ? op_gnu_entry_value : op_entry_value), out.uleb(reg < 32 ? 1 : 2), describeRegister(out, reg);
    break;
  }
  case VariablePlace::Constant:
    if (uint64_t(p.offset) < 32)
      out.u8(op_lit0 + p.offset);
    else if (p.offset < 0)
      out.u8(op_consts), out.sleb(p.offset);
    else
      out.u8(op_constu), out.uleb(p.offset);
    return;
  case VariablePlace::Symbol:
    describeIndexed(out, addAddress(p.place, p.offset));
    return;
  }
  if (p.offset)
    out.u8(op_plus_uconst), out.uleb(p.offset);
}

void DebugInfoWriter::describePlace(ByteWriter &out, const VariablePlace &p) {
  const uint32_t size = p.fragment_size ? p.fragment_size : m.debug_entries[p.variable.variable].extra;
  if (p.kind == VariablePlace::Constant) {
    if (p.is_address)
      describeAddress(out, p);
    else if (p.fragment_size && size <= 8) // LLDB does not know the other one in a piece.
      describeAddress(out, p), out.u8(op_stack_value);
    else
      out.u8(op_implicit_value), out.uleb(size), out.append(&p.offset, size);
    return;
  }
  if (!isDescribed(p))
    return;
  if (!p.is_address && !p.offset && (p.kind == VariablePlace::FrameWord || p.kind == VariablePlace::Register)) {
    if (p.kind == VariablePlace::FrameWord)
      out.u8(op_fbreg), out.sleb(p.place);
    else
      describeRegister(out, dwarfRegister(p.place));
    return;
  }
  describeAddress(out, p);
  if (!p.is_address)
    out.u8(op_stack_value);
}

// `pieces` are sorted and do not overlap.
void DebugInfoWriter::describePlaces(ByteWriter &out, std::span<const VariablePlace *const> pieces) {
  if (!pieces[0]->fragment_size)
    return describePlace(out, *pieces[0]);
  const uint32_t size = m.debug_entries[pieces[0]->variable.variable].extra;
  uint32_t offset = 0;
  auto skip = [&](uint32_t to) {
    if (offset < to)
      out.u8(op_piece), out.uleb(to - offset);
  };
  auto is_in_frame = [](const VariablePlace &p) { return p.kind == VariablePlace::FrameAddress && p.is_address; };
  for (uint32_t i = 0; i != pieces.size();) {
    VariablePlace p = *pieces[i++];
    // Debuggers can do more with a variable that is in memory as a whole.
    for (; i != pieces.size() && is_in_frame(p) && is_in_frame(*pieces[i]); ++i) {
      const VariablePlace &next = *pieces[i];
      if (next.fragment_begin != p.fragment_begin + p.fragment_size ||
          next.place + next.offset != p.place + p.offset + p.fragment_size)
        break;
      p.fragment_size += next.fragment_size;
    }
    skip(p.fragment_begin);
    describePlace(out, p);
    if (p.fragment_size == size)
      return;
    out.u8(op_piece), out.uleb(p.fragment_size);
    offset = p.fragment_begin + p.fragment_size;
  }
  skip(size);
}

void DebugInfoWriter::writePlaces(std::span<const VariablePlace> all, uint32_t sequence) {
  ByteWriter location;
  // The places at the offset where a range begins.
  OwnedVec<const VariablePlace *> pieces;
  if (std::ranges::all_of(all,
                          [&](const VariablePlace &p) { return p.begin <= extent.begin && p.end >= extent.end; })) {
    for (const VariablePlace &p : all)
      pieces.push(&p);
    std::ranges::sort(pieces, {}, &VariablePlace::fragment_begin);
    describePlaces(location, {pieces.begin(), pieces.size()});
    if (location.size())
      expression(at_location, location);
    return;
  }
  const uint32_t code_size = w.sequences[sequence].size, first = place_lists.content.size();
  bool has_place = false;
  uint32_t i = 0;
  for (uint32_t begin = all[0].begin; begin < code_size;) {
    pieces.shrink(std::ranges::remove_if(pieces, [&](const VariablePlace *p) { return p->end <= begin; }).begin() -
                  pieces.begin());
    for (; i != all.size() && all[i].begin == begin; ++i)
      pieces.push(&all[i]);
    uint32_t end = i != all.size() ? all[i].begin : code_size;
    for (const VariablePlace *p : pieces)
      end = std::min(end, p->end);
    location.bytes.clear();
    if (!pieces.empty()) {
      std::ranges::sort(pieces, {}, &VariablePlace::fragment_begin);
      describePlaces(location, {pieces.begin(), pieces.size()});
    }
    if (location.size()) {
      if (!std::exchange(has_place, true))
        beginList(place_lists, sequence);
      addRange(place_lists, begin, end);
      ByteWriter &out = place_lists.content;
      is_dwarf4 ? out.u16(location.size()) : out.uleb(location.size());
      moveRelocs(out.size(), [&](const Fixup &x) { place_lists.relocs.push(x); });
      out.append(location.bytes.begin(), location.size());
    }
    begin = end;
  }
  if (!has_place)
    return;
  endList(place_lists);
  listOffset(at_location, first);
}

void DebugInfoWriter::writeLocation(uint32_t call, uint32_t entry, uint32_t sequence) {
  const Entry &e = m.debug_entries[entry];
  ByteWriter location;
  const uint32_t symbol = e.value - 1;
  const bool has_address = e.value && is_defined[symbol],
             is_tls = has_address && m.symbols[symbol].tls != TLSModel::None;
  if (is_tls) {
    // The address of the descriptor, or the offset in the block of the module.
    location.u8(op_const8u);
    expression_relocs.push_back({location.size(), symbol, 0, m.target.isMacOS() ? Reloc::Abs64 : Reloc::DTPOFF64});
    location.u64(0);
    location.u8(m.target.isMacOS() ? op_form_tls_address : op_gnu_push_tls_address);
  } else if (has_address) {
    describeIndexed(location, addAddress(symbol, 0));
  } else if (const std::span<const VariablePlace> all = placesOf(call, entry); !all.empty()) {
    return writePlaces(all, sequence);
  }
  if (location.size())
    expression(at_location, location);
}

void DebugInfoWriter::writeEntry(uint32_t entry) {
  const Entry &e = m.debug_entries[entry];
  if (sequence_of[entry] || is_inlined[entry])
    return writeFunction(entry);
  offsets[entry] = info.content.size();
  begin(tags[e.kind], first_child[entry]);
  if (!e.name.empty())
    string(at_name, e.name);
  if (e.type)
    reference(e.flags & Entry::Definition       ? at_specification
              : e.kind == Entry::UsingNamespace ? at_import
                                                : at_type,
              e.type);
  if (e.line && !(e.flags & Entry::Artificial))
    number(at_decl_file, w.file_number[e.file]), number(at_decl_line, e.line);
  switch (e.kind) {
  case Entry::Base:
    number(at_byte_size, e.value);
    add(at_encoding, form_data1).u8(encodings[e.extra]);
    break;
  case Entry::Vector:
    flag(at_gnu_vector);
    break;
  case Entry::Range:
    if (e.flags & Entry::HasValue)
      number(at_count, e.value);
    else if (e.extra)
      reference(at_count, e.extra);
    break;
  case Entry::MemberPointer:
    reference(at_containing_type, e.extra);
    break;
  case Entry::Struct:
  case Entry::Class:
  case Entry::Union:
  case Entry::Enum:
    if (!(e.flags & Entry::Declaration))
      number(at_byte_size, e.value);
    break;
  case Entry::Enumerator:
  case Entry::ValueArgument:
    writeConstant(e);
    break;
  case Entry::Field:
  case Entry::BaseClass:
    number(at_data_member_location, e.value);
    break;
  case Entry::BitField:
    number(at_data_bit_offset, e.value);
    number(at_bit_size, e.extra);
    break;
  case Entry::VirtualBase: {
    // The address of the object is on the stack.
    ByteWriter base;
    base.u8(op_dup), base.u8(op_deref), base.u8(op_constu), base.uleb(e.value), base.u8(op_minus);
    base.u8(op_deref), base.u8(op_plus);
    expression(at_data_member_location, base);
    break;
  }
  case Entry::Function:
    if (e.value)
      string(at_name, m.subprograms[e.value - 1].name), flag(at_declaration);
    if (e.flags & Entry::Virtual) {
      ByteWriter index;
      index.u8(op_constu), index.uleb(e.extra);
      expression(at_vtable_elem_location, index);
    }
    break;
  case Entry::Parameter:
  case Entry::Variable:
    writeVariable(entry);
    break;
  default:
    break;
  }
  constexpr std::pair<Entry::FlagTy, uint16_t> flags[] = {
      {Entry::Artificial, at_artificial},   {Entry::Declaration, at_declaration}, {Entry::External, at_external},
      {Entry::HasPrototype, at_prototyped}, {Entry::IsInline, at_export_symbols}, {Entry::IsScoped, at_enum_class}};
  for (const auto &[bit, attribute] : flags)
    if (e.flags & bit)
      flag(attribute);
  if (e.flags & Entry::Virtual)
    add(at_virtuality, form_data1).u8(virtuality_virtual);
  if (e.flags & (Entry::PassedAsBytes | Entry::PassedByAddress))
    add(at_calling_convention, form_data1).u8(e.flags & Entry::PassedAsBytes ? cc_pass_by_value : cc_pass_by_reference);
  end();
  if (first_child[entry])
    writeChildren(entry);
}

void DebugInfoWriter::writeChildren(uint32_t entry) {
  // What is in a block without declarations is in the one around it.
  auto visit = [&](auto &self, uint32_t parent) -> void {
    for (uint32_t c = first_child[parent]; c; c = next_sibling[c]) {
      if (!is_needed[c])
        continue;
      if (m.debug_entries[c].kind == Entry::Block && !declares(c))
        self(self, c);
      else
        writeEntry(c);
    }
  };
  visit(visit, entry);
  if (!entry)
    writeCallees();
  info.content.u8(0);
}

void DebugInfoWriter::run() {
  findScopes();
  findPlaces();
  findNeeded();

  ByteWriter &a = addresses.content;
  a.u32(0), a.u16(5), a.u8(8), a.u8(0);
  // Function i of `sequences` has address i.
  for (const auto &s : w.sequences)
    addAddress(s.symbol, s.addend);

  ByteWriter &d = info.content;
  d.u32(0), d.u16(m.unit.dwarf_version);
  if (!is_dwarf4)
    d.u8(ut_compile), d.u8(8);
  info.relocate(DebugWriter::Abbrev, 0, Reloc::Abs32);
  d.u32(0);
  if (is_dwarf4)
    d.u8(8);
  writeUnit();
  for (uint32_t i = 0; i != w.sequences.size(); ++i)
    if (const uint32_t entry = m.subprograms[w.sequences[i].subprogram].entry; !entry || is_inlined[entry])
      writeCode(i);
  if (m.debug_entries.empty())
    d.u8(0);
  else
    writeChildren(0);
  d.set32(0, d.size() - 4);
  for (const auto &[offset, entry] : references)
    d.set32(offset, offsets[entry]);
  abbrevs.u8(0);
  if (is_dwarf4) {
    a.bytes.clear();
    w.sections[DebugWriter::RngLists] = std::move(range_lists);
    w.sections[DebugWriter::LocLists] = std::move(place_lists);
    return;
  }
  a.set32(0, a.size() - 4);

  auto write_lists = [&](DebugWriter::SectionId section, const OwnedVec<uint32_t> &offsets, const ByteWriter &lists) {
    ByteWriter &out = w.sections[section].content;
    const uint32_t num_lists = offsets.size();
    out.u32(4 * num_lists + lists.size() + list_header - 4), out.u16(5), out.u8(8), out.u8(0), out.u32(num_lists);
    for (uint32_t offset : offsets)
      out.u32(4 * num_lists + offset);
    out.append(lists.bytes.begin(), lists.size());
  };
  write_lists(DebugWriter::RngLists, range_offsets, range_lists.content);
  if (has_place_lists)
    write_lists(DebugWriter::LocLists, place_offsets, place_lists.content);
}

void DebugWriter::write() {
  if (!m.unit.dwarf_version || (sequences.empty() && m.debug_entries.empty()))
    return;
  writeLineTable();
  DebugInfoWriter(*this).run();
}
} // namespace lamvil
