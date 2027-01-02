//===- Completion.cpp - The names that fit at a cursor --------------------===//
#include "Front/Parser.h"
#include "Front/References.h"
#include "Front/Waiting.h"
#include <algorithm>

namespace lamvil::front {
// Adds the names that the scope declares, also in declarations that wait.
static void addNames(const Scope &s, std::vector<const Identifier *> &names) {
  for (const Symbol *newest : s.table)
    for (const Symbol *symbol = newest; symbol; symbol = symbol->prev)
      if (!symbol->is_hidden) {
        names.push_back(symbol->name);
        break;
      }
  if (s.waiting)
    for (const auto &link : s.waiting->outline.links)
      names.push_back(link.name);
}

// With those of inline namespaces and using-directives.
static void addNamespace(const Scope &s, std::vector<const Identifier *> &names, std::vector<const Scope *> &visited) {
  if (std::ranges::find(visited, &s) != visited.end())
    return;
  visited.push_back(&s);
  addNames(s, names);
  for (const Nominated &n : s.nominated())
    addNamespace(*n.scope, names, visited);
}

void Parser::addMembers(Class &c, std::vector<const Identifier *> &names) {
  u.decls.complete(c);
  if (const ClassTree *const t = c.tree ? c.tree->definition : nullptr; t && t->inner)
    addNames(*t->inner, names);
  for (const hir::BaseClass &b : c.bases)
    addMembers(as<Class>(*b.record), names);
}

// Those of a class that depends on parameters, and of its bases as far as they can be guessed.
static void addLikelyMembers(References &guess, const ClassTree &c, std::vector<const Identifier *> &names,
                             unsigned depth = 64) {
  if (c.inner)
    addNames(*c.inner, names);
  for (const BaseTree &b : c.bases)
    if (const ClassTree *const base = depth ? guess.likelyClassOf(b) : nullptr)
      addLikelyMembers(guess, *base, names, depth - 1);
}

void Parser::complete(std::vector<const Identifier *> &names) {
  // Constructors, conversion functions and the like have names in braces.
  std::erase_if(names, [](const Identifier *id) { return !id || id->name.starts_with('{'); });
  std::ranges::sort(names, {}, &Identifier::name);
  const auto rest = std::ranges::unique(names);
  names.erase(rest.begin(), rest.end());
  u.client.complete(names);
  u.has_completed = true;
}

// E. or E->
void Parser::completeMember(const ExprTree &object, bool is_arrow) {
  auto *value = const_cast<ExprTree *>(&object);
  if (is_arrow) {
    ExprTree *const e = exprTree(ExprKind::Unary, t, t, value);
    e->op = Tok::Star;
    value = e;
  }
  TypeTree type;
  type.kind = TypeTreeKind::Decltype, type.value = value, type.mask = value->mask, type.extent = value->extent;
  QualType known = knownType(type);
  if (known && known->isReference())
    known = known.element();
  std::vector<const Identifier *> names;
  References guess(u);
  if (known && known->isRecord()) {
    addMembers(as<Class>(*known->record), names);
  } else if (object.kind == ExprKind::This) {
    const Scope *s = scope;
    while (s && !(s->kind == Scope::Class && !as<ClassTree>(s->owner)->is_lambda))
      s = s->parent;
    if (s)
      addLikelyMembers(guess, *as<ClassTree>(s->owner), names);
  } else if (const ClassTree *const c = known ? nullptr : guess.likelyClassOf(object, is_arrow)) {
    addLikelyMembers(guess, *c, names);
  }
  complete(names);
}

// `r`: what is in front of "::", or null for a name without that.
void Parser::completeName(const ScopeRef *r) {
  std::vector<const Identifier *> names;
  std::vector<const Scope *> visited;
  References guess(u);
  auto add_class = [&](const ClassTree &c, Class *instance) {
    Scratch scratch;
    Errors errors(u);
    Cx cx;
    cx.state = &scratch.state, cx.errors = &errors;
    if (!instance && !c.is_templated)
      instance = u.lookup.classOfTree(cx, c);
    if (instance)
      addMembers(*instance, names);
    else
      addLikelyMembers(guess, c.definition ? *c.definition : c, names);
  };
  if (r) {
    if (r->kind == ScopeRef::Namespace)
      addNamespace(*r->space, names, visited);
    else if (r->kind == ScopeRef::Instance)
      addMembers(*r->cls, names);
    else if (r->kind == ScopeRef::Enum && r->enumeration->definition && r->enumeration->definition->inner)
      addNames(*r->enumeration->definition->inner, names);
    else if (r->tree)
      add_class(*r->tree, nullptr);
    return complete(names);
  }
  for (const Scope *s = scope; s; s = s->parent) {
    const Scope &in = s->real() ? *s->real() : *s;
    if (in.kind == Scope::Class && in.owner)
      add_class(*as<ClassTree>(in.owner), s->instance());
    else
      addNamespace(in, names, visited);
  }
  complete(names);
}

// for (auto &v : range) has no initializer: if the cursor is in the loop, v gets *range.begin(), or *range for an
// array.
void Parser::initializeElement(ExprTree *range, ShortSpan<ExprTree *const> &init, InitStyle &style) {
  const Token *const body = t + 1, *end = body;
  if (!body->is(Tok::LBrace))
    while (!end->is(Tok::Semi) && !end->is(Tok::Eof))
      ++end;
  if (!at(Tok::RParen) || !u.hasCursor(body, body->is(Tok::LBrace) ? &tokens[body->match] : end))
    return;
  TypeTree type;
  type.kind = TypeTreeKind::Decltype, type.value = range, type.mask = range->mask, type.extent = range->extent;
  QualType known = knownType(type);
  if (known && known->isReference())
    known = known.element();
  ExprTree *value = range;
  if (!known || !known->isArray()) {
    NameTree *const n = make<NameTree>(t, t);
    n->id = &u.identifiers.get("begin"), n->from = scope, n->order = u.num_orders;
    value = exprTree(ExprKind::Member, t, t, range);
    value->op = Tok::Dot, value->name = n;
    value = exprTree(ExprKind::Call, t, t, value);
  }
  value = exprTree(ExprKind::Unary, t, t, value);
  value->op = Tok::Star;
  init = save(std::vector<ExprTree *>{value}), style = InitStyle::Copy;
}
} // namespace lamvil::front
