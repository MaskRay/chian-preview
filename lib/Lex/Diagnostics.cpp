//===- Diagnostics.cpp - What the front end says about the source ---------===//
#include "Lex/Diagnostics.h"

using namespace lamvil;

std::string Diagnostics::place(SourceLoc loc) const {
  const PresumedLoc p = sources.presumed(loc);
  return p.line ? std::string(p.file) + ":" + std::to_string(p.line) + ":" + std::to_string(p.column) + ": " : "";
}

void Diagnostics::error(SourceLoc loc, std::string message) {
  if (has_failed)
    return;
  has_failed = true;
  text = place(loc) + "error: " + message + "\n";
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
  if (earlier.find(text.substr(0, text.find('\n') + 1)) == earlier.npos)
    earlier += text, ++num_earlier;
  text.clear();
  has_failed = false;
  return true;
}
