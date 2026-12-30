//===- IfConversion.h - Selects instead of branches -------------*- C++ -*-===//
#pragma once

#include "IR/IR.h"

namespace lamvil {
// Runs both ways of a branch that may be hard to predict and joins them with selects, where that takes less time than
// a misprediction. For a processor that executes many instructions at a time.
class IfConversion {
  const ModuleInfo &m;
  Temp temp;
  // The number of cycles from the start of its block to the result of an op.
  Vec<uint32_t, OpId> depth;

  uint32_t depthIn(const Func &f, OpId op, BlockId b, BlockId from) const;
  void computeDepths(const Func &f, BlockId b, BlockId from);
  bool canSpeculate(const Func &f, BlockId b, Vec<OpId> &stores);
  void convert(Func &f, BlockId b);

public:
  explicit IfConversion(const ModuleInfo &m) : m(m) {}
  void run(Func &f);
};
} // namespace lamvil
