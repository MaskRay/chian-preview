//===- WrittenTypes.h - Where declarations name typedefs --------*- C++ -*-===//
#pragma once

#include "HIR/Decl.h"
#include "Support/DenseMap.h"
#include <vector>

namespace lamvil::hir {
// Which typedefs a declaration names in its type. It is read along with the type, whose qualifiers count: those that
// the type of `alias` lacks are written in front of it. Null: the declaration names none.
struct WrittenType {
  // A typedef or alias; the rest is that of its own type.
  const Decl *alias = nullptr;
  // What a pointer, reference, array or pointer to member has as QualType::element, and the result of a function.
  const WrittenType *element = nullptr;
  // Of a function; empty if none names a typedef.
  std::span<const WrittenType *const> params = {};
};

// What only debug information needs of the source, by declaration.
struct WrittenTypes {
  // Of variables, parameters, fields and typedefs, and the type of a function for a function.
  DenseMap<const Decl *, const WrittenType *> types;
  // The typedefs in a class that something has named, in that order.
  DenseMap<const Record *, std::vector<const Decl *>> members;
  // The static data members of complete classes. Variable::init is their value if it is known.
  DenseMap<const Record *, std::vector<const Variable *>> static_members;
  // The names of a structured binding, by the object behind them.
  DenseMap<const Variable *, std::vector<const Variable *>> bindings;
  // The using-directives outside of functions: the namespace that has it, null for the file, and the one it names.
  std::vector<std::pair<const NamespaceDecl *, const NamespaceDecl *>> using_directives;

  const WrittenType *of(const Decl &d) const {
    const auto it = types.find(&d);
    return it == types.end() ? nullptr : it->second;
  }
};
} // namespace lamvil::hir
