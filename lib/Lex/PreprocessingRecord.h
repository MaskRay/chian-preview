//===- PreprocessingRecord.h - What an index wants of preprocessing -------===//
#pragma once

#include "Lex/SourceManager.h"
#include "Support/DenseMap.h"
#include "Support/Vec.h"

namespace lamvil {
struct Identifier;
struct Macro;

// Filled by the preprocessor, each list in the order of the text. Without one, nothing is kept.
struct PreprocessingRecord {
  // A #define in a file.
  struct Definition {
    const Identifier *name;
    SourceLoc loc, last;
  };
  // A name in a file that means one: an expansion, #ifdef, defined() or #undef.
  struct Use {
    const Identifier *name;
    SourceLoc loc, definition;
  };
  // The name in an #include with its quotes, and what it found.
  struct Include {
    SourceLoc first, last;
    const SourceText *file;
  };
  // What a conditional leaves out, from the directive in front of it to the one behind it.
  struct Skipped {
    SourceLoc first, last;
  };
  OwnedVec<Definition> definitions;
  OwnedVec<Use> uses;
  OwnedVec<Include> includes;
  OwnedVec<Skipped> skipped;
  // Where the macros are defined; those of the command line and of the compiler are not here.
  DenseMap<const Macro *, SourceLoc> places;
};
} // namespace lamvil
