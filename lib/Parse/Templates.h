//===- Templates.h - What the files about templates share -------*- C++ -*-===//
#pragma once

#include "Parse/Parser.h"

namespace lamvil::hir {
// The lists of parameters in front of a declaration.
struct Parser::ParamLists {
  SourceLoc loc = 0;
  // The scope that the declaration is in.
  DeclScope *outer = nullptr;
  std::vector<TemplateParams> lists = {};
  // The clause of the last list, or 0.
  uint32_t requires_token = 0;
  // Of a lambda: where its declarator begins.
  uint32_t first_token = 0;
};
} // namespace lamvil::hir
