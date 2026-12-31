//===- Diagnostics.cpp - What the front end says about the source ---------===//
#include "Lex/Diagnostics.h"

using namespace lamvil;

void Diagnostics::error(SourceLoc loc, std::string message) {
  if (has_failed)
    return;
  has_failed = true;
  PresumedLoc p = sources.presumed(loc);
  if (p.line)
    text = std::string(p.file) + ":" + std::to_string(p.line) + ":" + std::to_string(p.column) + ": ";
  text += "error: " + message + "\n";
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
  // Two instances of a template can have the same one.
  if (earlier.find(text) == earlier.npos)
    earlier += text, ++num_earlier;
  text.clear();
  has_failed = false;
  return true;
}
