#pragma once
#include <cstdint>
#include <string_view>

namespace lamvil {
// The extensions of x86-64 beyond SSE2 whose builtins are supported, as bits. A set has the bits of all that its
// members imply.
constexpr uint8_t x86_sse3 = 1, x86_ssse3 = 2 | x86_sse3;

// The extensions that `name` of -mNAME or of the attribute target turns on; 0 for any other.
constexpr uint8_t x86FeaturesOf(std::string_view name) {
  if (name == "sse3")
    return x86_sse3;
  // SSE4 includes SSSE3.
  if (name == "ssse3" || name == "sse4" || name == "sse4.1" || name == "sse4.2")
    return x86_ssse3;
  return 0;
}
} // namespace lamvil
