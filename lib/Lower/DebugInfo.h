//===- DebugInfo.h - What debuggers see of the source -----------*- C++ -*-===//
#pragma once

#include "HIR/HIR.h"
#include "IR/IR.h"
#include "Support/DenseMap.h"
#include <vector>

namespace lamvil::hir {
// Fills ModuleInfo::debug_entries.
class DebugInfo {
  ModuleInfo &m;
  Arena &arena;
  // By QualType::opaque() of the canonical type.
  DenseMap<uint64_t, uint32_t> types;
  // Records and enumerations whose members are not described yet.
  std::vector<std::pair<const Type *, uint32_t>> incomplete;
  // Ranges of variable arrays whose variable may come later in the function, and those variables.
  std::vector<std::pair<uint32_t, const Variable *>> variable_ranges;
  std::vector<std::pair<const Variable *, uint32_t>> sizes;

  // The last function.
  const Function *function = nullptr;
  uint32_t function_entry = 0, outermost_block = 0;

  uint32_t add(const DebugEntry &e) { return m.debug_entries.push(e); }
  uint32_t describe(QualType t);
  void describeArray(QualType t, uint32_t entry);
  void describeRecord(const Record &r, uint32_t entry);
  void describeEnum(const Enum &e, uint32_t entry);
  std::string_view nameOf(const Decl &d) { return d.name ? arena.save(d.name->name) : std::string_view(); }

public:
  DebugInfo(ModuleInfo &m, Arena &arena) : m(m), arena(arena) {}
  uint32_t typeEntry(QualType t);
  // The blocks of the function follow its entry in the order of Body::scopes.
  uint32_t addFunction(const Function &f, const Body &body);
  // The entry of a scope in the last function. Its outermost block shares that of the parameters.
  uint32_t scopeEntry(uint32_t scope) const { return function_entry + (scope == outermost_block ? 0 : scope); }
  // Whether what is in `f` can still be added.
  bool isOpen(const Function *f) const { return f == function; }
  // `symbol`: ~0 for a local variable.
  uint32_t addVariable(const Variable &v, uint32_t parent, uint32_t symbol, uint32_t file, uint32_t line);
  void finishFunction();
  // When all types are complete that will ever be.
  void finish();
};
} // namespace lamvil::hir
