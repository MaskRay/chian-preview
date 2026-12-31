//===- Attributes.cpp - Where attributes can stand ------------------------===//
#include "HIR/Attributes.h"
#include "Lex/Token.h"
#include <algorithm>

namespace lamvil::hir {
using namespace AttributePlaces;
using enum AttributeRule::Spelling;

constexpr AttributeRule rules[] = {
#include "HIR/AttributeTable.inc"
};

static const AttributeRule *ruleOf(std::string_view name, unsigned spelling) {
  for (auto r = std::ranges::lower_bound(rules, name, {}, &AttributeRule::name);
       r != std::end(rules) && r->name == name; ++r)
    if (r->spellings & spelling)
      return r;
  return nullptr;
}

// Of two sets in the order of the source: a pair that cannot be together, or an empty name.
static std::pair<std::string_view, std::string_view> conflictOf(uint32_t set, uint32_t later) {
  if (set && later)
    for (const AttributeRule &r : rules)
      if (r.number >= 0 && later >> r.number & 1 && r.excluded & set && r.name.find(':') == std::string_view::npos)
        for (const AttributeRule &o : rules)
          if (o.number >= 0 && r.excluded & set & 1u << o.number && o.name.find(':') == std::string_view::npos)
            return {r.name, o.name};
  return {};
}

std::string_view plainAttribute(std::string_view name) {
  if (name.size() > 4 && name.starts_with("__") && name.ends_with("__"))
    return name.substr(2, name.size() - 4);
  return name;
}

uint8_t WrittenAttribute::spelling() const {
  const std::string_view space = plainAttribute(scope);
  return !in_brackets ? G : scope.empty() ? S : space == "gnu" ? N : space == "clang" ? C : 0;
}

const AttributeRule *WrittenAttribute::rule(bool is_cxx) const {
  const uint8_t s = spelling();
  const AttributeRule *const r = s ? ruleOf(plainAttribute(name), s) : scope == "gsl" ? ruleOf(text(), S) : nullptr;
  return r && !(r->places & (is_cxx ? OnOnlyC : OnOnlyCXX)) ? r : nullptr;
}

std::string WrittenAttribute::checkArguments(const AttributeRule &r, std::span<const Token> args) const {
  const bool is_standard = spelling() == S;
  if (!args.empty() && is_standard && !r.max_args)
    return "attribute '" + text() + "' cannot have an argument list";
  if (args.size() == 2 && is_standard && r.max_args != 255)
    return "parentheses must be omitted if '" + std::string(name) + "' attribute's argument list is empty";
  // Arguments that nothing else reads.
  static constexpr std::string_view with_text[] = {"deprecated",  "error",   "nodiscard",
                                                   "unavailable", "warning", "warn_unused_result"};
  size_t first = 1;
  while (first < args.size() && args[first].is(Tok::LParen))
    ++first;
  if (args.size() > 2 && !args[first].is(Tok::String) && std::ranges::find(with_text, r.name) != std::end(with_text))
    return "expected string literal as argument of '" + std::string(name) + "' attribute";
  unsigned num_args = args.size() > 2, depth = 0;
  for (const Token &t : args) {
    // Commas may be in a list of template arguments.
    if (t.is(Tok::Less) || t.is(Tok::Ellipsis))
      return {};
    if (t.is(Tok::LParen) || t.is(Tok::LBracket) || t.is(Tok::LBrace))
      ++depth;
    else if (t.is(Tok::RParen) || t.is(Tok::RBracket) || t.is(Tok::RBrace))
      --depth;
    num_args += depth == 1 && t.is(Tok::Comma);
  }
  const unsigned max_args = r.name == "deprecated" && is_standard ? 1 : r.max_args;
  if (num_args >= r.min_args && (max_args == 255 || num_args <= max_args))
    return {};
  const auto count = [](unsigned n) { return std::to_string(n) + (n == 1 ? " argument" : " arguments"); };
  return "'" + text() + "' attribute " +
         (r.min_args != max_args ? (num_args < r.min_args ? "takes at least " + count(r.min_args)
                                                          : "takes no more than " + count(max_args))
          : !max_args            ? "takes no arguments"
          : max_args == 1        ? "takes one argument"
                                 : "requires exactly " + count(max_args));
}

std::string WrittenAttribute::checkPlace(const AttributeRule &r, uint32_t place) const {
  std::string_view error;
  if (place == OnStmt) {
    if (!(r.places & OnStmt))
      error = "cannot be applied to a statement";
  } else if (place == OnType || place == OnChunk) {
    if (in_brackets && !(r.places & OnType) && (place == OnType || spelling() != N))
      error = "cannot be applied to types";
  } else if (place && r.is_error && !(r.places & (place | OnAll))) {
    return "'" + text() + "' attribute " +
           (r.text.empty() ? "cannot be applied to a declaration" : "only applies to " + std::string(r.text));
  }
  return error.empty() ? std::string() : "'" + text() + "' attribute " + std::string(error);
}

std::string WrittenAttribute::addTo(uint32_t &set, const AttributeRule &r) const {
  if (r.number < 0)
    return {};
  const uint32_t bit = 1u << r.number;
  if (const auto [x, y] = conflictOf(set, bit); !x.empty())
    return "'" + text() + "' and '" + std::string(y) + "' attributes are not compatible";
  set |= bit;
  return {};
}

uint32_t placeOf(const Entity &e) {
  if (e.kind == DeclKind::Variable) {
    const auto &v = as<Variable>(e);
    const bool is_pointer = e.type->isPointer() && e.type.element()->isFunction();
    return (v.is_parameter                               ? OnParam
            : v.is_local && v.storage != Storage::Static ? OnLocal
                                                         : OnGlobal) |
           (is_pointer ? OnFnPtr : 0);
  }
  const auto &f = as<Function>(e);
  return f.parent && !f.is_static_member && !(f.type->method_quals & QualType::Const) ? OnMethod : OnFn;
}

std::string checkAttributesOf(Entity &e, const Attributes &a) {
  // A specialization does not have those of its template, and nothing can be added to an ifunc.
  if (const auto [x, y] = conflictOf(e.instance || e.attrs.rare->is_ifunc ? 0 : e.attrs.exclusive, a.exclusive);
      !x.empty())
    return "'" + std::string(x) + "' and '" + std::string(y) + "' attributes are not compatible";
  e.attrs.exclusive |= a.exclusive;
  if (e.attrs.own_visibility && a.own_visibility && e.attrs.own_visibility != a.own_visibility)
    return "visibility does not match previous declaration";
  return a.weak && e.linkage == Linkage::Internal ? "weak declaration cannot have internal linkage" : "";
}
} // namespace lamvil::hir
