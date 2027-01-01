//===- X86CpuModel.cpp - Names of __builtin_cpu_is and __builtin_cpu_supports -===//
// The numbers are the ABI of __cpu_model and __cpu_features2 in libgcc and compiler-rt.
#include "HIR/X86CpuModel.h"
#include <algorithm>

namespace lamvil {
namespace {
struct CpuName {
  std::string_view name;
  uint8_t number;
};
} // namespace

// clang-format off
static constexpr CpuName vendors[] = {
    {"intel", 1}, {"amd", 2}, {"other", 5}};
static constexpr CpuName types[] = {
    {"bonnell", 1}, {"core2", 2}, {"corei7", 3}, {"amdfam10h", 4}, {"amdfam15h", 5}, {"silvermont", 6}, {"knl", 7},
    {"btver1", 8}, {"btver2", 9}, {"amdfam17h", 10}, {"knm", 11}, {"goldmont", 12}, {"goldmont-plus", 13},
    {"tremont", 14}, {"amdfam19h", 15}, {"zhaoxin_fam7h", 16}, {"sierraforest", 17}, {"grandridge", 18},
    {"clearwaterforest", 19}, {"amdfam1ah", 20}, {"hygonfam18h", 21}, {"atom", 1}, {"amdfam10", 4}, {"amdfam15", 5},
    {"slm", 6}, {"amdfam1a", 20}};
static constexpr CpuName subtypes[] = {
    {"nehalem", 1}, {"westmere", 2}, {"sandybridge", 3}, {"barcelona", 4}, {"shanghai", 5}, {"istanbul", 6},
    {"bdver1", 7}, {"bdver2", 8}, {"bdver3", 9}, {"bdver4", 10}, {"znver1", 11}, {"ivybridge", 12}, {"haswell", 13},
    {"broadwell", 14}, {"skylake", 15}, {"skylake-avx512", 16}, {"cannonlake", 17}, {"icelake-client", 18},
    {"icelake-server", 19}, {"znver2", 20}, {"cascadelake", 21}, {"tigerlake", 22}, {"cooperlake", 23},
    {"sapphirerapids", 24}, {"alderlake", 25}, {"znver3", 26}, {"rocketlake", 27}, {"zhaoxin_fam7h_lujiazui", 28},
    {"znver4", 29}, {"graniterapids", 30}, {"graniterapids-d", 31}, {"arrowlake", 32}, {"arrowlake-s", 33},
    {"pantherlake", 34}, {"znver5", 36}, {"diamondrapids", 38}, {"novalake", 39}, {"znver6", 40}, {"c86-4g-m4", 41},
    {"c86-4g-m6", 42}, {"c86-4g-m7", 43}, {"c86-4g-m8", 44}, {"emeraldrapids", 24}, {"raptorlake", 25},
    {"meteorlake", 25}, {"gracemont", 25}, {"lunarlake", 33}, {"wildcatlake", 34}, {"razorlake", 39}};
static constexpr CpuName features[] = {
    {"cmov", 0}, {"mmx", 1}, {"popcnt", 2}, {"sse", 3}, {"sse2", 4}, {"sse3", 5}, {"ssse3", 6}, {"sse4.1", 7},
    {"sse4.2", 8}, {"avx", 9}, {"avx2", 10}, {"sse4a", 11}, {"fma4", 12}, {"xop", 13}, {"fma", 14}, {"avx512f", 15},
    {"bmi", 16}, {"bmi2", 17}, {"aes", 18}, {"pclmul", 19}, {"avx512vl", 20}, {"avx512bw", 21}, {"avx512dq", 22},
    {"avx512cd", 23}, {"avx512vbmi", 26}, {"avx512ifma", 27}, {"avx512vpopcntdq", 30}, {"avx512vbmi2", 31},
    {"gfni", 32}, {"vpclmulqdq", 33}, {"avx512vnni", 34}, {"avx512bitalg", 35}, {"avx512bf16", 36},
    {"avx512vp2intersect", 37}, {"adx", 40}, {"cldemote", 42}, {"clflushopt", 43}, {"clwb", 44}, {"clzero", 45},
    {"cx16", 46}, {"enqcmd", 48}, {"f16c", 49}, {"fsgsbase", 50}, {"sahf", 54}, {"64bit", 55}, {"lwp", 56},
    {"lzcnt", 57}, {"movbe", 58}, {"movdir64b", 59}, {"movdiri", 60}, {"mwaitx", 61}, {"pconfig", 63}, {"pku", 64},
    {"prfchw", 66}, {"ptwrite", 67}, {"rdpid", 68}, {"rdrnd", 69}, {"rdseed", 70}, {"rtm", 71}, {"serialize", 72},
    {"sgx", 73}, {"sha", 74}, {"shstk", 75}, {"tbm", 76}, {"tsxldtrk", 77}, {"vaes", 78}, {"waitpkg", 79},
    {"wbnoinvd", 80}, {"xsave", 81}, {"xsavec", 82}, {"xsaveopt", 83}, {"xsaves", 84}, {"amx-tile", 85},
    {"amx-int8", 86}, {"amx-bf16", 87}, {"uintr", 88}, {"hreset", 89}, {"kl", 90}, {"widekl", 92}, {"avxvnni", 93},
    {"avx512fp16", 94}, {"x86-64", 95}, {"x86-64-v2", 96}, {"x86-64-v3", 97}, {"x86-64-v4", 98}, {"avxifma", 99},
    {"avxvnniint8", 100}, {"avxneconvert", 101}, {"cmpccxadd", 102}, {"amx-fp16", 103}, {"prefetchi", 104},
    {"raoint", 105}, {"amx-complex", 106}, {"avxvnniint16", 107}, {"sm3", 108}, {"sha512", 109}, {"sm4", 110},
    {"apxf", 111}, {"usermsr", 112}, {"avx10.1", 114}, {"avx10.2", 116}, {"amx-avx512", 117}, {"amx-fp8", 120},
    {"movrs", 121}, {"amx-movrs", 122}, {"avx512bmm", 123}, {"avx10v2aux", 124}, {"avx10.3", 127}};
// clang-format on

static std::optional<uint32_t> find(std::span<const CpuName> names, std::string_view name) {
  const auto i = std::ranges::find(names, name, &CpuName::name);
  return i == names.end() ? std::nullopt : std::optional<uint32_t>(i->number);
}

std::optional<CpuModelField> findCpuModel(std::string_view name) {
  uint32_t offset = 0;
  for (std::span<const CpuName> names :
       {std::span<const CpuName>(vendors), std::span<const CpuName>(types), std::span<const CpuName>(subtypes)}) {
    if (const std::optional<uint32_t> number = find(names, name))
      return CpuModelField{offset, *number};
    offset += 4;
  }
  return std::nullopt;
}

std::optional<uint32_t> findCpuFeature(std::string_view name) { return find(features, name); }
} // namespace lamvil
