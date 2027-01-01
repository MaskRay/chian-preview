//===- Mangle.h - Names in the object file ----------------------*- C++ -*-===//
#pragma once

#include "HIR/Decl.h"

namespace lamvil::hir {
// How a thunk or a covariant result adjusts a pointer: by a constant, and by what the virtual table has at an offset.
struct Adjustment {
  int64_t constant = 0, table_offset = 0;
  bool operator==(const Adjustment &) const = default;
  explicit operator bool() const { return constant || table_offset; }
};

// A piece of an expression that depends on template parameters, in the form that names have: a text or an argument.
struct EncodedPart {
  std::string_view text;
  TemplateArg arg;
  // For a parameter of a function or of a requires expression, whose text is what follows "fp" or "fL0p".
  bool is_param = false;
  // The list of a requires expression counts as that of a function: before its types, before its requirements, and
  // behind them.
  enum class List : uint8_t { None, Open, Suffix, Close } list = List::None;
  // Of the parameter: Variable::list_depth.
  int list_depth = 0;
  // The template that the text names, maybe with its scope or with others, or an identifier for the characters of a
  // literal, which names do not have. Expressions are equal if these are.
  const void *means = nullptr;
};
struct EncodedText {
  std::span<const EncodedPart> parts;
};
// What a template demands from its arguments.
struct EncodedConstraints {
  // The outermost class template around the function: clang names its member types without its parameters.
  const struct Template *around = nullptr;
  // A member template of a class template: its parameters where those of the class stand for themselves.
  std::span<const TemplateParam> params;
  // Of the clause behind the parameters, and of that behind the function.
  EncodedText clause, trailing_clause;
};
// The code of an operator in names.
std::string_view operatorCode(Tok op, bool is_unary, bool is_array = false);

// As the Itanium C++ ABI says. Functions and variables in "C" keep their names.
std::string mangle(const Entity &e, Variant variant, const Triple &target);
// The name of a type in its type_info.
std::string mangleType(QualType t, const Triple &target);
// The name of a lambda in its scope.
std::string mangleLambda(const Record &r, const Triple &target);
// `prefix`: TV, TT, TI or TS.
std::string mangleSpecial(std::string_view prefix, QualType t, const Triple &target);
// The object that is the argument of a template.
std::string mangleObject(const Variable &v, const Triple &target);
std::string mangleVariable(std::string_view prefix, const Variable &v, const Triple &target);
// `number` counts the temporaries of the variable that live as long as it.
std::string mangleTemporary(const Variable &v, unsigned number, const Triple &target);
std::string mangleConstructionTable(const Record &derived, uint64_t offset, const Record &base, const Triple &target);
std::string mangleThunk(const Function &f, Variant variant, Adjustment object, Adjustment result, const Triple &target);
// The enclosing function if `d` is local to one.
const Function *functionAround(const Decl &d);
// Whether another file can mean the same entity.
bool hasExternalName(const Decl &d);
bool hasExternalName(QualType t);

// What limits the visibility of a symbol: a set, as the strictest of its class, its arguments and its type counts.
enum VisibilityLimit : uint8_t {
  // Nothing in the source says it.
  LimitedByOption = 1,
  LimitedToProtected = 2,
  LimitedToHidden = 4,
};
uint8_t visibilityLimits(const Decl &d);
uint8_t visibilityLimits(QualType t);
// std::byte, whose accesses are those of characters.
bool isStdByte(const Enum &e);
} // namespace lamvil::hir
