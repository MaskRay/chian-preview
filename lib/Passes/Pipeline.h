//===- Pipeline.h - Run passes on the functions of a module -----*- C++ -*-===//
#pragma once

#include "Passes/Passes.h"
#include <string_view>

namespace lamvil {
struct PipelineOptions {
  std::vector<std::string> passes;
  // Run only the first N pairs of pass and function.
  uint32_t bisect_limit = ~0u;
  bool print_bisect = false;
  bool vectorize = true;
  // The code generator has vectors for operations of the source.
  bool has_vectors = true;
  // Verify each function after each pass.
#ifdef NDEBUG
  bool verify = false;
#else
  bool verify = true;
#endif
};

struct PipelineResult {
  // By function: the callees were all inlined and nothing else refers to it.
  OwnedVec<bool> is_dead;
  // A callee comes before the calls that were inlined into it.
  std::vector<CallGraph::Call> inlined;
  uint32_t num_vectorized_loops = 0;
  // Empty if there is none.
  std::string error;
};

// `level`: the N of -ON.
std::vector<std::string> getDefaultPasses(unsigned level);

// `arena`: that of `funcs`. Function i is ModuleInfo::functions[i] and has the name names[i].
PipelineResult runPasses(Arena &arena, ModuleInfo &m, std::span<Func> funcs, std::span<const std::string_view> names,
                         const PipelineOptions &options);
} // namespace lamvil
