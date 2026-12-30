//===- CodeGenerator.h - From functions to machine code ---------*- C++ -*-===//
#pragma once

#include "CodeGen/MachineCode.h"
#include <memory>
#include <string>

namespace lamvil {
// The code generators for the target of a module. Both functions compile function number `i` of the module and return
// why they cannot, or an empty string. Library functions that they call become symbols of the module.
class CodeGenerator {
public:
  static std::unique_ptr<CodeGenerator> create(ModuleInfo &m);
  virtual ~CodeGenerator() = default;
  // Allocates registers for the whole function, and may change `f`. With `verify`, checks each step.
  virtual std::string optimize(Func &f, uint32_t i, bool verify, FunctionCode &out) = 0;
  // Compiles each operation by itself.
  virtual std::string compile(const Func &f, uint32_t i, FunctionCode &out) = 0;
};
} // namespace lamvil
