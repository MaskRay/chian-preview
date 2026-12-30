//===- CodeBuffer.h - Machine code and its relocations ----------*- C++ -*-===//
#pragma once

#include "Support/Vec.h"
#include <span>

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
  // Relative to fs, the thread pointer.
  bool is_fs = false;
  Reloc reloc = Reloc::None;
  uint32_t symbol = 0;
  int64_t disp = 0;
};

struct CodeBuffer {
  OwnedVec<uint8_t> code;
  OwnedVec<Fixup> fixups;

  uint32_t offset() const { return code.size(); }
};
} // namespace lamvil
