//===- Walk.h - The names in a tree -----------------------------*- C++ -*-===//
#pragma once

#include "Front/Tree.h"
#include <functional>

namespace lamvil::front {
// Calls functions for each name that a tree has, from the left to the right.
class NameWalker {
public:
  std::function<void(const NameTree &)> name;
  // If it is set, called for each expression; false leaves out what is in it.
  std::function<bool(const ExprTree &)> expression;
  // If it is set, called behind each full-expression.
  std::function<void(uint32_t first, uint32_t last)> full_expression;
  // Whether the patterns of expansions, and the operands of sizeof... and folds, count. Without them the names are
  // those that an expansion around the tree is for, also those in the parameters of templates and the classes of a
  // lambda.
  bool with_expansions = true;
  // Whether the operands of decltype and of the noexcept of a function count.
  bool with_operands = true;

  void walk(const NameTree *n) {
    if (!n)
      return;
    walk(n->scope()), walk(n->scope_type());
    name(*n);
    walk(n->args()), walk(n->type());
  }
  void walk(const ArgTree &a) {
    if (!a.is_expansion || with_expansions)
      walkPattern(a);
  }
  // Also if the argument is an expansion.
  void walkPattern(const ArgTree &a) { walk(a.type), walk(a.value), walk(a.tmpl); }
  void walk(std::span<const ArgTree> args) {
    for (const ArgTree &a : args)
      walk(a);
  }
  void walk(const TypeTree *t) {
    if (!t)
      return;
    if (t->kind != TypeTreeKind::PackElement || with_expansions)
      walk(t->element);
    if (!with_expansions)
      walk(t->attributes);
    switch (t->kind) {
    case TypeTreeKind::Auto:
    case TypeTreeKind::Name:
    case TypeTreeKind::MemberPointer:
    case TypeTreeKind::Deduced:
      return walk(t->name);
    case TypeTreeKind::Decltype:
      return walk(with_operands ? t->value : nullptr);
    case TypeTreeKind::Array:
    case TypeTreeKind::Typeof:
    case TypeTreeKind::PackElement:
      return walk(t->value);
    case TypeTreeKind::Function:
      for (const ParamTree *p : t->function->params)
        if (!p->is_pack || with_expansions)
          walk(p->type);
      if (!with_expansions)
        walk(t->function->requires_clause);
      return walk(with_operands ? t->function->noexcept_value : nullptr);
    default:
      return;
    }
  }
  void walk(const ExprTree *e) {
    if (!e)
      return;
    const bool is_full = !std::exchange(is_in_expression, true);
    walkParts(*e);
    finish(is_full, *e, *e);
  }
  // The arguments of a call or an initializer are parts of one expression.
  void walk(std::span<ExprTree *const> list) {
    if (list.empty())
      return;
    const bool is_full = !std::exchange(is_in_expression, true);
    for (const ExprTree *e : list)
      walkParts(*e);
    finish(is_full, *list.front(), *list.back());
  }
  void walkParts(const ExprTree &tree) {
    const ExprTree *const e = &tree;
    if (!with_expansions &&
        (e->kind == ExprKind::PackSize || e->kind == ExprKind::Fold || e->kind == ExprKind::Expansion))
      return;
    if (expression && !expression(*e))
      return;
    if (e->kind != ExprKind::PackElement || with_expansions)
      walk(e->a);
    walk(e->b), walk(e->c);
    switch (e->kind) {
    case ExprKind::Name:
    case ExprKind::Member:
    case ExprKind::PackSize:
      return walk(e->name);
    case ExprKind::Cast:
    case ExprKind::NamedCast:
    case ExprKind::CompoundLiteral:
    case ExprKind::Query:
    case ExprKind::Offsetof:
    case ExprKind::VAArg:
    case ExprKind::BuiltinCast:
      return walk(e->type);
    case ExprKind::Construct:
      walk(e->type);
      return walk(e->list);
    case ExprKind::Call:
    case ExprKind::Subscript:
    case ExprKind::BracedList:
    case ExprKind::Designated:
      return walk(e->list);
    case ExprKind::Trait:
    case ExprKind::TypesCompatible:
      return walk(e->types);
    case ExprKind::Generic:
      for (const GenericChoice &c : e->choices)
        walk(c.type), walk(c.value);
      return;
    case ExprKind::New:
      walk(e->allocation->placement), walk(e->allocation->type), walk(e->allocation->count);
      return walk(e->allocation->init);
    case ExprKind::Lambda:
      return walk(*e->lambda);
    case ExprKind::Requires:
      for (const ParamTree *p : e->requirements->params)
        if (!p->is_pack || with_expansions)
          walk(p->type);
      for (const Requirement &r : e->requirements->requirements)
        walk(r.value), walk(r.type), walk(r.constraint);
      return;
    case ExprKind::Statement:
      return walk(e->block);
    default:
      return;
    }
  }
  void walk(const LambdaTree &l) {
    for (const CaptureTree &c : l.captures)
      if (!c.is_expansion || with_expansions)
        walk(c.name), walk(c.variable);
    const FunctionTree *f = l.call ? l.call : l.call_template ? as<FunctionTree>(l.call_template->pattern) : nullptr;
    if (l.call_template && !with_expansions)
      walk(l.call_template->params), walk(l.call_template->requires_clause);
    if (f && !with_expansions)
      return walk(f);
    if (f)
      walk(f->type), walk(f->body);
  }
  void walk(TemplateParamTrees params) {
    for (const TemplateParamTree *p : params)
      if (!p->is_pack)
        walk(p->constraint), walk(p->type), walk(p->params), walk(p->default_arg);
  }
  void walk(AttributeTrees attributes) {
    for (const AttributeTree &a : attributes)
      if (!a.is_expansion)
        walk(a.type), walk(a.args);
  }
  void walk(const DeclTree *d) {
    if (!d)
      return;
    if (!with_expansions)
      walk(d->attributes);
    switch (d->kind) {
    case DeclTreeKind::Variable:
    case DeclTreeKind::Field:
      if (const Specifiers *s = as<VariableTree>(d)->specifiers; s && !with_expansions)
        walk(s->attributes);
      walk(as<VariableTree>(d)->bit_width);
      [[fallthrough]];
    case DeclTreeKind::Param:
      return walk(as<ValueTree>(d)->type), walk(as<ValueTree>(d)->init);
    case DeclTreeKind::Binding:
      return walk(as<BindingTree>(d)->init);
    case DeclTreeKind::Typedef:
      return walk(as<TypedefTree>(d)->type);
    case DeclTreeKind::Using:
      return walk(as<UsingTree>(d)->is_expansion && !with_expansions ? nullptr : as<UsingTree>(d)->target);
    case DeclTreeKind::StaticAssert:
      return walk(as<StaticAssertTree>(d)->condition);
    default:
      return with_expansions ? void() : walkInner(d);
    }
  }
  void walkInner(const DeclTree *d) {
    switch (d->kind) {
    case DeclTreeKind::Class:
      for (const BaseTree &b : as<ClassTree>(d)->bases)
        walk(b.is_expansion ? nullptr : b.type);
      for (const DeclTree *m : as<ClassTree>(d)->members)
        walk(m);
      return;
    case DeclTreeKind::Enum:
      walk(as<EnumTree>(d)->underlying);
      for (const EnumeratorTree *e : as<EnumTree>(d)->enumerators)
        walk(e->value);
      return;
    case DeclTreeKind::Function: {
      const auto &f = *as<FunctionTree>(d);
      walk(f.type);
      for (const ParamTree *p : f.params)
        walk(p->init);
      for (const MemberInitTree &m : f.inits)
        if (!m.is_expansion)
          walk(m.name), walk(m.args);
      return walk(f.body);
    }
    default:
      return;
    }
  }
  void walk(const StmtTree *s) {
    if (!s)
      return;
    const bool is_outer_expression = std::exchange(is_in_expression, false);
    walk(s->init), walk(s->condition.value), walk(s->condition.variable), walk(s->value);
    if (s->kind == StmtKind::Case)
      walk(s->value_end);
    if (s->kind == StmtKind::Block)
      for (const StmtTree *x : s->list)
        walk(x);
    if (s->kind == StmtKind::Declaration || s->kind == StmtKind::RangeFor)
      for (const DeclTree *d : s->decls)
        walk(d);
    if (s->kind == StmtKind::Try)
      for (const HandlerTree &h : s->handlers)
        walk(h.variable), walk(h.body);
    walk(s->body), walk(s->other);
    is_in_expression = is_outer_expression;
  }

private:
  bool is_in_expression = false;

  void finish(bool is_full, const ExprTree &first, const ExprTree &last) {
    if (is_full)
      is_in_expression = false;
    if (is_full && full_expression)
      full_expression(first.extent.first, last.extent.last);
  }
};

// Whether the tree names a pack that nothing in it expands.
template <class Tree> bool hasPack(const Tree *tree) {
  bool has_pack = false;
  NameWalker walker;
  walker.with_expansions = false;
  walker.name = [&](const NameTree &n) { has_pack |= !n.isQualified() && n.symbol && n.symbol->is_pack; };
  walker.walk(tree);
  return has_pack;
}
} // namespace lamvil::front
