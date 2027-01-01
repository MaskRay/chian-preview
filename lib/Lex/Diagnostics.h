//===- Diagnostics.h - What the front end says about the source -*- C++ -*-===//
#pragma once

#include "Lex/SourceManager.h"

namespace lamvil {
// An error ends the work. The parser can go on for others, but nothing is generated then.
class Diagnostics {
public:
  const SourceManager &sources;
  // Why the file has to take the older path; empty if it does not.
  std::string unsupported_reason;
  // For an index, which needs the rest of the file: what is not supported is an error like others, and the
  // preprocessor reads on behind errors.
  bool keeps_going = false;
  bool has_failed = false;
  // The error with its place.
  std::string text;
  // Those before it, and how many there may be; 0: any number.
  std::string earlier;
  unsigned num_earlier = 0, limit = 1;

  explicit Diagnostics(const SourceManager &sources) : sources(sources) {}
  // "FILE:LINE:COLUMN: ", or empty if `loc` is in no file.
  std::string place(SourceLoc loc) const;
  void error(SourceLoc loc, std::string message);
  void unsupported(SourceLoc loc, std::string feature);
  // Puts the error to the earlier ones. Returns whether to look for others.
  bool goOn();
};
} // namespace lamvil
