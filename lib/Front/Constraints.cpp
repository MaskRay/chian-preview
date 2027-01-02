//===- Constraints.cpp - Concepts and requirements ------------------------===//
#include "Front/Unit.h"
#include "Front/Walk.h"
#include <set>

namespace lamvil::front {
//===----------------------------------------------------------------------===//
// Evaluation
//===----------------------------------------------------------------------===//

static bool isConjunction(const ExprTree &e) { return e.kind == ExprKind::Binary && e.op == Tok::AmpAmp; }
static bool isDisjunction(const ExprTree &e) { return e.kind == ExprKind::Binary && e.op == Tok::PipePipe; }

// "C<A>", or null.
static const NameTree *conceptIn(const ExprTree &e) {
  const Symbol *s = e.kind == ExprKind::Name && e.name->has_args ? e.name->symbol : nullptr;
  while (s && s->kind == SymbolKind::Using)
    s = s->target();
  return s && s->kind == SymbolKind::Template && s->tree && as<TemplateTree>(s->tree)->value ? e.name : nullptr;
}

// The parameter mapping of the atomic constraint `e`: the arguments for the template parameters that it names.
static ArgList mappedArgs(Unit &u, const Cx &cx, const ExprTree &e) {
  std::vector<const Symbol *> params;
  NameWalker walker;
  walker.name = [&](const NameTree &n) {
    const Symbol *s = n.isQualified() ? nullptr : n.symbol;
    if (s &&
        (s->kind == SymbolKind::TypeParam || s->kind == SymbolKind::ValueParam ||
         s->kind == SymbolKind::TemplateParam) &&
        std::find(params.begin(), params.end(), s) == params.end())
      params.push_back(s);
  };
  walker.walk(&e);
  ArgList args;
  for (const Symbol *s : params)
    if (const Env *env = u.lookup.envOf(cx.env, *s); env && env->kind == Env::Args && s->slot < env->args.size())
      args.push_back(env->args[s->slot]);
  return args;
}

std::optional<bool> Templates::holds(const Cx &cx, const ExprTree &e) {
  if (e.kind == ExprKind::Paren)
    return holds(cx, *e.a());
  if (isConjunction(e) || isDisjunction(e)) {
    const size_t size = u.because ? u.because->size() : 0;
    const std::optional<bool> a = holds(cx, *e.a());
    const std::optional<bool> value = !a || *a == isDisjunction(e) ? a : holds(cx, *e.b());
    // That one side of || is not satisfied does not matter then.
    if (value.value_or(false) && u.because)
      u.because->resize(size);
    return value;
  }
  Scratch scratch;
  Cx own = cx.unevaluated();
  own.accepts_extensions = !(e.mask & ~(UsesFrame | HasError));
  if (!own.state)
    own.state = &scratch.state;
  Attempt attempt(own);
  const Cx &x = attempt.cx;
  if (const NameTree *name = conceptIn(e)) {
    ArgList args;
    Tmpl *t = conceptOf(x, *name, args, /*allows_invalid=*/true);
    return t && isSatisfied(x, *t, args, cx.loc(e.extent)) && !attempt.failed();
  }
  // [temp.constr.atomic]/3: the constraint is false if an argument is invalid, also if it is the negation of a
  // requires-expression.
  auto is_invalid = [](const TemplateArg &a) { return a.kind == TemplateArg::Invalid; };
  if (cx.env && cx.env->kind == Env::Args && std::ranges::any_of(cx.env->args, is_invalid) &&
      std::ranges::any_of(mappedArgs(u, cx, e), is_invalid)) {
    u.rejection.error.clear();
    u.addInvalid(cx.loc(e.extent), cx.base, e.extent);
    return false;
  }
  // What the expression uses has constraints of its own, but the requirements of a requires-expression belong to it.
  std::string *const because = u.because;
  const bool is_requires = e.kind == ExprKind::Requires;
  if (!is_requires)
    u.because = nullptr;
  u.rejection.error.clear();
  NodeId value = u.exprs.check(x, e);
  if (value != Bad)
    value = u.operators.resolveName(x, value);
  const NodeId loaded = value == Bad ? Bad : u.nodes.rvalue(x, value);
  u.because = because;
  // What does not make sense with these arguments is false.
  if (loaded == Bad || attempt.failed()) {
    if (!is_requires)
      u.addInvalid(cx.loc(e.extent), cx.base, e.extent);
    return false;
  }
  std::string message;
  if (const QualType type = x.typeOf(loaded); !type->isBool())
    message = "atomic constraint must be of type 'bool' (found '" + u.print(type) + "')";
  else if (__int128 number = 0; u.constants.constantInteger(x, value, number)) {
    if (!number && because && !is_requires)
      u.addBecause(cx.loc(e.extent), "'" + textOf(cx.base, e.extent) + "' evaluated to false");
    return number != 0;
  } else if (u.constants.isUnknown())
    return false;
  else
    message = "a constraint is not a constant expression" + u.constants.evaluationNote();
  const SourceLoc loc = cx.loc(e.extent);
  if (cx.errors->isQuiet())
    u.loud.report(loc, message);
  cx.fail(loc, message);
  return {};
}

void Templates::explainCondition(const Cx &cx, const ExprTree &e) {
  if (e.kind == ExprKind::Paren)
    return explainCondition(cx, *e.a());
  if (isConjunction(e) || isDisjunction(e))
    return explainCondition(cx, *e.a()), explainCondition(cx, *e.b());
  if (conceptIn(e) || e.kind == ExprKind::Requires)
    holds(cx, e);
}

bool Templates::enterPattern(const Tmpl &t, BodyState &state, Errors &errors, Cx &out) {
  if (t.template_kind == Template::Function) {
    out = u.decls.contextOf(as<Fn>(*t.function), state, errors);
    return true;
  }
  Cx start;
  start.errors = &errors;
  return enter(start, t, t.own, out);
}

Tmpl *Templates::conceptOf(const Cx &cx, const NameTree &name) {
  Lookup::Found found;
  // The arguments lack the first one: only the template is looked up.
  NameTree plain = name;
  NameTree::Rare rare = *name.rare;
  rare.args = {};
  plain.has_args = false, plain.rare = &rare;
  if (!u.lookup.find(cx, plain, found))
    return nullptr;
  Decl *d = found.empty() ? nullptr : targetOf(found[0]);
  if (!d || d->kind != DeclKind::Template || as<Tmpl>(d)->template_kind != Template::Concept) {
    cx.fail(cx.loc(name.extent), "expected the name of a concept");
    return nullptr;
  }
  return as<Tmpl>(d);
}

Tmpl *Templates::conceptOf(const Cx &cx, const NameTree &name, ArgList &args, bool allows_invalid) {
  Tmpl *const t = conceptOf(cx, name);
  if (!t)
    return nullptr;
  for (const ArgTree &tree : name.args()) {
    const size_t size = args.size();
    Errors quiet(u);
    Cx c = cx;
    if (allows_invalid && !tree.is_expansion)
      c.errors = &quiet;
    if (argsOf(c, {&tree, 1}, args) && !quiet.has_failed)
      continue;
    if (c.errors != &quiet)
      return nullptr;
    args.resize(size);
    args.emplace_back().kind = TemplateArg::Invalid;
  }
  return t;
}

bool Templates::isSatisfied(const Cx &cx, Tmpl &t, std::span<const TemplateArg> args, SourceLoc loc) {
  ArgList all;
  if (!complete(cx, t, args, all, loc))
    return false;
  // An unsatisfied concept is evaluated again for its notes. The limit keeps C1<T> || C1<T *>, where C1 is such a
  // disjunction of another concept and so on, from taking exponential time.
  constexpr size_t max_size = 1 << 14;
  if (auto it = t.values.find({all});
      it != t.values.end() && (it->second.value || !u.because || u.because->size() > max_size))
    return it->second.value;
  Cx own;
  const Env *env = bind(t.env, depthOf(t), all);
  if (!enter(cx, t, env, own))
    return false;
  const size_t size = u.because ? u.because->size() : 0;
  if (u.because)
    u.addBecause(loc, all.size() == 1 && all[0].type
                          ? "'" + u.print(all[0].type) + "' does not satisfy '" + std::string(t.name->name) + "'"
                          : "'" + std::string(t.name->name) + print(all) + "' is not satisfied");
  const std::optional<bool> value = holds(own, *t.tree->value);
  if (value.value_or(false) && u.because)
    u.because->resize(size);
  if (!value)
    return false;
  t.values[{env->args}] = TemplateArg::ofInteger(u.types.get(TypeKind::Bool), *value);
  return *value;
}

// Whether the arguments fulfil what the list of parameters demands.
bool Templates::satisfiesParams(const Cx &outer, Tmpl &t, std::span<const TemplateArg> args, const Record *self) {
  Cx cx;
  return enter(outer, t, bind(t.env, depthOf(t), args), cx) &&
         (cx.access_class = self ? self : cx.access_class, true) && satisfiesEach(cx, t, args, false) &&
         (!t.tree->requires_clause || holds(cx, *t.tree->requires_clause).value_or(false));
}

bool Templates::satisfiesEach(const Cx &cx, const Tmpl &t, std::span<const TemplateArg> args, bool names_params) {
  for (size_t i = 0; i != t.params.size() && t.has_constraint; ++i) {
    const TemplateParam &p = t.params[i];
    if (!p.concept_decl)
      continue;
    const NameTree &constraint = *constraintOf(*t.tree->params[i]);
    if ((t.tree->params[i]->is_invented && (constraint.mask & UsesFrame)) != names_params)
      continue;
    const std::span<const TemplateArg> list = p.is_pack ? args[i].elements() : args.subspan(i, 1);
    for (size_t k = 0; k != list.size(); ++k) {
      Errors quiet(u);
      Cx c = p.is_pack ? cx.withPack(k) : cx;
      c.errors = &quiet;
      ArgList all{TemplateArg::ofType(list[k].type)};
      Tmpl *of = list[k].type ? conceptOf(c, constraint, all, /*allows_invalid=*/true) : nullptr;
      if (!of || !isSatisfied(c, *of, all, c.loc(constraint.extent)) || quiet.has_failed)
        return false;
    }
  }
  return true;
}

// The clause behind the parameters.
const ExprTree *Templates::clauseOf(const Function &f) {
  const FunctionTree *tree = as<Fn>(f).tree;
  const TypeTree *t = tree ? tree->type : nullptr;
  while (t && t->kind != TypeTreeKind::Function)
    t = t->element;
  return t ? t->function->requires_clause : nullptr;
}

bool Deductions::satisfiesConstraints(const Function &cf) {
  auto &f = const_cast<Fn &>(as<Fn>(cf));
  // The conversion of a closure to a pointer has the constraints of operator().
  if (const Record *r = f.parent; r && r->is_lambda && !r->call_template && f.function_kind == FunctionKind::Conversion)
    return satisfiesConstraints(*r->call_operator);
  const ExprTree *clause = Templates::clauseOf(f);
  Tmpl *const t = f.instance && f.instance->from ? &u.templates.templateOf(*f.instance->from) : nullptr;
  if (!clause && !(t && t->has_constraint))
    return true;
  if (!f.is_constraint_known || (!f.is_constraint_satisfied && u.because)) {
    // The clause looks for functions and finds the one that it constrains.
    if (f.is_constraint_pending) {
      u.loud.report(f.loc, "satisfaction of the constraint of '" + u.operators.nameOf(f) + "' depends on itself");
      return false;
    }
    f.is_constraint_pending = true;
    // The clause sees the parameters and the object.
    Errors quiet(u);
    Scratch scratch;
    // Names what a lambda has captured.
    if (f.parent && f.parent->is_lambda)
      scratch.state.function = &f, u.classes.createThis(f);
    const Cx cx = u.decls.contextOf(f, scratch.state, quiet).unevaluated();
    std::optional<bool> value = !t || u.templates.satisfiesEach(cx, *t, f.instance->args, true);
    if (*value && clause)
      value = u.templates.holds(cx, *clause);
    f.is_constraint_satisfied = value.value_or(false);
    f.is_constraint_known = value.has_value();
    f.is_constraint_pending = false;
  }
  return f.is_constraint_satisfied;
}

//===----------------------------------------------------------------------===//
// requires-expressions
//===----------------------------------------------------------------------===//

bool Templates::enterRequires(const Cx &outer, const RequiresTree &tree, SourceLoc loc, Cx &c,
                              std::vector<const Var *> &params) {
  c = outer;
  if (!tree.tree)
    return true;
  Frame *frame = u.arena.create<Frame>();
  *frame = {tree.tree, outer.state ? outer.function() : nullptr, u.arena.array<Decl *>(tree.tree->num_slots)};
  Env inner{Env::OfFrame};
  inner.outer = c.env, inner.frame = frame, inner.open = c.env ? c.env->open : 0;
  c.env = &u.envs.emplace_back(inner);
  auto create = [&](const Cx &with, const ParamTree &p, bool is_open) -> Var * {
    QualType type = u.type_trees.of(with, *p.type);
    if (!type)
      return nullptr;
    type = u.type_trees.adjustParameter(type);
    if (type->isVoid())
      return with.failTo(c.loc(p.extent), "argument may not have 'void' type"), nullptr;
    auto *v = u.create<Var>(DeclKind::Variable, c.loc(p.extent), p.name, is_open ? u.types.packExpansion(type) : type);
    v->is_parameter = v->is_local = true;
    v->list_depth = p.list_depth - 1, v->local_number = params.size();
    v->function = frame->function;
    v->typed = v->initialized = State::Known;
    params.push_back(v);
    return v;
  };
  for (const ParamTree *p : tree.params) {
    if (tree.params.size() == 1 && !p->name && !p->is_pack) {
      const QualType type = u.type_trees.of(c, *p->type);
      if (!type || Types::meansNoParameters(*p, type))
        return bool(type);
    }
    Decl *d;
    if (p->is_pack) {
      PackShape shape;
      ArgTree pattern;
      pattern.type = p->type;
      if (!shapeOf(c, pattern, shape, loc))
        return false;
      SmallVector<Decl *> elements;
      for (size_t i = 0; i != (shape.is_open ? 1 : shape.expansions.size()); ++i) {
        const bool is_open = shape.is_open || shape.expansions[i];
        elements.push_back(create(c.withPack(shape.is_open ? -1 : int32_t(i)), *p, is_open));
        if (!elements.back())
          return false;
      }
      auto *pack = u.create<PackDecl>(DeclKind::Pack, c.loc(p->extent), p->name, {});
      pack->elements = u.arena.copy(std::span<Decl *const>(elements)), pack->is_variable = true;
      d = pack;
    } else if (!(d = create(c, *p, false))) {
      return false;
    }
    if (p->symbol)
      frame->slots[p->symbol->slot] = d;
  }
  return true;
}

// Whether each requirement makes sense.
NodeId Templates::requires_(const Cx &outer, const RequiresTree &tree, SourceLoc loc) {
  Scratch scratch;
  Cx cx = outer.unevaluated();
  if (!cx.state)
    cx.state = &scratch.state;
  bool value;
  {
    Attempt attempt(cx);
    // [expr.prim.req.general]/5: outside a templated entity, an invalid requirement is an error.
    if (!tree.tree->is_templated)
      attempt.cx.errors = cx.errors;
    Cx c;
    // A variable length array in the operand of sizeof is an extension that functions accept as well.
    if (!tree.tree->is_templated && !cx.function())
      attempt.cx.bounds = Bounds::OfParameter;
    std::vector<const Var *> params;
    value = enterRequires(attempt.cx, tree, loc, c, params);
    for (const Requirement &r : tree.requirements) {
      if (!value || attempt.cx.failed())
        break;
      if (r.kind == Requirement::Type) {
        // A template argument in it is checked in a substitution, also in the body of a function.
        c.accepts_extensions = !(r.type->mask & ~(UsesFrame | HasError));
        u.rejection.error.clear();
        if (!(value = bool(u.type_trees.of(c, *r.type))))
          u.addInvalid(c.loc(r.type->extent), c.base, r.type->extent);
        continue;
      }
      if (r.kind == Requirement::Nested) {
        value = holds(c, *r.value).value_or(false);
        continue;
      }
      const uint32_t first_node = c.body().nodes.size();
      c.accepts_extensions = !(r.value->mask & ~(UsesFrame | HasError));
      std::string *const because = std::exchange(u.because, nullptr);
      u.rejection.error.clear();
      NodeId e = u.exprs.check(c, *r.value);
      if (e != Bad)
        e = u.operators.resolveName(c, e);
      value = e != Bad && u.operators.checkTemporaries(c, first_node);
      u.because = because;
      const SourceLoc at = c.loc(r.value->extent);
      if (!value || attempt.cx.failed())
        u.addInvalid(at, c.base, r.value->extent);
      if (value && r.is_noexcept) {
        value = !u.classes.canAnyThrow(c.body(), first_node) && u.operators.isDestroyedQuietly(c, e);
        if (because && !value)
          u.addBecause(at, "'" + textOf(c.base, r.value->extent) + "' may throw an exception");
      }
      if (value && r.constraint) {
        const Node n = c.node(e);
        const QualType type = n.isXValue()                           ? u.types.referenceTo(n.type, true)
                              : n.isLValue() || n.type->isFunction() ? u.types.referenceTo(n.type, false)
                                                                     : n.type;
        // A default argument of the concept that is invalid makes this false, as in clang, and is no error there.
        Errors quiet(u);
        Cx own = c;
        own.errors = &quiet;
        value = u.init.checkTypeConstraint(own, *r.constraint, type) && !quiet.has_failed;
      }
    }
    value &= !attempt.cx.failed();
  }
  if (cx.failed())
    return Bad;
  return u.nodes.constant(outer, value, u.types.get(TypeKind::Bool), loc);
}

//===----------------------------------------------------------------------===//
// Which constraint is stronger
//===----------------------------------------------------------------------===//

namespace {
// [temp.constr.normal]
struct NormalForm {
  enum Kind : uint8_t { Atom, And, Or } kind = And;
  // Atom: its number.
  uint32_t atom = 0;
  std::vector<NormalForm> parts = {};

  // Whether the constraint is true if exactly the `atoms` are.
  bool holds(const std::set<uint32_t> &atoms) const {
    auto part_holds = [&](const NormalForm &part) { return part.holds(atoms); };
    return kind == Atom  ? atoms.contains(atom)
           : kind == And ? std::all_of(parts.begin(), parts.end(), part_holds)
                         : std::any_of(parts.begin(), parts.end(), part_holds);
  }
};

// Makes the normal forms of constraints that are compared: equal atoms have one number.
class Normalizer {
  Unit &u;
  // An expression and the arguments that it names.
  struct Atom {
    const ExprTree *tree;
    ArgList args;
    bool operator==(const Atom &) const = default;
  };
  std::vector<Atom> atoms;

  NormalForm atom(const Cx &cx, const ExprTree &e) {
    Atom own{&e, mappedArgs(u, cx, e)};
    const auto it = std::find(atoms.begin(), atoms.end(), own);
    const uint32_t number = it - atoms.begin();
    if (it == atoms.end())
      atoms.push_back(std::move(own));
    return {NormalForm::Atom, number};
  }

  // `given`: all arguments, also the one that a type constraint does not write.
  bool ofConcept(const Cx &cx, Tmpl &t, std::span<const TemplateArg> given, NormalForm &out) {
    ArgList all;
    Cx own;
    if (!u.templates.complete(cx, t, given, all, t.loc) ||
        !u.templates.enter(cx, t, u.templates.bind(t.env, Templates::depthOf(t), all), own))
      return false;
    out = of(own, *t.tree->value);
    return true;
  }

public:
  explicit Normalizer(Unit &u) : u(u) {}

  NormalForm of(const Cx &cx, const ExprTree &e) {
    if (e.kind == ExprKind::Paren)
      return of(cx, *e.a());
    if (isConjunction(e) || isDisjunction(e)) {
      NormalForm form{isConjunction(e) ? NormalForm::And : NormalForm::Or};
      form.parts.push_back(of(cx, *e.a()));
      form.parts.push_back(of(cx, *e.b()));
      return form;
    }
    if (const NameTree *name = conceptIn(e)) {
      Errors quiet(u);
      Cx c = cx;
      c.errors = &quiet;
      ArgList args;
      NormalForm form;
      if (Tmpl *t = u.templates.conceptOf(c, *name, args); t && ofConcept(c, *t, args, form))
        return form;
    }
    return atom(cx, e);
  }

  // Of a list of parameters, which `own` has, and the clause behind it.
  void add(const Cx &cx, const Env &own, TemplateParamTrees params, const ExprTree *clause, NormalForm &out) {
    for (size_t i = 0; i != params.size(); ++i) {
      const NameTree *constraint = Templates::constraintOf(*params[i]);
      if (!constraint || i >= own.args.size())
        continue;
      Errors quiet(u);
      Cx c = cx;
      c.errors = &quiet;
      ArgList args;
      Tmpl *t = u.templates.conceptOf(c, *constraint, args);
      // "C auto N" is about the type of N, which has no name: that of a type parameter with this number.
      TemplateArg self = own.args[i];
      if (self.kind != TemplateArg::Type)
        self = TemplateArg::ofType(u.types.templateParam(own.depth, i, params[i]->is_pack, params[i]->name));
      args.insert(args.begin(), self);
      if (NormalForm form; t && ofConcept(c, *t, args, form))
        out.parts.push_back(std::move(form));
    }
    if (clause)
      out.parts.push_back(of(cx, *clause));
  }

  void add(Tmpl &t, NormalForm &out) {
    Errors quiet(u);
    Scratch scratch;
    if (Cx cx; t.tree && u.decls.typed(t) && u.templates.enterPattern(t, scratch.state, quiet, cx)) {
      cx.env = u.templates.inPattern(cx.env);
      const Env *own = cx.env;
      while (own->kind != Env::Args)
        own = own->outer;
      add(cx, *own, t.tree->params, t.tree->requires_clause, out);
    }
  }

  // What the template and the clause behind its function demand.
  NormalForm of(const Function &f) {
    NormalForm form;
    Tmpl *t = f.instance && f.instance->from ? &u.templates.templateOf(*f.instance->from) : nullptr;
    if (t)
      add(*t, form);
    if (const ExprTree *clause = Templates::clauseOf(f)) {
      Errors quiet(u);
      Scratch scratch;
      // In terms of the parameters of the template, not of the arguments.
      Cx cx = u.decls.contextOf(as<Fn>(t && t->function ? *t->function : f), scratch.state, quiet);
      cx.env = u.templates.inPattern(cx.env);
      form.parts.push_back(of(cx, *clause));
    }
    return form;
  }
};
} // namespace

// [temp.constr.order]: whether `b` is true in each case in which `rest` and `atoms` are.
static bool subsumes(std::vector<const NormalForm *> rest, std::set<uint32_t> atoms, const NormalForm &b) {
  std::vector<const NormalForm *> choices;
  while (!rest.empty()) {
    const NormalForm &form = *rest.back();
    rest.pop_back();
    if (form.kind == NormalForm::Or) {
      choices.push_back(&form);
      continue;
    }
    if (form.kind == NormalForm::Atom)
      atoms.insert(form.atom);
    for (const NormalForm &part : form.parts)
      rest.push_back(&part);
  }
  // More atoms never make it false. A choice that is true already says nothing new.
  if (b.holds(atoms))
    return true;
  std::erase_if(choices, [&](const NormalForm *form) { return form->holds(atoms); });
  if (choices.empty())
    return false;
  const NormalForm &choice = *choices.back();
  return std::all_of(choice.parts.begin(), choice.parts.end(), [&](const NormalForm &part) {
    choices.back() = &part;
    return subsumes(choices, atoms, b);
  });
}

static int compareForms(const NormalForm &a, const NormalForm &b) {
  const bool a_has_b = subsumes({&a}, {}, b), b_has_a = subsumes({&b}, {}, a);
  return a_has_b == b_has_a ? 0 : a_has_b ? 1 : -1;
}

int Deductions::compareTemplateConstraints(Tmpl &a, Tmpl &b) {
  if (!a.has_requires_clause && !a.has_constraint && !b.has_requires_clause && !b.has_constraint)
    return 0;
  Normalizer normalizer(u);
  NormalForm x, y;
  normalizer.add(a, x), normalizer.add(b, y);
  return compareForms(x, y);
}

int Deductions::compareConstraints(const Function &a, const Function &b, Template *class_a, Template *class_b) {
  auto declared = [](const Function &x) -> const Function & {
    const Fn *const primary = as<Fn>(x).primary();
    return primary ? *primary : x;
  };
  const Function &f = declared(a), &g = declared(b);
  auto has_constraints = [](const Template *t) { return t && (t->has_constraint || t->has_requires_clause); };
  auto is_constrained = [&](const Function &x, const Template *of) {
    return Templates::clauseOf(x) || has_constraints(x.instance ? x.instance->from : nullptr) || has_constraints(of);
  };
  if (!is_constrained(f, class_a) && !is_constrained(g, class_b))
    return 0;
  Normalizer normalizer(u);
  NormalForm x = normalizer.of(f), y = normalizer.of(g);
  if (class_a)
    normalizer.add(as<Tmpl>(*class_a), x);
  if (class_b)
    normalizer.add(as<Tmpl>(*class_b), y);
  return compareForms(x, y);
}

bool Deductions::isAtLeastAsConstrained(const TemplateParamTree &parameter, const Env *own, Tmpl &given) {
  Normalizer normalizer(u);
  NormalForm have, wanted;
  Errors quiet(u);
  Cx cx;
  cx.env = own, cx.errors = &quiet, cx.base = &u.tokens[parameter.base];
  normalizer.add(cx, *own, parameter.params, parameter.requires_clause, have);
  normalizer.add(given, wanted);
  return subsumes({&have}, {}, wanted);
}

//===----------------------------------------------------------------------===//
// Declarations of the same thing
//===----------------------------------------------------------------------===//

// Equal expressions have the same encoding, whatever the names of the parameters are.
bool Templates::isSameConstraint(const Cx &a_cx, const ExprTree *a, const Cx &b_cx, const ExprTree *b) {
  return a == b || (a && b && u.encoding.of(a_cx, *a) == u.encoding.of(b_cx, *b));
}

bool Templates::isEquivalentParam(const TemplateParam &a, const TemplateParam &b) {
  return a.kind == b.kind && a.is_pack == b.is_pack &&
         (a.kind != TemplateParam::Value || a.type->canonical == b.type->canonical) &&
         (a.kind != TemplateParam::Template || std::ranges::equal(a.params, b.params, isEquivalentParam));
}

bool Templates::isSameParam(const TemplateParam &a, const TemplateParam &b) {
  return a.concept_decl == b.concept_decl && isEquivalentParam(a, b) &&
         (a.kind != TemplateParam::Template || std::ranges::equal(a.params, b.params, isSameParam));
}

// Whether C<T, a...> and C<T, b...> are the same. A number gets the type of the parameter: C<T, 4>, C<T, sizeof(int)>.
static bool isSameArgs(Unit &u, Tmpl &t, const ArgList &a, const ArgList &b) {
  if (a.size() != b.size() || !u.decls.typed(t))
    return false;
  for (size_t i = 0; i != a.size(); ++i) {
    const QualType type = t.params[std::min(i + 1, t.params.size() - 1)].type;
    if (!(a[i] == b[i]) && (a[i].kind != TemplateArg::Integer || b[i].kind != TemplateArg::Integer ||
                            a[i].value != b[i].value || !type || u.init.containsAuto(type)))
      return false;
  }
  return true;
}

bool Templates::isSameParams(Tmpl &a, Tmpl &b) {
  if (!u.decls.typed(a) || !u.decls.typed(b) || !std::ranges::equal(a.params, b.params, isSameParam))
    return false;
  if (!a.tree || !b.tree)
    return a.tree == b.tree;
  Errors quiet(u);
  Scratch scratch;
  Cx x, y;
  if (!enterPattern(a, scratch.state, quiet, x) || !enterPattern(b, scratch.state, quiet, y))
    return false;
  for (size_t i = 0; i != a.params.size(); ++i) {
    const NameTree *p = constraintOf(*a.tree->params[i]), *q = constraintOf(*b.tree->params[i]);
    if (!p != !q)
      return false;
    // C auto and D auto are the same type.
    ArgList p_args, q_args;
    if (!p)
      continue;
    Tmpl *const t = conceptOf(x, *p, p_args);
    if (t != conceptOf(y, *q, q_args) || quiet.has_failed || !isSameArgs(u, *t, p_args, q_args))
      return false;
  }
  return isSameConstraint(x, a.tree->requires_clause, y, b.tree->requires_clause);
}

// Whether the tokens are the same except for scopes, empty lists and the names of parameters: another name for the same
// thing can have another encoding. `param_of`: the number of the parameter that a name stands for, or 0. `own`: the
// class around them, which can have its arguments.
template <class Tree, class F>
static bool looksSame(const Unit &u, const Tree &a, const Extent &x, const Tree &b, const Extent &y, F param_of,
                      const Identifier *own = nullptr) {
  auto is_pair = [](const Token *p, Tok open, Tok close) {
    return (p->is(open) && p[1].is(close)) || (p->is(close) && p[-1].is(open));
  };
  // Behind A::, or `p`.
  auto after_scope = [&](const Token *p, const Token *end) {
    const Token *q = p + 1;
    if (q->is(Tok::Less) && p->ident == own)
      for (int depth = 0; q < end; ++q)
        if (depth += q->is(Tok::Less) - q->is(Tok::Greater) - 2 * q->is(Tok::GreaterGreater); depth <= 0) {
          ++q;
          break;
        }
    return q->is(Tok::ColonColon) ? q + 1 : p;
  };
  // The next token, null at the end. `param`: the number of the parameter that it names.
  auto next = [&](const Tree &t, const Token *&p, const Token *end, size_t &param) -> const Token * {
    while (p <= end) {
      const bool is_name = p->is(Tok::Identifier);
      param = is_name ? param_of(t, p->ident) : 0;
      const Token *const behind = is_name && !param ? after_scope(p, end) : p;
      if (behind == p && !p->is(Tok::ColonColon) && !is_pair(p, Tok::Less, Tok::Greater) &&
          !is_pair(p, Tok::LParen, Tok::RParen))
        return p++;
      p = behind == p ? p + 1 : behind;
    }
    return nullptr;
  };
  const Token *p = &u.tokens[a.base + x.first], *q = &u.tokens[b.base + y.first];
  const Token *const p_end = &u.tokens[a.base + x.last], *const q_end = &u.tokens[b.base + y.last];
  for (;;) {
    size_t i = 0, j = 0;
    const Token *const v = next(a, p, p_end, i), *const w = next(b, q, q_end, j);
    if (!v || !w)
      return v == w;
    const bool has_text = v->is(Tok::Number) || v->is(Tok::Char) || v->is(Tok::String);
    if (v->kind != w->kind || i != j || (has_text && textOf(*v) != textOf(*w)) ||
        (v->is(Tok::Identifier) && !i && v->ident != w->ident))
      return false;
  }
}

static bool looksSame(const Unit &u, const TemplateTree &a, const Extent &x, const TemplateTree &b, const Extent &y) {
  return looksSame(u, a, x, b, y, [](const TemplateTree &t, const Identifier *name) -> size_t {
    const auto it = std::ranges::find(t.params, name, &TemplateParamTree::name);
    return it == t.params.end() ? 0 : it - t.params.begin() + 1;
  });
}

static bool looksSame(const Unit &u, const FunctionTree &a, const Extent &x, const FunctionTree &b, const Extent &y) {
  const auto param_of = [](const FunctionTree &t, const Identifier *name) -> size_t {
    for (const Scope *s = t.params_scope; s; s = s->parent)
      if (const Symbol *const o = s->findKnown(name))
        return s->kind == Scope::Params ? o->slot + 1 : s->kind == Scope::TemplateParams ? o->depth << 16 | o->slot : 0;
    return 0;
  };
  return looksSame(u, a, x, b, y, param_of, a.owner ? a.owner->name : nullptr);
}

bool Templates::isSameNoexcept(const Cx &a_cx, const FunctionTree &a, const Cx &b_cx, const FunctionTree &b) {
  const ExprTree *const x = a.type->function->noexcept_value, *const y = b.type->function->noexcept_value;
  return isSameConstraint(a_cx, x, b_cx, y) || looksSame(u, a, x->extent, b, y->extent);
}

// Whether two friends of one class have the same requires-clauses as they are written. In an instance, different ones
// can be the same after substitution: C<T> and C<typename Id<T>::type>.
bool Templates::haveSameClauses(const Unit &u, const FunctionTree &a, const FunctionTree &b) {
  const ExprTree *const x = a.type->function->requires_clause, *const y = b.type->function->requires_clause;
  return !x == !y && (!x || looksSame(u, a, x->extent, b, y->extent));
}

static std::string kindOf(const TemplateParamTree &p) {
  return p.param_kind == SymbolKind::TypeParam    ? "template type parameter"
         : p.param_kind == SymbolKind::ValueParam ? "non-type template parameter"
                                                  : "template template parameter";
}

// The lists of template parameters that the constraints of a function name.
DepthMask Templates::maskOfConstraints(const TemplateTree *tt, const FunctionTree &f) {
  const ExprTree *const clause = f.type->function->requires_clause;
  DepthMask mask = clause ? clause->mask : 0;
  if (tt) {
    mask |= tt->requires_clause ? tt->requires_clause->mask : 0;
    for (const TemplateParamTree *p : tt->params)
      mask |= p->constraint ? p->constraint->mask : 0;
  }
  return mask;
}

std::string Templates::differenceOf(TemplateParamTrees old, TemplateParamTrees later, const Token *&at, bool is_inner) {
  const std::string where = is_inner ? " in template template parameter redeclaration" : " in template redeclaration";
  if (old.size() != later.size())
    return (later.size() > old.size() ? "too many" : "too few") + std::string(" template parameters") + where;
  std::string message;
  for (size_t i = 0; i != later.size() && message.empty(); ++i) {
    const TemplateParamTree &a = *old[i], &b = *later[i];
    const Token *const base = &u.tokens[b.base];
    at = base + b.extent.at;
    if (a.param_kind != b.param_kind)
      return "template parameter has a different kind" + where;
    if (a.is_pack != b.is_pack)
      return kindOf(b) + (b.is_pack ? " pack" : "") + " conflicts with previous " + kindOf(a) +
             (a.is_pack ? " pack" : "");
    if (a.param_kind == SymbolKind::TemplateParam)
      at = base + b.extent.first, message = differenceOf(a.params, b.params, at, /*is_inner=*/true);
  }
  return message;
}

bool Templates::checkMember(Tmpl &t) {
  if (!typed(t))
    return false;
  // An error in one is reported for the template, not again for its instances.
  if (!u.hasErrors())
    addPartials(t);
  const DeclTree *const pattern = t.tree->pattern;
  const TypeTree *const type = !pattern                                  ? nullptr
                               : pattern->kind == DeclTreeKind::Typedef  ? as<TypedefTree>(pattern)->type
                               : pattern->kind == DeclTreeKind::Variable ? as<VariableTree>(pattern)->type
                                                                         : nullptr;
  Cx cx, own;
  cx.errors = &u.loud, cx.instance_depth = depthIn(t.scope);
  return !type || (enter(cx, t, t.own, own) && u.type_trees.of(own, *type));
}

bool Templates::hasConstraints(const TemplateTree &t) {
  return t.requires_clause ||
         std::ranges::any_of(t.params, [](const TemplateParamTree *p) { return constraintOf(*p); });
}

std::string Templates::differenceOf(Symbol &s, TemplateTree &later, const Token *&at, const Env *env) {
  Cx cx, x, y;
  Errors quiet(u);
  cx.errors = &quiet, cx.base = &u.tokens[later.base];
  const auto *known = as<Tmpl>(u.lookup.entityOf(cx, s));
  // Without a message, as one could be about the access to a type of which the template is a friend.
  auto read = [&](TemplateTree &tree, Cx &own) -> Tmpl * {
    Tmpl &t = templateFor(cx, tree, &tree == &later && env ? env : known->env, known->scope);
    Env *const env = const_cast<Env *>(open(t.env, tree.depth));
    std::vector<TemplateParam> params;
    if (!enter(cx, t, env, own) || !addParams(own, tree.params, *env, tree.depth, 0, params))
      return nullptr;
    t.own = env, t.params = u.arena.copy(std::span<const TemplateParam>(params)), t.typed = State::Known;
    return &t;
  };
  Tmpl *const a = known ? read(*as<TemplateTree>(s.tree), x) : nullptr, *const second = a ? read(later, y) : nullptr;
  if (!second)
    return {};
  Tmpl &b = *second;
  const std::string name = "'" + std::string(s.name->name) + "'";
  if (later.value)
    return isSameParams(*a, b) && (isSameConstraint(x, a->tree->value, y, later.value) ||
                                   looksSame(u, *a->tree, a->tree->value->extent, later, later.value->extent))
               ? std::string()
               : "redefinition of concept " + name + " with different template parameters or requirements";
  for (size_t i = 0; i != std::min(a->params.size(), b.params.size()); ++i) {
    const TemplateParam &p = a->params[i], &q = b.params[i];
    const TemplateParamTree &tree = *later.params[i];
    if (p.kind == TemplateParam::Value && p.type->canonical != q.type->canonical) {
      at = &u.tokens[tree.base + tree.extent.at];
      return "template non-type parameter has a different type '" + u.print(q.type) + "' in template redeclaration";
    }
    const NameTree *c = constraintOf(*a->tree->params[i]), *d = constraintOf(tree);
    ArgList c_args, d_args;
    if (!c != !d || p.concept_decl != q.concept_decl ||
        (c && argsOf(x, c->args(), c_args) && argsOf(y, d->args(), d_args) &&
         !isSameArgs(u, *as<Tmpl>(const_cast<Decl *>(p.concept_decl)), c_args, d_args) &&
         !looksSame(u, *a->tree, c->extent, later, d->extent))) {
      at = &u.tokens[tree.base + (d ? d->extent.first : tree.extent.first)];
      return "type constraint differs in template redeclaration";
    }
  }
  if (const ExprTree *c = a->tree->requires_clause, *d = later.requires_clause;
      !isSameConstraint(x, c, y, d) && !(c && d && looksSame(u, *a->tree, c->extent, later, d->extent))) {
    at = &u.tokens[later.base + (later.requires_clause ? later.requires_clause->extent.first : later.extent.first)];
    return "requires clause differs in template redeclaration";
  }
  if (later.pattern->kind == DeclTreeKind::Typedef) {
    const TypeTree &c = *as<TypedefTree>(a->tree->pattern)->type, &d = *as<TypedefTree>(later.pattern)->type;
    // template <int N> using F = int; template <int N> using F = F<N>; where F<N> is an alias for int.
    const QualType old = targetOfAlias(u.type_trees.of(x, c)), type = targetOfAlias(u.type_trees.of(y, d));
    if (old && type && old->canonical != type->canonical && !looksSame(u, *a->tree, c.extent, later, d.extent))
      return "type alias template redefinition with different types ('" + u.print(type) + "' vs '" + u.print(old) +
             "')";
  }
  return {};
}
} // namespace lamvil::front
