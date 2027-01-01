//===- AArch64.h - Code generation for AArch64 ------------------*- C++ -*-===//
#pragma once

#include "Machine/Generate.h"
#include "Target/AArch64/Registers.h"

namespace lamvil::mir {
// The value of the register that `op` sets to an integer, as an unsigned number; false if it is another instruction.
bool getA64RegisterConstant(const Operation &op, uint64_t &constant);

class AArch64Generator final : public MachineGenerator {
public:
  AArch64Generator();
  std::string emit(const MFunction &in, MIFunction &f, const CFGInfo &cfg, const FunctionInfo &info,
                   FunctionCode &out) const override;

private:
  std::string build(const MFunction &in, MIFunction &f) const override;
  void place(MIFunction &f, const CFGInfo &cfg) const override;
  std::unique_ptr<TargetRegAlloc> makeRegAlloc(MIFunction &f) const override;
  bool fuses(const Operation &first, const Operation &second) const override;
  Operation *recomputeFlags(Operation &op, Operation &before) const override;
};
} // namespace lamvil::mir
