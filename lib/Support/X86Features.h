#pragma once
#include <cstdint>
#include <string_view>

namespace lamvil {
// The extensions of x86-64 beyond SSE2 whose builtins are supported, as bits. A set has the bits of all that its
// members imply.
constexpr uint8_t x86_sse3 = 1, x86_ssse3 = 2 | x86_sse3, x86_crc32 = 4, x86_pclmul = 8, x86_sse41 = 16 | x86_ssse3,
                  x86_aes = 32;

// The extensions that `name` of -mNAME or of the attribute target turns on; 0 for any other.
constexpr uint8_t x86FeaturesOf(std::string_view name) {
  if (name == "sse3")
    return x86_sse3;
  if (name == "ssse3")
    return x86_ssse3;
  if (name == "sse4.1")
    return x86_sse41;
  // SSE4.2, which sse4 stands for, includes CRC32. Its other builtins are not supported.
  if (name == "sse4" || name == "sse4.2")
    return x86_sse41 | x86_crc32;
  if (name == "crc32")
    return x86_crc32;
  if (name == "pclmul")
    return x86_pclmul;
  if (name == "aes")
    return x86_aes;
  return 0;
}
} // namespace lamvil
