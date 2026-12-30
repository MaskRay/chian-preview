//===- ModuleFile.h - A module in a file ------------------------*- C++ -*-===//
#pragma once

#include "IR/IR.h"
#include "Support/ByteWriter.h"
#include <vector>

namespace lamvil {
// The tables that passes and code generators use, and the functions, as they are
// in memory: only the program that wrote a file, or one of the same build, can
// read it.
void writeModule(ModuleInfo &m, std::vector<Func> &functions, ByteWriter &out);

// Fills the empty `m` and `functions`, which refer to `file` from then on.
// Returns whether the file is one of this build.
bool readModule(std::span<const uint8_t> file, Arena &arena, ModuleInfo &m, std::vector<Func> &functions);
} // namespace lamvil
