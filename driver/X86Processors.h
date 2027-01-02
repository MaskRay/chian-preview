#pragma once
#include "Support/X86Features.h"
#include <optional>

namespace lamvil {
struct X86Processor {
  // Of X86Features.h.
  uint32_t features = 0;
  uint64_t intrinsic_extensions = 0;
  // NAME of the predefined macros __NAME__ and __tune_NAME__, or empty.
  std::string_view macro;
  bool shstk = false;
};

// The processor of -march=`name`. None if it is unknown or has extensions that lamvil does not know, such as AVX-512:
// code that checks their macros would disagree with files that clang compiles.
std::optional<X86Processor> findX86Processor(std::string_view name);
} // namespace lamvil
