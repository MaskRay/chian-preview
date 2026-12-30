//===- Warnings.h - What is suspicious in a function ------------*- C++ -*-===//
#pragma once

#include "HIR/HIR.h"
#include <vector>

namespace lamvil::hir {
struct WarningOptions {
  bool return_type = true, uninitialized = false, implicit_fallthrough = false;

  bool any() const { return return_type || uninitialized || implicit_fallthrough; }
};

struct Warning {
  SourceLoc loc;
  std::string text;
  // As in -W<name>.
  const char *name;
};

// Walks over the body once. It reports what is certain and nothing else.
void findWarnings(const Function &f, const Body &body, const WarningOptions &options, std::vector<Warning> &out);
} // namespace lamvil::hir
