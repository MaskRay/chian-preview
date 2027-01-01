//===- Generate.h - Code from selected instructions -------------*- C++ -*-===//
#pragma once

#include "Machine/TargetRegAlloc.h"
#include <memory>
#include <string>

namespace lamvil::mir {
// The steps from selected instructions to code. A target supplies those that
// depend on its instructions.
class MachineGenerator {
public:
  virtual ~MachineGenerator() = default;
  // Schedules `in`, gives its values registers and encodes it. Returns why it
  // cannot, or an empty string. With `verify`, checks each step.
  std::string generate(const MFunction &in, const FunctionInfo &info, bool verify, FunctionCode &out) const;
  // Encodes the allocated `f`, which was made from `in`. Returns why it
  // cannot, or an empty string.
  virtual std::string emit(const MFunction &in, MIFunction &f, const CFGInfo &cfg, const FunctionInfo &info,
                           FunctionCode &out) const = 0;

protected:
  struct Traits {
    const char *const *register_names;
    // The latter only where a function needs a frame pointer besides.
    PhysReg stack, frame_pointer, flags;
    // Those that a function has to keep.
    ArrayRef<PhysReg> callee_saved;
    const RegisterMoves &moves;
  };
  explicit MachineGenerator(const Traits &traits) : traits(traits) {}

  // The registers that are not allocated, of those in the MIR.
  SmallVector<PhysReg, 3> reservedIn(const MIFunction &f) const {
    SmallVector<PhysReg, 3> regs = {traits.stack};
    if (traits.frame_pointer && f.hasProperty(FunctionProperty::FramePointer))
      regs.push_back(traits.frame_pointer);
    return regs;
  }

  // Fills the empty `f` with the instructions of `in`. Returns why it cannot,
  // or an empty string.
  virtual std::string build(const MFunction &in, MIFunction &f) const = 0;
  // Put each operation into the block that suits it and merge common
  // subexpressions; see placeOperations() of Passes.h.
  virtual void place(MIFunction &f, const CFGInfo &cfg) const = 0;
  virtual std::unique_ptr<TargetRegAlloc> makeRegAlloc(MIFunction &f) const = 0;

  // Order the operations of each block by register demand, with the pairs the
  // processor fuses kept adjacent. Return why the flags could not be kept for a
  // reader, if so; f is of no use then.
  std::string schedule(MIFunction &f, const CFGInfo &cfg) const;
  // Whether the processor fuses first with the conditional branch second that
  // reads its flags.
  virtual bool fuses(const Operation &first, const Operation &second) const = 0;
  // ScheduleOptions::recompute and ::prepare.
  virtual Operation *recomputeFlags(Operation &op, Operation &before) const = 0;
  virtual Value *prepareFlags(Value &) const { return nullptr; }
  // The pairs of operands of op that register allocation may swap, the most
  // natural first.
  virtual void getCommutations(const Operation &, SmallVectorImpl<std::pair<unsigned, unsigned>> &) const {}
  // Whether the result need not be in the register of an operand tied to it.
  virtual bool hasSeparateResult(const Operation &) const { return false; }
  virtual void finishSchedule(MIFunction &, const Liveness &) const {}

  const Traits traits;

private:
  std::string allocate(const MFunction &in, MIFunction &f, const CFGInfo &cfg, bool verify) const;
};
} // namespace lamvil::mir
