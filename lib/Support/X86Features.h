#pragma once
#include <bit>
#include <cstdint>
#include <string_view>

namespace lamvil {
// The extensions of x86-64 beyond SSE2 that lamvil generates code for or has builtins of. A set of them is bits; those
// of an extension have the bits of all that it implies, and the highest one is its own.
constexpr uint32_t x86_sse3 = 1, x86_ssse3 = 2 | x86_sse3, x86_sse41 = 16 | x86_ssse3, x86_crc32 = 4, x86_pclmul = 8,
                   x86_aes = 32, x86_sha = 64, x86_popcnt = 128, x86_sse42 = 256 | x86_sse41, x86_lzcnt = 512,
                   x86_bmi = 1024, x86_bmi2 = 2048, x86_xsave = 4096, x86_avx = 8192 | x86_sse42 | x86_xsave,
                   x86_fma = 16384 | x86_avx, x86_avx2 = 32768 | x86_avx, x86_f16c = 65536 | x86_avx,
                   x86_movbe = 131072;
// Those that come with SSE4.2 unless an option turns them off.
constexpr uint32_t x86_with_sse42 = x86_crc32 | x86_popcnt;
// Of -march=x86-64-v2 and -march=x86-64-v3.
constexpr uint32_t x86_64_v2 = x86_sse42 | x86_with_sse42,
                   x86_64_v3 = x86_64_v2 | x86_avx2 | x86_fma | x86_f16c | x86_bmi | x86_bmi2 | x86_lzcnt | x86_movbe;

struct X86Extension {
  // Of -mNAME, attribute target and target-features.
  std::string_view name;
  uint32_t bits;
  // What is predefined with it.
  std::string_view macro;
};
constexpr X86Extension x86_extensions[] = {
    {"sse3", x86_sse3, "__SSE3__ 1"},    {"ssse3", x86_ssse3, "__SSSE3__ 1"},    {"sse4.1", x86_sse41, "__SSE4_1__ 1"},
    {"crc32", x86_crc32, "__CRC32__ 1"}, {"pclmul", x86_pclmul, "__PCLMUL__ 1"}, {"aes", x86_aes, "__AES__ 1"},
    {"sha", x86_sha, "__SHA__ 1"},       {"popcnt", x86_popcnt, "__POPCNT__ 1"}, {"sse4.2", x86_sse42, "__SSE4_2__ 1"},
    {"lzcnt", x86_lzcnt, "__LZCNT__ 1"}, {"bmi", x86_bmi, "__BMI__ 1"},          {"bmi2", x86_bmi2, "__BMI2__ 1"},
    {"xsave", x86_xsave, "__XSAVE__ 1"}, {"avx", x86_avx, "__AVX__ 1"},          {"fma", x86_fma, "__FMA__ 1"},
    {"avx2", x86_avx2, "__AVX2__ 1"},    {"f16c", x86_f16c, "__F16C__ 1"},       {"movbe", x86_movbe, "__MOVBE__ 1"},
};

// Returns the extension called `name`, or null.
constexpr const X86Extension *findX86Extension(std::string_view name) {
  for (const X86Extension &e : x86_extensions)
    if (e.name == name)
      return &e;
  return nullptr;
}

// The bits that the attribute target turns on for `name`; 0 if it has none.
constexpr uint32_t x86FeaturesOf(std::string_view name) {
  if (name == "sse4" || name == "sse4.2")
    return x86_sse42 | x86_with_sse42;
  const X86Extension *e = findX86Extension(name);
  return !e ? 0 : (e->bits & x86_sse42) == x86_sse42 ? e->bits | x86_with_sse42 : e->bits;
}

// `features` without the extension of `bits` and those that include it.
constexpr uint32_t withoutX86Feature(uint32_t features, uint32_t bits) {
  for (const X86Extension &e : x86_extensions)
    if (e.bits & std::bit_floor(bits))
      features &= ~std::bit_floor(e.bits);
  return features;
}
} // namespace lamvil
