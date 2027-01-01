//===- Backend.h - From lamvil's IR to an object file -----------*- C++ -*-===//
#pragma once

#include "Object/ObjectWriter.h"
#include "Passes/Pipeline.h"
#include "Support/Report.h"
#include "Support/TreeMap.h"

namespace lamvil {
struct BackendOptions {
  // Used if passes is not set.
  unsigned opt_level = 0;
  bool has_passes = false;
  // The output is text of LLVM IR.
  bool emits_ir = false;
  PipelineOptions pipeline;
  ObjectOptions object;
};

struct BackendResult {
  // Something is wrong with the input or lamvil.
  std::string error;
  // The first thing that has no code yet. There is no output then.
  std::string unsupported;
  // The code generator refused a function, and there are vectors from loops or operators.
  bool has_vectors = false;
  uint32_t num_functions = 0;
  // At -O2, the functions that the direct generator had to compile, by reason.
  TreeMap<std::string, uint32_t> not_optimized;
};

// Fills `m` and `functions`, which refer to `bytes` from then on. Returns an
// error message or an empty string.
std::string readModuleFile(const std::string &path, std::vector<uint8_t> &bytes, Arena &arena, ModuleInfo &m,
                           std::vector<Func> &functions);

BackendResult compileModule(Arena &arena, ModuleInfo &m, std::vector<Func> &functions, const std::string &output,
                            const BackendOptions &options, Report *times);
} // namespace lamvil
