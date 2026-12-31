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
    // Register `place`, or 8 bytes at this offset from the frame pointer, have `value`, or if it is None another one.
    Register,
    Frame,
    // No register has its value anymore.
    Clobber,
    // The place of number `place` of Func::allRecords().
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

// Returns the offset of an object from the frame pointer, if `v` is the address of one.
using FrameAddressFn = std::function<std::optional<int64_t>(OpId v)>;

// Whether some record says that a variable has a value: all others name memory.
bool needsValueEvents(const Func &f);
// Adds the places of all variables to `code`. Changes `events`.
void findVariablePlaces(const Func &f, const ModuleInfo &m, OwnedVec<ValueEvent> &events, uint32_t code_size,
                        const FrameAddressFn &frame_address, FunctionCode &code);
} // namespace lamvil
