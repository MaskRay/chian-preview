//===- Layout.h - The order of blocks ---------------------------*- C++ -*-===//
#pragma once

#include "Machine/Analysis.h"

namespace lamvil::mir {
struct Layout {
  std::vector<Block *> order;
  // Of each block in the order.
  std::vector<uint8_t> alignments;
};
// The blocks of `f` in the order of their code, without the exit and those
// that only jump on. `forwards`: by number, where a jump to a block leads.
// `symbol` is that of `f` if it calls itself.
Layout layOutBlocks(MIFunction &f, const CFGInfo &cfg, const std::vector<Block *> &forwards, uint32_t symbol);
} // namespace lamvil::mir
