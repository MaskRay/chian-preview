//===- BranchWeights.h - How often branches are taken -----------*- C++ -*-===//
#pragma once

#include "IR/IR.h"

namespace lamvil {
// The weights of the edges of `f`: weights.slice(first[b], numSuccs(b)).
struct BranchWeights {
  OwnedVec<uint32_t, BlockId> first;
  OwnedVec<uint32_t> weights;
  void compute(const Func &f, const ModuleInfo &m);

private:
  // Of compute, kept for their memory.
  Temp temp;
  Vec<BlockId> rpo;
  OwnedVec<uint32_t, BlockId> number;
  OwnedVec<uint32_t> loop_of, parent, worklist;
  OwnedVec<bool> is_cold;
};
} // namespace lamvil
