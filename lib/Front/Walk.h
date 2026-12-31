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
  std::function<void(std::span<const ExprTree *const> list, DepthMask mask)> full_expression;
  // Whether the patterns of expansions, and the operands of sizeof... and folds, count. Without them the names are
  // those that an expansion around the tree is for, also those in the parameters of templates and the classes of a
  // lambda.
  bool with_expansions = true;
  // Whether the operands of decltype and of the noexcept of a function count.
  bool with_operands = true;
  // Whether attributes, and what templates, classes and functions have in them, count although with_expansions is set.
  bool with_declarations = false;
  // With them, if it is set: called for each declaration; false leaves out what is in it.
  std::function<bool(const DeclTree &)> declaration;
  // The function or class whose names are walked.
  const DeclTree *container = nullptr;
  // For `declaration`: it is the operator() of a lambda.
  bool isLambdaCall() const { return is_lambda_call; }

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
    if (isInside())
      walk(t->attributes());
    switch (t->kind) {
    case TypeTreeKind::Auto:
    case TypeTreeKind::Name:
    case TypeTreeKind::MemberPointer:
    case TypeTreeKind::Deduced:
      return walk(t->name);
    case TypeTreeKind::Tag:
      return walk(with_declarations ? t->decl : nullptr);
    case TypeTreeKind::Decltype:
      return walk(with_operands ? t->value : nullptr);
    case TypeTreeKind::Array:
    case TypeTreeKind::Typeof:
    case TypeTreeKind::PackElement:
    case TypeTreeKind::BitInt:
      return walk(t->value);
    case TypeTreeKind::Function:
      for (const ParamTree *p : t->function->params)
        if (!p->is_pack || with_expansions)
          walk(p->type);
      if (isInside())
        walk(t->function->requires_clause);
      for (const ArgTree &a : t->function->thrown)
        walk(with_declarations ? a.type : nullptr);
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
    finish(is_full, {&e, 1});
  }
  // The arguments of a call or an initializer are parts of one expression.
  void walk(std::span<ExprTree *const> list) {
    if (list.empty())
      return;
    const bool is_full = !std::exchange(is_in_expression, true);
    for (const ExprTree *e : list)
      walkParts(*e);
    finish(is_full, list);
  }
  void walkParts(const ExprTree &tree) {
    const ExprTree *const e = &tree;
    if (!with_expansions &&
        (e->kind == ExprKind::PackSize || e->kind == ExprKind::Fold || e->kind == ExprKind::Expansion))
      return;
    if (expression && !expression(*e))
      return;
    if (hasOperands(e->kind) && (e->kind != ExprKind::PackElement || with_expansions))
      walk(e->a());
    if (hasOperands(e->kind) && !hasList(e->kind))
      walk(e->b());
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
      return walk(e->list());
    case ExprKind::Call:
    case ExprKind::Subscript:
    case ExprKind::BracedList:
      return walk(e->list());
    case ExprKind::Conditional:
    case ExprKind::Choose:
      return walk(e->c);
    case ExprKind::Designated:
      return walk(e->b() ? e->c : nullptr);
    case ExprKind::Trait:
    case ExprKind::TypesCompatible:
      return walk(e->types());
    case ExprKind::Generic:
      for (const GenericChoice &c : e->choices())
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
    if (l.call_template && isInside())
      walk(l.call_template->params), walk(l.call_template->requires_clause);
    if (f && isInside()) {
      is_lambda_call = true;
      return walk(f);
    }
    if (f)
      walk(f->type), walk(f->body);
  }
  void walk(TemplateParamTrees params) {
    for (const TemplateParamTree *p : params) {
      if (with_declarations && declaration)
        declaration(*p);
      if (!p->is_pack || with_declarations)
        walk(p->constraint), walk(p->type), walk(p->params), walk(p->default_arg);
    }
  }
  void walk(AttributeTrees attributes) {
    for (const AttributeTree &a : attributes)
      // One of a pragma is not in the tree.
      if (!a.base && (!a.is_expansion || with_declarations))
        walk(a.type), walk(a.args);
  }
  void walk(const DeclTree *d) {
    if (!d)
      return;
    if (isInside())
      walk(d->attributes());
    if (with_declarations && d->qualified())
      walk(d->qualified()->scope()), walk(d->qualified()->args());
    if (with_declarations && declaration && !declaration(*d))
      return;
    switch (d->kind) {
    case DeclTreeKind::Variable:
    case DeclTreeKind::Field:
      if (const Specifiers *s = as<VariableTree>(d)->specifiers; s && isInside())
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
      return walk(as<StaticAssertTree>(d)->condition), walk(as<StaticAssertTree>(d)->message);
    default:
      return isInside() ? walkInner(d) : void();
    }
  }
  void walkInner(const DeclTree *d) {
    // What is in the head of a template is of what it declares, and what is in a lambda of the function around it.
    const DeclTree *const of = d->kind == DeclTreeKind::Template ? as<TemplateTree>(d)->pattern : d;
    const bool is_container = !std::exchange(is_lambda_call, false) && of &&
                              (of->kind == DeclTreeKind::Class || of->kind == DeclTreeKind::Function) && d->symbol;
    const DeclTree *const outer = std::exchange(container, is_container ? d : container);
    walkBody(d);
    container = outer;
  }
  void walkBody(const DeclTree *d) {
    switch (d->kind) {
    case DeclTreeKind::Class:
      for (const BaseTree &b : as<ClassTree>(d)->bases)
        walk(b.is_expansion && !with_declarations ? nullptr : b.type);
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
      if (f.specifiers && with_declarations)
        walk(f.specifiers->explicit_value);
      if (with_declarations)
        walk(f.converted());
      for (const ParamTree *p : f.params)
        walk(p->init);
      for (const MemberInitTree &m : f.inits)
        if (!m.is_expansion || with_declarations)
          walk(m.name), walk(m.args);
      return walk(f.body);
    }
    default:
      return with_declarations ? walkOther(d) : void();
    }
  }
  void walkOther(const DeclTree *d) {
    switch (d->kind) {
    case DeclTreeKind::Template: {
      const auto &t = *as<TemplateTree>(d);
      walk(t.params), walk(t.requires_clause), walk(t.args);
      return walk(t.pattern), walk(t.value);
    }
    case DeclTreeKind::Friend:
      return walk(as<FriendTree>(d)->type), walk(as<FriendTree>(d)->decl);
    case DeclTreeKind::Instantiation:
      return walk(as<InstantiationTree>(d)->class_name), walk(as<InstantiationTree>(d)->decl);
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
    if (s->kind == StmtKind::Declaration || s->kind == StmtKind::RangeFor || s->kind == StmtKind::Expansion)
      for (const DeclTree *d : s->decls)
        walk(d);
    if (s->kind == StmtKind::Try)
      for (const HandlerTree &h : s->handlers)
        walk(h.variable), walk(h.body);
    if (s->kind == StmtKind::Asm && with_declarations)
      for (const auto &operands : {s->assembly->outputs, s->assembly->inputs})
        for (const AsmOperandTree &o : operands)
          walk(o.value);
    if (s->kind == StmtKind::LoopHint)
      for (const LoopHintTree &h : s->hints)
        walk(h.value);
    walk(s->body), walk(s->other);
    is_in_expression = is_outer_expression;
  }

private:
  bool is_in_expression = false;
  // The function that is walked next is the operator() of a lambda.
  bool is_lambda_call = false;
  bool isInside() const { return !with_expansions || with_declarations; }

  void finish(bool is_full, std::span<const ExprTree *const> list) {
    if (is_full)
      is_in_expression = false;
    if (!is_full || !full_expression)
      return;
    DepthMask mask = 0;
    for (const ExprTree *e : list)
      mask |= e->mask;
    full_expression(list, mask);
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
