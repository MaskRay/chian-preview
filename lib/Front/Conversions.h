//===- Conversions.h - Conversions of arguments and candidates ---*- C++ -*-===//
#pragma once

#include "HIR/HIR.h"
#include "Support/Containers.h"

namespace lamvil::hir {
struct StandardConversion {
  enum Rank : uint8_t { Exact, Promotion, Conversion, ComplexToReal, None } rank = None;
  bool is_to_bool = false, is_to_void = false, is_derived_to_base = false;
  // Of a reference: whether it is one to an rvalue, and binds one.
  bool is_reference = false, is_rvalue_reference = false, binds_rvalue = false, binds_function = false;
  // The object of a member function without & or &&: it may be both.
  bool is_plain_object = false;
  // From a string literal to a pointer that is not const. Also set if the constructor of a user-defined conversion takes
  // the literal like this.
  bool is_deprecated = false;
  // Of an enumeration with a fixed type: to that type, not to what it is promoted to.
  bool is_to_underlying = false;
  // After the conversion of arrays and functions to pointers. Of a reference: what it refers to.
  QualType from = {}, to = {};

  explicit operator bool() const { return rank != None; }
};

// How an argument gets the type of a parameter.
struct Conversion {
  enum Kind : uint8_t { None, Standard, User, Ellipsis } kind = None;
  // The one from a list to a std::initializer_list is better than others.
  bool is_initializer_list = false;
  bool is_ambiguous = false;
  // User: whether there is one has not been looked at.
  bool is_open = false;
  // Standard: all of it. User: that of the result of the function.
  StandardConversion standard = {};
  // A constructor or a conversion function.
  Function *function = nullptr;
  // From a list to an array: its type, and how many of its elements get a value.
  QualType array = {};
  uint64_t num_elements = 0;

  explicit operator bool() const { return kind != None; }
};

struct Candidate {
  Function *function = nullptr;
  SmallVector<Conversion, 2> conversions = {};
  // Of a conversion function: from its result to the type that is wanted.
  StandardConversion result = {};
  // C++20: written with another operator, or with the operands exchanged.
  bool is_rewritten = false, is_reversed = false;
  // A constructor in direct initialization, which goes before a conversion function that is as good.
  bool is_direct = false;
  // Without a function: the types of the operands of a builtin operator.
  QualType builtin[2] = {};
  // In the deduction of the arguments of a class: what the function was made from.
  const Template *guide = nullptr;
  // Set for the guide of a constructor: the class template, whose constraints the guide has as well. Null for an alias,
  // where clang does not compare them.
  Template *guide_class = nullptr;
  // Of two guides that are as good, the one with the higher rank is taken.
  enum GuideRank : uint8_t { OfConstructorTemplate, OfConstructor, OfCopy, OfProgram } guide_rank = {};
};

// 0 is no operator. Larger ones bind stronger.
struct BinaryOperator {
  unsigned precedence;
  NodeKind kind;
};

enum class InitKind : uint8_t { Copy, Direct };
} // namespace lamvil::hir
