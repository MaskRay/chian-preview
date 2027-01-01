//===- VariablePlaces.h - Finds where variables are in the code -*- C++ -*-===//
#pragma once

#include "CodeGen/MachineCode.h"

#include <functional>
#include <optional>

namespace lamvil {
// What happens to the values that debug records name, before the instruction at an offset.
struct ValueEvent {
  enum KindTy : uint8_t {
    // Register `place`, or 8 bytes at this offset from the base of the frame, have `value`, or if it is None another
    // one.
    Register,
    Frame,
    // No register has its value anymore, but for number r below 32 if bit r of `place` is set.
    Clobber,
    // The place of number `place` of Func::allRecords(), or if it is ~`place`, from where on nothing is known of what
    // that record describes.
    Record,
    // Label `place`, and a jump to it.
    Label,
    Jump,
    // Number `place` of ValueHistory::calls. The code goes on at the next byte.
    Call,
    // Only a label reaches the code behind this.
    End,
    // The code of the inlined call that instance `place` belongs to ends. findVariablePlaces() adds these.
    EndOfScope,
  };
  uint32_t offset;
  KindTy kind;
  OpId value;
  int32_t place;
};

// What a code generator knows of the values of a function.
struct ValueHistory {
  // In the order of the code.
  OwnedVec<ValueEvent> events;
  // By op, the one that events name instead or None; or empty if each has its own name.
  OwnedVec<OpId, OpId> leaders;
  // Values that are the same everywhere: constants, addresses and what the caller passed.
  struct Known {
    OpId value;
    ValuePlace place;
  };
  OwnedVec<Known> known;
  // Values of calls that are another value plus a constant.
  struct Sum {
    OpId value, base;
    int64_t addend;
  };
  OwnedVec<Sum> sums;
  // Above all that events name: some are no ops of the function.
  uint32_t num_values = 0;
  struct Call {
    uint32_t symbol;
    bool is_tail;
    // Whether the first register has no argument but the address of the function.
    bool has_target;
    // Of `registers`.
    uint32_t first_register, num_registers;
    // Bit r: the function that is called keeps register r.
    uint32_t kept;
  };
  OwnedVec<Call> calls;
  OwnedVec<Reg> registers;

  void clear() {
    events.clear(), leaders.clear(), known.clear(), sums.clear(), calls.clear(), registers.clear();
    num_values = 0;
  }
};

// Returns the offset of an object from the base of the frame, if `v` is the address of one.
using FrameAddressFn = std::function<std::optional<int64_t>(OpId v)>;

// Whether some record says that a variable has a value: all others name memory.
bool needsValueEvents(const Func &f);
// The bytes that the value of `r` must have for a register or a word to describe the variable, or 0 if none can.
uint64_t bytesOfValue(const Func &f, const ModuleInfo &m, const DebugRecord &r);
// Adds the places of all variables and the calls to `code`. Changes `history`.
void findVariablePlaces(const Func &f, const ModuleInfo &m, ValueHistory &history, uint32_t code_size,
                        const FrameAddressFn &frame_address, FunctionCode &code);
} // namespace lamvil
