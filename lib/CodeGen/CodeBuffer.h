//===- CodeBuffer.h - Machine code and its relocations ----------*- C++ -*-===//
#pragma once

#include "IR/IR.h"
#include <span>
#include <string>
#include <vector>

namespace lamvil {
// The general-purpose registers have their numbers in instructions; those for
// floating point and vectors follow from first_fp_reg on.
using Reg = uint8_t;
constexpr Reg first_fp_reg = 32, NoReg = 0xff;
inline bool isFP(Reg r) { return r >= first_fp_reg; }

// Relocation types. Those up to AArch64's have their numbers in ELF for x86-64.
enum class Reloc : uint8_t {
  None = 0,
  Abs64 = 1,
  PC32 = 2,
  PLT32 = 4,
  GOTPCREL = 9,
  Abs32 = 10,
  Abs32S = 11,
  DTPOFF64 = 17,
  TLSGD = 19,
  DTPOFF32 = 21,
  GOTTPOFF = 22,
  TPOFF32 = 23,
  PC64 = 24,
  GOTPCRELX = 41,
  REX_GOTPCRELX = 42,
  // AArch64: the distance of a branch, the page of an address relative to that
  // of the instruction, and the offset in the page. Also those of the address
  // of a GOT entry and of the descriptor of a thread-local variable.
  Branch26 = 64,
  Page21,
  PageOff12,
  GotPage21,
  GotPageOff12,
  TlvPage21,
  TlvPageOff12,
  // Mach-O: the distance to the GOT entry of a symbol.
  GotPC32,
  // The next one at the same place is minus this symbol.
  Subtrahend,
};

struct Fixup {
  uint32_t offset;
  // Index in ModuleInfo::symbols.
  uint32_t symbol;
  int64_t addend;
  Reloc type;
};

// base + index * scale + disp, or with a relocation, symbol + disp.
struct Mem {
  Reg base = NoReg, index = NoReg;
  uint8_t scale = 1;
  // MMem::extension.
  uint8_t extension = 0;
  Segment segment = Segment::None;
  Reloc reloc = Reloc::None;
  uint32_t symbol = 0;
  int64_t disp = 0;
};

// A section that assembly fills besides the one that it is in.
struct AsmSection {
  std::string name;
  uint64_t flags = 0;
  uint32_t type = 0, entry_size = 0, align = 1;
  OwnedVec<uint8_t> content{};
  OwnedVec<Fixup> fixups{};
};

// A label with a name, or a directive that changes a symbol.
struct AsmSymbolChange {
  enum KindTy : uint8_t { Define, Set, Global, Weak, Local, Hidden, Protected, Type, Size, Version } kind;
  // `symbol` is defined at `target`, or set to it. Both are numbers as in Fixup::symbol.
  uint32_t symbol, target = 0;
  // Define and Set: the offset from `target`. Type: as in ELF. Size: the size.
  int64_t value = 0;
  // Version: the name with the version.
  std::string text{};
};

// What an operand of inline assembly is instead of a register.
struct AsmConstant {
  // ~0: a number.
  uint32_t symbol = ~0u;
  int64_t value = 0;
  // An operand for a register is `value` instead.
  bool is_immediate = false;
  // An InlineAsm::Operand::Memory has the address that the instruction has in place of the block.
  bool is_address = false;
  bool needsRegister() const { return symbol == ~0u && !is_immediate && !is_address; }
};

// What assembly yields besides code. Fixups refer to it by numbers from first_asm_label on.
struct AsmExtras {
  std::vector<AsmSection> sections;
  // Offsets of the labels in the code, ascending.
  OwnedVec<uint32_t> labels;
  std::vector<std::string> names;
  std::vector<AsmSymbolChange> changes;
  bool empty() const { return sections.empty() && names.empty() && changes.empty(); }
  void clear() { sections.clear(), labels.clear(), names.clear(), changes.clear(); }
};
// Values of Fixup::symbol, for AsmExtras::labels, the start of a section and AsmExtras::names.
enum : uint32_t { first_asm_label = 3u << 29, first_asm_section = 13u << 27, first_asm_name = 14u << 27 };

struct CodeBuffer {
  OwnedVec<uint8_t> code;
  OwnedVec<Fixup> fixups;
  AsmExtras extras;

  uint32_t offset() const { return code.size(); }
};
} // namespace lamvil
