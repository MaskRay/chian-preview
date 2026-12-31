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
  const bool is_cxx;
  // By QualType::opaque() of the canonical type.
  DenseMap<uint64_t, uint32_t> types;
  // The types of `this`, by QualType::opaque() of the object.
  DenseMap<uint64_t, uint32_t> object_pointers;
  DenseMap<const NamespaceDecl *, uint32_t> namespaces;
  // Records and enumerations whose members are not described yet.
  std::vector<std::pair<const Type *, uint32_t>> incomplete;
  // Ranges of variable arrays whose variable may come later in the function, and those variables.
  std::vector<std::pair<uint32_t, const Variable *>> variable_ranges;
  std::vector<std::pair<const Variable *, uint32_t>> sizes;

  struct FunctionEntry {
    uint32_t entry, outermost_block;
  };
  DenseMap<const Function *, FunctionEntry> functions;
  FunctionEntry current = {};
  // Declarations of virtual functions in classes, and the definitions that refer to them.
  DenseMap<const Function *, uint32_t> members;
  std::vector<std::pair<uint32_t, const Function *>> definitions;
  // Classes and enumerations in functions that had no entry yet.
  std::vector<std::pair<uint32_t, const Function *>> local_types;

  uint32_t add(const DebugEntry &e) { return m.debug_entries.push(e); }
  uint32_t describe(QualType t);
  void describeArray(QualType t, uint32_t entry);
  void describeRecord(const Record &r, uint32_t entry);
  void describeEnum(const Enum &e, uint32_t entry);
  void describeBases(const Record &r, uint32_t entry);
  void describeVirtualFunctions(const Record &r, uint32_t entry);
  void addTemplateArguments(const Instance &instance, uint32_t parent);
  // `object`: of a member function, or null.
  void addParameterTypes(QualType function, QualType object, uint32_t parent);
  uint32_t objectPointer(QualType object);
  uint32_t scopeOf(const Decl &d);
  // Of a class or enumeration, which may be in a function.
  uint32_t scopeOfType(const Decl &d, const Function *f);

public:
  DebugInfo(ModuleInfo &m, Arena &arena, bool is_cxx) : m(m), arena(arena), is_cxx(is_cxx) {}
  // Without scopes, but with the arguments of a template.
  std::string_view nameOf(const Decl &d, const Instance *instance = nullptr);
  std::string_view functionName(const Function &f);
  uint32_t typeEntry(QualType t);
  // The blocks of the function follow its entry in the order of Body::scopes.
  uint32_t addFunction(const Function &f, const Body &body, uint32_t subprogram);
  // The entry of a scope in the last function. Its outermost block shares that of the parameters.
  uint32_t scopeEntry(uint32_t scope) const { return current.entry + (scope == current.outermost_block ? 0 : scope); }
  uint32_t addLocal(const Variable &v, uint32_t scope, uint32_t file, uint32_t line);
  // `function`: that around a static variable, or null.
  void addGlobal(const Variable &v, const Function *function, uint32_t symbol, uint32_t file, uint32_t line);
  void finishFunction();
  // When all types are complete that will ever be.
  void finish();
};
} // namespace lamvil::hir
