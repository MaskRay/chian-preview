//===- Unwind.cpp - .eh_frame and .debug_frame ----------------------------===//
#include "Object/ElfObjectWriter.h"

using namespace lamvil;

enum : uint8_t {
  cfa_def_cfa = 0x0c,
  cfa_def_cfa_register = 0x0d,
  cfa_def_cfa_offset = 0x0e,
  cfa_advance_loc = 0x40,
  cfa_advance_loc1 = 0x02,
  cfa_advance_loc2 = 0x03,
  cfa_advance_loc4 = 0x04,
  cfa_offset = 0x80,
};
constexpr int data_alignment = -8;

Fixup ElfObjectWriter::indirectReference(uint32_t symbol) {
  for (const Reference &r : references)
    if (r.symbol == symbol)
      return r.target;
  uint32_t n = elf.getSection(".data.rel.ro", SHT_PROGBITS, SHF_ALLOC | SHF_WRITE);
  uint64_t offset = section(n).begin(3);
  section(n).content.u64(0);
  section(n).relocate(offset, symbol, 0, Reloc::Abs64);
  Fixup target{0, ElfWriter::first_section_symbol + n, int64_t(offset), Reloc::PC32};
  references.push({symbol, target});
  return target;
}

uint32_t ElfObjectWriter::cieFor(uint32_t personality) {
  for (const CIE &c : cies)
    if (c.personality == personality)
      return c.offset;
  // This may add a section, so it comes before the reference to one.
  Fixup target = personality ? indirectReference(personality - 1) : Fixup{};
  ByteWriter &out = section(eh_frame).content;
  uint32_t begin = out.size();
  cies.push({personality, begin});
  out.u32(0);
  out.u32(m.has_debug_frame ? ~0u : 0);
  out.u8(m.has_debug_frame ? 4 : 1);
  out.string(m.has_debug_frame ? "" : personality ? "zPLR" : "zR");
  // The sizes of an address and of a segment selector.
  if (m.has_debug_frame)
    out.u8(8), out.u8(0);
  out.uleb(1);
  out.sleb(data_alignment);
  out.uleb(16); // the return address
  if (!m.has_debug_frame)
    out.uleb(personality ? 7 : 1);
  if (personality) {
    out.u8(indirect | pcrel | sdata4);
    section(eh_frame).relocate(out.size(), target.symbol, target.addend, Reloc::PC32);
    out.u32(0);
    out.u8(pcrel | sdata4);
  }
  if (!m.has_debug_frame)
    out.u8(pcrel | sdata4);
  out.u8(cfa_def_cfa), out.uleb(dwarf_rsp), out.uleb(8);
  out.u8(cfa_offset | 16), out.uleb(1);
  out.align(8);
  out.set32(begin, out.size() - begin - 4);
  return begin;
}

void ElfObjectWriter::addFrame(const FunctionInfo &info, uint32_t text, uint64_t offset, const FunctionCode &code,
                               const Place *table) {
  if (eh_frame == ~0u) {
    eh_frame = m.has_debug_frame ? elf.getSection(".debug_frame", SHT_PROGBITS, 0)
                                 : elf.getSection(".eh_frame", SHT_X86_64_UNWIND, SHF_ALLOC);
    section(eh_frame).align = 8;
  }
  uint32_t cie = cieFor(table ? info.personality : 0);
  Section &s = section(eh_frame);
  ByteWriter &out = s.content;
  uint32_t begin = out.size();
  out.u32(0);
  if (m.has_debug_frame) {
    s.relocate(out.size(), ElfWriter::first_section_symbol + eh_frame, cie, Reloc::Abs32);
    out.u32(0);
    s.relocate(out.size(), ElfWriter::first_section_symbol + text, offset, Reloc::Abs64);
    out.u64(0);
    out.u64(code.bytes.size());
  } else {
    out.u32(begin + 4 - cie);
    s.relocate(out.size(), ElfWriter::first_section_symbol + text, offset, Reloc::PC32);
    out.u32(0);
    out.u32(code.bytes.size());
    out.uleb(table ? 4 : 0);
  }
  if (table) {
    s.relocate(out.size(), ElfWriter::first_section_symbol + table->section, table->offset, Reloc::PC32);
    out.u32(0);
  }
  uint32_t pos = 0;
  for (const CodeEvent &x : code.events) {
    if (x.kind < CodeEvent::DefCfa || x.kind > CodeEvent::Offset)
      continue;
    if (uint32_t delta = x.offset - pos; delta >= 1 << 16)
      out.u8(cfa_advance_loc4), out.u32(delta);
    else if (delta >= 1 << 8)
      out.u8(cfa_advance_loc2), out.u16(delta);
    else if (delta >= 1 << 6)
      out.u8(cfa_advance_loc1), out.u8(delta);
    else if (delta)
      out.u8(cfa_advance_loc | delta);
    pos = x.offset;
    switch (x.kind) {
    case CodeEvent::DefCfa:
      out.u8(cfa_def_cfa), out.uleb(x.reg), out.uleb(x.value);
      break;
    case CodeEvent::DefCfaRegister:
      out.u8(cfa_def_cfa_register), out.uleb(x.reg);
      break;
    case CodeEvent::DefCfaOffset:
      out.u8(cfa_def_cfa_offset), out.uleb(x.value);
      break;
    default:
      out.u8(cfa_offset | x.reg), out.uleb(x.value / data_alignment);
      break;
    }
  }
  out.align(8);
  out.set32(begin, out.size() - begin - 4);
}

ElfObjectWriter::Place ElfObjectWriter::addExceptionTable(const Definition &d, const FunctionCode &code) {
  constexpr uint64_t flags = SHF_ALLOC;
  uint32_t group = groupOf(d.comdat);
  uint32_t n = group != ~0u || options.function_sections
                   ? elf.addSection(".gcc_except_table", m.symbols[d.symbol].name, SHT_PROGBITS, flags, 0, group)
                   : elf.getSection(".gcc_except_table", SHT_PROGBITS, flags);
  OwnedVec<Fixup> types;
  for (uint32_t i = code.catch_types.size(); i--;)
    types.push(code.catch_types[i] == ~0u ? Fixup{} : indirectReference(code.catch_types[i]));
  std::reverse(types.begin(), types.end());
  Section &s = section(n);
  uint32_t offset = s.begin(2);
  writeExceptionTable(code, s.content, [&](uint32_t at, uint32_t i) {
    s.relocate(at, types[i].symbol, types[i].addend, types[i].type);
  });
  return {n, offset};
}
