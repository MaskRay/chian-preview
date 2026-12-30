//===- MIRText.h - The text of machine functions, for people ----*- C++ -*-===//
#pragma once

#include "Machine/MIR.h"

namespace lamvil::mir {
std::string describe(const Value &v);
std::string describe(const Operation &op);
std::string describe(const Block &b);
std::string describe(const MIFunction &f);
} // namespace lamvil::mir
