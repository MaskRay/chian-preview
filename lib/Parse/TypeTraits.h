//===- TypeTraits.h - Names of traits ---------------------------*- C++ -*-===//
#pragma once

#include <string_view>

namespace lamvil::hir {
// For __has_builtin.
bool isTraitName(std::string_view name);
} // namespace lamvil::hir
