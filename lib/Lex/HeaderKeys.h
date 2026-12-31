//===- HeaderKeys.h - What the check of a header depends on -----*- C++ -*-===//
#pragma once

#include "Lex/Preprocessor.h"

namespace lamvil {
struct HeaderKey {
  // Where the inclusion of the header begins.
  SourceLoc begin;
  uint64_t key;
};

// The keys of the headers that can be known: not of the system, with tokens of their own, and included at file scope
// with no pragma in effect. A key is made of `seed`, the tokens of the header, and the set of the tokens of the files
// that it reaches by #include. `pp` has recorded its inclusions.
std::vector<HeaderKey> headerKeys(const Preprocessor &pp, const SourceManager &sources, uint64_t seed);
} // namespace lamvil
