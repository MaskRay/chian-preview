//===- Waiting.h - Declarations that nobody has asked for yet ---*- C++ -*-===//
#pragma once

#include "Front/Outline.h"
#include "Front/Tree.h"
#include <vector>

namespace lamvil::front {
class Unit;

// Where the parser is.
struct ParserPlace {
  Scope *scope;
  FunctionTree *function = nullptr;
  ClassTree *cls = nullptr;
  // The lists of template parameters around.
  unsigned depth = 0;
};

// Tokens in a class that see all of it: read behind the outermost one.
struct Delayed {
  enum Kind : uint8_t { Body, Default, Field, Noexcept } kind;
  const Token *at;
  ParserPlace place;
  // Its initializer or default argument waits.
  ValueTree *value = nullptr;
  FunctionTypeTree *type = nullptr;
  // The one in the class that the parameters are of.
  FunctionTree *body_of = nullptr;
};

// The declarations of a namespace or class in headers that wait until a lookup finds one of their names.
struct Waiting {
  Unit &u;
  Scope &scope;
  hir::Outline outline;
  struct State {
    // Of its first symbol: those of the whole declaration are reserved.
    uint32_t order;
    // Of a member: where the numbers for what sees the whole class begin, counted from the end of the class.
    uint32_t late_order = 0;
    bool is_read = false;
  };
  OwnedVec<State> states;
  // The rest is for members. How many numbers they need behind the class, and the last one in it, or 0.
  uint32_t num_late = 0, end_order = 0;
  unsigned depth = 0;
  // Until the outermost class ends: what sees all of it.
  OwnedVec<Delayed> *delayed = nullptr;
  // Those that were read, but are not in ClassTree::members.
  std::vector<DeclTree *> members;
  // Of a namespace, for Unit::readDefinitions alone: classes that were declared before, and functions defined outside
  // of their classes, by their own names.
  Waiting *classes = nullptr, *functions = nullptr;

  Waiting(Unit &u, Scope &scope) : u(u), scope(scope) {}

  bool has(const Identifier &name) const;
  // Reads those with the name, as far as the current declaration sees them.
  void read(const Identifier &name);
};
} // namespace lamvil::front
