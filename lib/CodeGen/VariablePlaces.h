//===- VariablePlaces.h - Finds where variables are in the code -*- C++ -*-===//
#pragma once

#include "CodeGen/MachineCode.h"

#include <functional>
#include <optional>

namespace lamvil {
// What happens to the values that debug records name, before the instruction at an offset.
struct ValueEvent {
  enum KindTy : uint8_t {
    // `value` is computed anew: what has its last value does not have it anymore.
    Define,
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

// Returns the offset of an object from the base of the frame, if `v` is the address of one.
using FrameAddressFn = std::function<std::optional<int64_t>(OpId v)>;

// Whether some record says that a variable has a value: all others name memory.
bool needsValueEvents(const Func &f);
// The bytes that the value of `r` must have for a register or a word to describe the variable, or 0 if none can.
uint64_t bytesOfValue(const Func &f, const ModuleInfo &m, const DebugRecord &r);
// Adds the places of all variables to `code`. Changes `events`. `leaders`: by op, the one that events name instead or
// None, or empty if each has its own name.
void findVariablePlaces(const Func &f, const ModuleInfo &m, OwnedVec<ValueEvent> &events, uint32_t code_size,
                        const FrameAddressFn &frame_address, FunctionCode &code,
                        const OwnedVec<OpId, OpId> &leaders = {});
} // namespace lamvil
