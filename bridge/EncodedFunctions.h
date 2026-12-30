//===- EncodedFunctions.h - lamvil's code to LLVM's AsmPrinter -*- C++ -*-===//
#pragma once

#include "Bridge.h"
#include "CodeGen/MachineCode.h"

namespace llvm {
class MachineFunction;
class MachineFunctionPass;
} // namespace llvm

struct EncodedFunction {
  lamvil::FunctionCode code;
  // What the values of the events for locations are indices of.
  std::vector<llvm::DILocation *> locations;
};
// Functions that lamvil generated the code of. In LLVM's module they have an
// empty body.
using EncodedFunctions = llvm::DenseMap<const llvm::Function *, EncodedFunction>;

// The index of `c` in the constant pool of `mf`.
unsigned getConstantPoolIndex(llvm::MachineFunction &mf, const lamvil::MConstant &c);

// A pass that replaces LLVM's code generator for `functions`.
llvm::MachineFunctionPass *createEncodedFunctionsPass(lamvil::Bridge &bridge, const EncodedFunctions &functions);
