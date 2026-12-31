//===- Builtins.cpp - Functions that the compiler knows -------------------===//
#include "HIR/Builtins.h"

namespace lamvil::hir {
constexpr BuiltinInfo infos[] = {
    {"", "", false},
#define LIBRARY(name, type) {#name, type, true},
#define BUILTIN(name, type) {"__builtin_" #name, type, false},
#define OTHER(name, type) {#name, type, false},
#include "HIR/Builtins.def"
};

const BuiltinInfo &builtinInfo(uint16_t id) { return infos[id]; }

void addBuiltins(IdentifierTable &identifiers, const LangOptions &lang) {
  for (uint16_t id = 1; id != std::size(infos); ++id) {
    std::string_view name = infos[id].name;
    if (name.starts_with("__builtin_coro_") && lang.standard < LangOptions::CXX20)
      continue;
    if (!lang.isCXX() && (id == uint16_t(Builtin::is_constant_evaluated) || id == uint16_t(Builtin::source_location)))
      continue;
    identifiers.get(name).builtin = id;
    if (infos[id].is_library || name.ends_with("_chk")) {
      std::string prefixed = "__builtin_";
      // __builtin___memcpy_chk
      identifiers.get(prefixed.append(name)).builtin = id;
    }
  }
}
} // namespace lamvil::hir
