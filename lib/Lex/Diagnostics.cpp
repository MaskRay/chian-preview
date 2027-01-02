//===- Diagnostics.cpp - What the front end says about the source ---------===//
#include "Lex/Diagnostics.h"
#include <algorithm>

using namespace lamvil;

std::string Diagnostics::place(SourceLoc loc) const {
  const PresumedLoc p = sources.presumed(loc);
  return p.line ? std::string(p.file) + ":" + std::to_string(p.line) + ":" + std::to_string(p.column) + ": " : "";
}

void Diagnostics::error(SourceLoc loc, std::string message) {
  if (has_failed)
    return;
  has_failed = true;
  errors.push_back({loc, std::move(message), {}});
}

void Diagnostics::addNotes(const Notes &notes) {
  if (has_failed)
    errors.back().notes.insert(errors.back().notes.end(), notes.begin(), notes.end());
}

void Diagnostics::unsupported(SourceLoc loc, std::string feature) {
  if (has_failed)
    return;
  error(loc, feature + " is not supported yet");
  if (!keeps_going)
    unsupported_reason = std::move(feature);
}

bool Diagnostics::goOn() {
  if (!unsupported_reason.empty() || num_earlier + 1 == limit)
    return false;
  // Two instances of a template can have the same one, with other notes.
  const Error &last = errors.back();
  if (std::any_of(errors.begin(), errors.end() - 1,
                  [&](const Error &e) { return e.text == last.text && place(e.loc) == place(last.loc); }))
    errors.pop_back();
  else
    ++num_earlier;
  has_failed = false;
  return true;
}

std::string Diagnostics::print() const {
  std::string text;
  for (const Error &e : errors) {
    text += place(e.loc) + "error: " + e.text + "\n";
    for (const Note &n : e.notes)
      text += place(n.loc) + "note: " + n.text + "\n";
  }
  return text;
}
