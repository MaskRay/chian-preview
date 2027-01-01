//===- X86CpuModel.h - Names of __builtin_cpu_is and __builtin_cpu_supports -===//
#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace lamvil {
// The word of __cpu_model at the byte `offset` is `number` on such a CPU.
struct CpuModelField {
  uint32_t offset, number;
};
// Of a vendor, a family or a model: intel, amdfam19h, znver3. Empty if the name is not known.
std::optional<CpuModelField> findCpuModel(std::string_view name);
// The number of a bit: the first 32 are in __cpu_model, the others in __cpu_features2. Empty if the name is not known.
std::optional<uint32_t> findCpuFeature(std::string_view name);
} // namespace lamvil
