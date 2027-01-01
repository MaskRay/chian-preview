//===- MachineCode.h - What a code generator gives to a writer --*- C++ -*-===//
#pragma once

#include "CodeGen/CodeBuffer.h"
#include "IR/IR.h"

namespace lamvil {
// Something at an offset of the code, before the instruction there.
struct CodeEvent {
  enum KindTy : uint8_t {
    // The code from here on has the location `value`, as Attachment::loc.
    Loc,
    // The code from here to the next Loc also replaces code at the location `value`.
    OtherLoc,
    // Call frame information; `reg` is a DWARF number.
    DefCfa,
    DefCfaRegister,
    DefCfaOffset,
    // `reg` is saved at CFA + `value`.
    Offset,
    // A call unwinds to landing pad `value`; the call ends at InvokeEnd.
    Invoke,
    InvokeEnd,
    // A call that may throw outside of an invoke.
    Throw,
    // Landing pad `value` begins.
    LandingPad,
  };
  uint32_t offset;
  KindTy kind;
  uint8_t reg = 0;
  int32_t value = 0;
};
constexpr uint8_t dwarf_rbp = 6, dwarf_rsp = 7;
inline uint8_t dwarfNumber(Reg r, bool is_aarch64) {
  constexpr uint8_t numbers[] = {0, 2, 1, 3, 7, 6, 4, 5};
  if (is_aarch64)
    return isFP(r) ? r - first_fp_reg + 64 : r;
  return isFP(r) ? r - first_fp_reg + 17 : r < 8 ? numbers[r] : r;
}

// A slice of FunctionCode::actions.
struct LandingPadInfo {
  uint32_t first_action, num_actions;
};

struct EHTables {
  OwnedVec<LandingPadInfo> pads;
  // The clauses of a landing pad, the last one first. 0: cleanup; n: catch type
  // n - 1; -1 - n: the filter that begins at n.
  OwnedVec<int32_t> actions;
  // Symbols of type infos; ~0 catches everything.
  OwnedVec<uint32_t> catch_types;
  // Lists of catch types + 1, each ended by a 0.
  OwnedVec<uint32_t> filters;

  // The number of the catch type `v`, plus 1. Sets `error` if it is none.
  int32_t catchType(const Func &f, OpId v, const char *&error);
  // Appends what the op `lp` catches and returns its number.
  uint32_t addLandingPad(const Func &f, const ModuleInfo &m, OpId lp, const char *&error);
};

// 4, 8 or 16 bytes.
struct MConstant {
  uint64_t lo, hi;
  uint8_t size;
  auto operator<=>(const MConstant &) const = default;
};

struct MJumpTable {
  uint32_t first, num_blocks;
};

// Fixup::symbol is one of these plus the number of a constant or a jump table
// of the function.
enum : uint32_t { first_constant_symbol = 1u << 29, first_table_symbol = 2u << 29 };

// Where a variable, or a part of it, is in a part of the code.
struct VariablePlace {
  enum KindTy : uint8_t {
    // The address at offset `place` from the base of the frame, and what is there.
    FrameAddress,
    FrameWord,
    // Number `place`.
    Register,
    Constant,
    // The address of symbol `place`.
    Symbol,
  };
  VariableInstance variable;
  uint32_t begin, end;
  // In bytes; size 0: all of the variable.
  uint32_t fragment_begin, fragment_size;
  KindTy kind;
  // What `kind` says plus `offset` is the address of the variable, not its value.
  bool is_address;
  int32_t place;
  int64_t offset;

  static constexpr uint32_t whole_function = ~0u;
};

struct FunctionCode : EHTables {
  OwnedVec<uint8_t> bytes;
  // By offset, like the events.
  OwnedVec<Fixup> fixups;
  OwnedVec<CodeEvent> events;
  OwnedVec<MConstant> constants;
  // Slices of table_targets, which are offsets in the code. The entries are
  // relative to their table.
  OwnedVec<MJumpTable> jump_tables;
  OwnedVec<uint32_t> table_targets;
  OwnedVec<VariablePlace> variables;
  // The largest alignment of an offset.
  uint32_t align = 1;
  // Whether VariablePlace has offsets from the canonical frame address, not from the frame pointer.
  bool has_cfa_places = false;

  void clear() {
    pads.clear(), actions.clear(), catch_types.clear(), filters.clear();
    bytes.clear(), fixups.clear(), events.clear();
    constants.clear(), jump_tables.clear(), table_targets.clear(), variables.clear();
    align = 1, has_cfa_places = false;
  }
};
} // namespace lamvil
