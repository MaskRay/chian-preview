#pragma once
#include <bit>
#include <cstdint>
#include <string_view>

namespace lamvil {
// The extensions of x86-64 beyond SSE2 whose builtins are supported. A set of them is bits; those of an extension
// have the bits of all that it implies, and the highest one is its own.
constexpr uint8_t x86_sse3 = 1, x86_ssse3 = 2 | x86_sse3, x86_sse41 = 16 | x86_ssse3, x86_crc32 = 4, x86_pclmul = 8,
                  x86_aes = 32, x86_sha = 64;

struct X86Extension {
  // Of -mNAME, attribute target and target-features.
  std::string_view name;
  uint8_t bits;
  // What is predefined with it.
  std::string_view macro;
};
constexpr X86Extension x86_extensions[] = {
    {"sse3", x86_sse3, "__SSE3__ 1"},    {"ssse3", x86_ssse3, "__SSSE3__ 1"},    {"sse4.1", x86_sse41, "__SSE4_1__ 1"},
    {"crc32", x86_crc32, "__CRC32__ 1"}, {"pclmul", x86_pclmul, "__PCLMUL__ 1"}, {"aes", x86_aes, "__AES__ 1"},
    {"sha", x86_sha, "__SHA__ 1"},
};

// Returns the extension called `name`, or null.
constexpr const X86Extension *findX86Extension(std::string_view name) {
  for (const X86Extension &e : x86_extensions)
    if (e.name == name)
      return &e;
  return nullptr;
}

// The bits that the attribute target turns on for `name`; 0 if it has none.
constexpr uint8_t x86FeaturesOf(std::string_view name) {
  // SSE4.2, which sse4 stands for, includes CRC32. Its other builtins are not supported.
  if (name == "sse4" || name == "sse4.2")
    return x86_sse41 | x86_crc32;
  const X86Extension *e = findX86Extension(name);
  return e ? e->bits : 0;
}

// `features` without the extension of `bits` and those that include it.
constexpr uint8_t withoutX86Feature(uint8_t features, uint8_t bits) {
  for (const X86Extension &e : x86_extensions)
    if (e.bits & std::bit_floor(bits))
      features &= ~std::bit_floor(e.bits);
  return features;
}
} // namespace lamvil
