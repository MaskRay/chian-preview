//===- Diagnostics.h - What the front end says about the source -*- C++ -*-===//
#pragma once

#include "Lex/SourceManager.h"

namespace lamvil {
// `loc`: 0 if the note has no place.
struct Note {
  SourceLoc loc;
  std::string text;
};
using Notes = std::vector<Note>;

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
  struct Error {
    SourceLoc loc;
    std::string text;
    Notes notes;
  };
  // With `has_failed`, the last one is that which ended the work.
  std::vector<Error> errors;
  // Those before it, and how many errors there may be; 0: any number.
  unsigned num_earlier = 0, limit = 1;

  explicit Diagnostics(const SourceManager &sources) : sources(sources) {}
  // "FILE:LINE:COLUMN: ", or empty if `loc` is in no file.
  std::string place(SourceLoc loc) const;
  void error(SourceLoc loc, std::string message);
  // Adds them to the error that ended the work. Does nothing without one.
  void addNotes(const Notes &notes);
  void unsupported(SourceLoc loc, std::string feature);
  // Puts the error to the earlier ones. Returns whether to look for others.
  bool goOn();
  std::string print() const;
};
} // namespace lamvil
