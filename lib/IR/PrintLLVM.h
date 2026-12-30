//===- PrintLLVM.h - A module as text of LLVM IR ----------------*- C++ -*-===//
#pragma once

#include "IR/IR.h"
#include <vector>

namespace lamvil {
// Without debug info. `is_dead`: functions to leave out, or empty.
std::string printLLVM(const ModuleInfo &m, const std::vector<Func> &functions, const OwnedVec<bool> &is_dead);
} // namespace lamvil
