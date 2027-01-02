//===- DebugInfo.h - What debuggers see of the source -----------*- C++ -*-===//
#pragma once

#include "HIR/HIR.h"
#include "HIR/WrittenTypes.h"
#include "IR/IR.h"
#include "Support/DenseMap.h"
#include <functional>
#include <vector>

namespace lamvil::hir {
// Fills ModuleInfo::debug_entries.
class DebugInfo {
  ModuleInfo &m;
  Arena &arena;
  const WrittenTypes &written;
  const bool is_cxx;
  const std::function<std::pair<uint32_t, uint32_t>(SourceLoc)> place_of;
  // By QualType::opaque() of the canonical type.
  DenseMap<uint64_t, uint32_t> types;
  // Pointers, references and qualified types, by kind << 32 | type.
  DenseMap<uint64_t, uint32_t> derived_types;
  DenseMap<const Decl *, uint32_t> typedefs;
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
  // Declarations of virtual functions and static variables in classes, and the definitions that refer to them.
  DenseMap<const Entity *, uint32_t> members;
  std::vector<std::pair<uint32_t, const Entity *>> definitions;
  // Classes and enumerations in functions that had no entry yet.
  std::vector<std::pair<uint32_t, const Function *>> local_types;

  uint32_t add(const DebugEntry &e) { return m.debug_entries.push(e); }
  void setPlace(DebugEntry &e, SourceLoc loc);
  uint32_t typedefEntry(const Decl &alias);
  uint32_t qualified(uint32_t type, unsigned quals);
  uint32_t describe(QualType t, const WrittenType *w);
  void addRanges(QualType t, uint32_t dimensions, uint32_t parent);
  void describeRecord(const Record &r, uint32_t entry);
  void describeEnum(const Enum &e, uint32_t entry);
  void describeBases(const Record &r, uint32_t entry);
  void describeVirtualFunctions(const Record &r, uint32_t entry);
  uint32_t declareStaticMember(const Variable &v, uint32_t record);
  void addTemplateArguments(const Instance &instance, uint32_t parent);
  // A type that has `type` as its only part.
  uint32_t derivedType(DebugEntry::KindTy kind, uint32_t type);
  // `object`: of a member function, or null.
  void addParameterTypes(QualType function, const WrittenType *w, QualType object, uint32_t parent);
  uint32_t namespaceEntry(const NamespaceDecl &n);
  uint32_t scopeOf(const Decl &d);
  // Of a class or enumeration, which may be in a function.
  uint32_t scopeOfType(const Decl &d, const Function *f);

public:
  // `place_of` returns the index in ModuleInfo::files and the line.
  DebugInfo(ModuleInfo &m, Arena &arena, const WrittenTypes &written, bool is_cxx,
            std::function<std::pair<uint32_t, uint32_t>(SourceLoc)> place_of)
      : m(m), arena(arena), written(written), is_cxx(is_cxx), place_of(std::move(place_of)) {}
  // Without scopes, but with the arguments of a template.
  std::string_view nameOf(const Decl &d, const Instance *instance = nullptr);
  std::string_view functionName(const Function &f);
  uint32_t typeEntry(QualType t, const WrittenType *w = nullptr);
  // The blocks of the function follow its entry in the order of Body::scopes.
  uint32_t addFunction(const Function &f, const Body &body, uint32_t subprogram);
  // The entry of a scope in the last function. Its outermost block shares that of the parameters.
  uint32_t scopeEntry(uint32_t scope) const { return current.entry + (scope == current.outermost_block ? 0 : scope); }
  uint32_t addLocal(const Variable &v, uint32_t scope);
  // `function`: that around a static variable, or null.
  void addGlobal(const Variable &v, const Function *function, uint32_t symbol);
  std::span<const Variable *const> bindingsOf(const Variable &object) const {
    const auto it = written.bindings.find(&object);
    return it == written.bindings.end() ? std::span<const Variable *const>() : it->second;
  }
  void finishFunction();
  // When all types are complete that will ever be.
  void finish();
};
} // namespace lamvil::hir
