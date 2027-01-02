#include "X86Processors.h"
#if defined(__x86_64__)
#include <cpuid.h>
#endif

namespace lamvil {
constexpr uint32_t v2 = x86_64_v2 | x86_pclmul, v3 = x86_64_v3 | x86_pclmul;

struct NamedProcessor {
  std::string_view name;
  uint32_t features;
  std::string_view intrinsic_extensions, macro;
};
constexpr NamedProcessor processors[] = {
    {"nehalem", x86_64_v2, "", "corei7"},
    {"westmere", v2, "", "corei7"},
    {"sandybridge", v2 | x86_avx, "xsaveopt", "corei7"},
    {"ivybridge", v2 | x86_f16c, "fsgsbase rdrnd xsaveopt", "corei7"},
    {"haswell", v3, "fsgsbase invpcid rdrnd xsaveopt", "corei7"},
    {"broadwell", v3, "adx fsgsbase invpcid prfchw rdrnd rdseed xsaveopt", "corei7"},
    {"skylake", v3 | x86_aes, "adx clflushopt fsgsbase invpcid prfchw rdrnd rdseed sgx xsavec xsaveopt xsaves",
     "corei7"},
    {"alderlake", v3 | x86_aes | x86_sha,
     "adx avxvnni clflushopt clwb fsgsbase gfni hreset invpcid kl movdir64b movdiri pconfig pku prfchw ptwrite rdpid "
     "rdrnd rdseed serialize sgx vaes vpclmulqdq waitpkg widekl xsavec xsaveopt xsaves",
     "corei7"},
    {"znver1", v3 | x86_aes | x86_sha,
     "adx clflushopt clzero fsgsbase mwaitx prfchw rdrnd rdseed sse4a xsavec xsaveopt xsaves", "znver1"},
    {"znver2", v3 | x86_aes | x86_sha,
     "adx clflushopt clwb clzero fsgsbase mwaitx prfchw rdpid rdpru rdrnd rdseed sse4a wbnoinvd xsavec xsaveopt xsaves",
     "znver2"},
    {"znver3", v3 | x86_aes | x86_sha,
     "adx clflushopt clwb clzero fsgsbase invpcid mwaitx pku prfchw rdpid rdpru rdrnd rdseed sse4a vaes vpclmulqdq "
     "wbnoinvd xsavec xsaveopt xsaves",
     "znver3"},
};
constexpr struct {
  std::string_view name, other;
} aliases[] = {{"corei7", "nehalem"},
               {"corei7-avx", "sandybridge"},
               {"core-avx-i", "ivybridge"},
               {"core-avx2", "haswell"},
               {"raptorlake", "alderlake"}};

#if defined(__x86_64__)
// Registers of the instruction cpuid, by function and subfunction.
enum CpuidRegister { Ecx1, Ebx7, Ecx7, Edx7, Eax7_1, EaxD_1, Ebx14, Ebx19, Ecx80000001, Ebx80000008, NumRegisters };

// Where cpuid reports the extensions of both tables of X86Features.h.
constexpr struct {
  std::string_view name;
  CpuidRegister reg;
  uint8_t bit;
  // It is only usable if the system saves the registers of 256 bits.
  bool needs_avx = false;
} host_bits[] = {
    {"sse3", Ecx1, 0},
    {"pclmul", Ecx1, 1},
    {"ssse3", Ecx1, 9},
    {"fma", Ecx1, 12, true},
    {"sse4.1", Ecx1, 19},
    {"sse4.2", Ecx1, 20},
    {"crc32", Ecx1, 20},
    {"movbe", Ecx1, 22},
    {"popcnt", Ecx1, 23},
    {"aes", Ecx1, 25},
    {"xsave", Ecx1, 26, true},
    {"avx", Ecx1, 28, true},
    {"f16c", Ecx1, 29, true},
    {"rdrnd", Ecx1, 30},
    {"fsgsbase", Ebx7, 0},
    {"sgx", Ebx7, 2},
    {"bmi", Ebx7, 3},
    {"avx2", Ebx7, 5, true},
    {"bmi2", Ebx7, 8},
    {"invpcid", Ebx7, 10},
    {"rdseed", Ebx7, 18},
    {"adx", Ebx7, 19},
    {"clflushopt", Ebx7, 23},
    {"clwb", Ebx7, 24},
    {"sha", Ebx7, 29},
    {"pku", Ecx7, 4},
    {"waitpkg", Ecx7, 5},
    {"gfni", Ecx7, 8},
    {"vaes", Ecx7, 9, true},
    {"vpclmulqdq", Ecx7, 10, true},
    {"rdpid", Ecx7, 22},
    {"kl", Ecx7, 23},
    {"movdiri", Ecx7, 27},
    {"movdir64b", Ecx7, 28},
    {"serialize", Edx7, 14},
    {"pconfig", Edx7, 18},
    {"avxvnni", Eax7_1, 4, true},
    {"hreset", Eax7_1, 22},
    {"xsaveopt", EaxD_1, 0, true},
    {"xsavec", EaxD_1, 1, true},
    {"xsaves", EaxD_1, 3, true},
    {"ptwrite", Ebx14, 4},
    {"widekl", Ebx19, 2},
    {"lzcnt", Ecx80000001, 5},
    {"sse4a", Ecx80000001, 6},
    {"prfchw", Ecx80000001, 8},
    {"mwaitx", Ecx80000001, 29},
    {"clzero", Ebx80000008, 0},
    {"rdpru", Ebx80000008, 4},
    {"wbnoinvd", Ebx80000008, 9},
};

static std::optional<X86Processor> hostProcessor() {
  unsigned regs[NumRegisters] = {}, a, b, c, d;
  // __get_cpuid_count() leaves the registers alone if there is no such function.
  auto query = [&](unsigned function, unsigned subfunction) {
    a = b = c = d = 0;
    __get_cpuid_count(function, subfunction, &a, &b, &c, &d);
  };
  query(1, 0), regs[Ecx1] = c;
  query(7, 0), regs[Ebx7] = b, regs[Ecx7] = c, regs[Edx7] = d;
  if (a)
    query(7, 1), regs[Eax7_1] = a;
  query(0xd, 1), regs[EaxD_1] = a;
  query(0x14, 0), regs[Ebx14] = b;
  query(0x19, 0), regs[Ebx19] = b;
  query(0x80000001, 0), regs[Ecx80000001] = c;
  query(0x80000008, 0), regs[Ebx80000008] = b;
  bool has_avx = false;
  if (regs[Ecx1] >> 27 & 1) {
    unsigned saved, high;
    asm("xgetbv" : "=a"(saved), "=d"(high) : "c"(0));
    has_avx = regs[Ecx1] >> 28 & 1 && (saved & 6) == 6;
  }
  if (const bool has_avx512 = regs[Ebx7] >> 16 & 1; has_avx512 && has_avx)
    return std::nullopt;
  X86Processor p;
  for (const auto &row : host_bits)
    if (regs[row.reg] >> row.bit & 1 && (has_avx || !row.needs_avx)) {
      if (const X86Extension *e = findX86Extension(row.name))
        p.features |= std::bit_floor(e->bits);
      p.intrinsic_extensions |= x86IntrinsicExtensions(row.name);
    }
  p.shstk = regs[Ecx7] >> 7 & 1;
  return p;
}
#else
static std::optional<X86Processor> hostProcessor() { return std::nullopt; }
#endif

std::optional<X86Processor> findX86Processor(std::string_view name) {
  if (name == "native")
    return hostProcessor();
  if (name == "x86-64-v2" || name == "x86-64-v3")
    return X86Processor{name.ends_with('2') ? x86_64_v2 : x86_64_v3, 0, {}};
  for (const auto &a : aliases)
    if (a.name == name)
      name = a.other;
  for (const NamedProcessor &p : processors)
    if (p.name == name)
      return X86Processor{p.features, x86IntrinsicExtensions(p.intrinsic_extensions), p.macro, name == "alderlake"};
  return std::nullopt;
}
} // namespace lamvil
