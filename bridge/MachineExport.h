//===- MachineExport.h - lamvil's instructions to LLVM's MIR ---*- C++ -*-===//
#pragma once

#include "Bridge.h"
#include "CodeGen/MachineIR.h"
#include "llvm/Pass.h"

namespace llvm {
class TargetPassConfig;
}

struct SelectedFunction {
  lamvil::MFunction code;
  // By MInst::loc.
  std::vector<llvm::DILocation *> locations;
};
// Functions that lamvil selected the instructions of. In LLVM's module they
// have an empty body.
using SelectedFunctions = llvm::DenseMap<const llvm::Function *, SelectedFunction>;

// Inserts passes that replace LLVM's instruction selection for `functions`, the
// first one after the pass `after`.
void insertMachineExportPass(llvm::TargetPassConfig &config, llvm::AnalysisID after, lamvil::Bridge &bridge,
                             SelectedFunctions &functions);
