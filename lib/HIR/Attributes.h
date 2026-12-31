//===- Attributes.h - Where attributes can stand --------------------------===//
#pragma once

#include "HIR/Decl.h"

namespace lamvil::hir {
namespace AttributePlaces {
enum : uint32_t {
  OnNothing = 0,
  OnFn = 1,
  // Not static and not const.
  OnMethod = 1 << 1,
  OnFnPtr = 1 << 2,
  OnLocal = 1 << 3,
  OnGlobal = 1 << 4,
  OnParam = 1 << 5,
  OnField = 1 << 6,
  OnBitField = 1 << 7,
  OnClass = 1 << 8,
  OnEnum = 1 << 9,
  OnTypedef = 1 << 10,
  OnNamespace = 1 << 11,
  OnEnumerator = 1 << 12,
  OnLabel = 1 << 13,
  OnBinding = 1 << 14,
  OnStmt = 1 << 15,
  OnType = 1 << 16,
  // Behind a pointer or the parameters of a function.
  OnChunk = 1 << 17,
  OnAll = 1 << 18,
  // Not a place: only one language has the attribute with these spellings.
  OnOnlyC = 1 << 19,
  OnOnlyCXX = 1 << 20,
};
} // namespace AttributePlaces

// What clang's Attr.td says.
struct AttributeRule {
  std::string_view name;
  // __attribute__((name)), [[name]], [[gnu::name]] or [[clang::name]].
  enum Spelling : uint8_t { G = 1, S = 2, N = 4, C = 8 };
  uint8_t spellings;
  // 255: any number.
  uint8_t min_args, max_args;
  // A set of AttributePlaces; another declaration is an error, `text` says where it can stand.
  uint32_t places;
  bool is_error;
  std::string_view text;
  // The bit in Attributes::exclusive or -1, and those that it excludes.
  int8_t number;
  uint32_t excluded;
};

// The name without the underscores around it.
std::string_view plainAttribute(std::string_view name);

// An attribute as it is written. The functions that return a text say what is wrong; it is empty if nothing is.
struct WrittenAttribute {
  std::string_view scope, name;
  bool in_brackets = false;

  std::string text() const { return (scope.empty() ? "" : std::string(scope) + "::") + std::string(name); }
  // One of AttributeRule::Spelling, or 0 for the scope of another compiler.
  uint8_t spelling() const;
  // Null for one that is not known.
  const AttributeRule *rule(bool is_cxx) const;
  // `args`: with the parentheses, or empty.
  std::string checkArguments(const AttributeRule &r, std::span<const Token> args) const;
  // `place`: one of AttributePlaces, or 0 if it is not known yet.
  std::string checkPlace(const AttributeRule &r, uint32_t place) const;
  // Adds the attribute to `set`, unless one in it excludes it.
  std::string addTo(uint32_t &set, const AttributeRule &r) const;
};

// Of a variable or a function: a set of AttributePlaces.
uint32_t placeOf(const Entity &e);
// What is wrong with the attributes of one more declaration of `e`, or an empty text.
std::string checkAttributesOf(Entity &e, const Attributes &a);
} // namespace lamvil::hir
