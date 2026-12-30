//===- ClassDeduction.cpp - Arguments of class templates; tuples ----------===//
#include "Front/Deduction.h"

namespace lamvil::front {
//===----------------------------------------------------------------------===//
// Structured bindings of tuples
//===----------------------------------------------------------------------===//

std::optional<int64_t> Deductions::tupleSize(const Cx &cx, QualType type, SourceLoc loc) {
  Decl *size = targetOf(u.lookup.inStd("tuple_size")), *element = targetOf(u.lookup.inStd("tuple_element"));
  if (!size || !element || size->kind != DeclKind::Template || !type->isRecord() ||
      static_cast<Tmpl *>(size)->template_kind != Template::Class)
    return -1;
  const TemplateArg own = TemplateArg::ofType(type);
  const QualType holder = u.templates.typeOf(cx, static_cast<Tmpl &>(*size), {&own, 1}, loc);
  if (!holder)
    return {};
  auto &r = static_cast<Class &>(*holder->record);
  Lookup::Found found;
  if (!u.decls.complete(r) || !u.lookup.findMembers(cx, r, u.lookup.special("value"), found, loc) || found.empty())
    return cx.failed() ? std::nullopt : std::optional<int64_t>(-1);
  Scratch scratch;
  Cx inner = cx.unevaluated();
  inner.state = &scratch.state;
  Decl *value = targetOf(found[0]);
  if (value->kind == DeclKind::EnumConstant)
    return static_cast<const EnumConstant *>(value)->value;
  __int128 count = 0;
  if (value->kind != DeclKind::Variable ||
      !u.constants.constantInteger(inner, u.operators.nameVariable(inner, static_cast<Var &>(*value), loc), count))
    return cx.fail(loc, "std::tuple_size<" + u.print(type) + ">::value is not a constant expression"), std::nullopt;
  return int64_t(count);
}

NodeId Deductions::tupleElement(const Cx &cx, const Var &object, uint64_t index, QualType &element, SourceLoc loc) {
  const QualType type = (object.type->isReference() ? object.type.element() : object.type);
  const TemplateArg args[] = {TemplateArg::ofInteger(u.types.sizeType(), index), TemplateArg::ofType(type)};
  Decl *const element_template = targetOf(u.lookup.inStd("tuple_element"));
  const QualType holder = u.templates.typeOf(cx, u.templates.templateOf(*element_template), args, loc);
  if (!holder || !holder->isRecord() || !u.nodes.requireComplete(cx, holder, loc))
    return Bad;
  Lookup::Found types;
  if (!u.lookup.findMembers(cx, static_cast<Class &>(*holder->record), u.lookup.special("type"), types, loc))
    return Bad;
  element = types.empty() ? QualType() : u.type_trees.ofDecl(cx, targetOf(types[0]));
  if (!element)
    return cx.failed() ? Bad : cx.fail(loc, "std::tuple_element has no type");
  NodeId e = u.operators.nameVariable(cx, object, loc);
  if (e != Bad && !object.type->isLValueReference())
    e = u.init.toXValue(cx, e, loc);
  if (e == Bad)
    return Bad;
  // A member function template get<I>() goes first.
  const Identifier *get = u.lookup.special("get");
  Lookup::Found found;
  if (!u.lookup.findMembers(cx, static_cast<Class &>(*type->record), get, found, loc))
    return Bad;
  const bool is_member = std::any_of(found.begin(), found.end(), [&](Decl *d) {
    auto *t = static_cast<Tmpl *>(targetOf(d));
    return t->kind == DeclKind::Template && t->template_kind == Template::Function && u.decls.typed(*t) &&
           !t->params.empty() && t->params[0].kind == TemplateParam::Value;
  });
  if (!is_member) {
    found.clear();
    u.lookup.byArguments(cx, get, {&e, 1}, found);
  }
  const NodeId self = is_member ? e : NodeId::None;
  const std::span<const NodeId> operands(&e, is_member ? 0 : 1);
  SmallVector<Decl *> overloads;
  u.overloading.collectOverloads(found, overloads);
  Function *f = u.overloading.resolve(cx, overloads, self, operands, {args, 1}, false, "get", loc);
  return f ? u.operators.buildCall(cx, *f, self, operands, loc) : Bad;
}

//===----------------------------------------------------------------------===//
// Guides
//===----------------------------------------------------------------------===//

namespace {
struct GuideParam {
  QualType type;
  Identifier *name;
};
using GuideParams = std::vector<GuideParam>;
} // namespace

// [over.match.class.deduct]: a function with these parameters.
static Fn *functionWith(Unit &u, const GuideParams &params, size_t num_required, SourceLoc loc) {
  std::vector<QualType> types;
  std::vector<Variable *> variables;
  for (const auto &[type, name] : params) {
    auto *v = u.create<Var>(DeclKind::Variable, loc, name, type);
    v->is_parameter = v->is_local = true;
    v->typed = v->initialized = State::Known;
    variables.push_back(v), types.push_back(type);
  }
  Fn *f = u.create<Fn>(DeclKind::Function, loc, u.lookup.special("{guide}"),
                       u.types.function(u.types.voidType(), types, true, false));
  f->params = u.arena.copy(std::span<Variable *const>(variables));
  f->num_required = num_required;
  f->typed = State::Known;
  return f;
}

static void addGuide(Unit &u, Tmpl &t, std::span<const TemplateParam> params, Fn &f, bool is_aggregate) {
  Tmpl *guide = u.create<Tmpl>(DeclKind::Template, f.loc, f.name, {});
  guide->template_kind = Template::Function;
  guide->params = u.arena.copy(params);
  guide->scope = t.scope, guide->env = t.env, guide->own = t.own;
  guide->typed = State::Known;
  guide->is_implicit_guide = true, guide->is_aggregate_guide = is_aggregate;
  guide->function = &f;
  guide->next = t.guides;
  t.guides = guide;
}

// The parameters of the guide of an aggregate: its bases and members. False if it is none.
static bool addParts(Unit &u, const Cx &outer, const Tmpl &t, Class &c, GuideParams &params) {
  Cx cx;
  if (!u.templates.enter(outer, t, c.inner, cx))
    return false;
  auto add_one = [&](const TypeTree &tree, Identifier *name, bool is_expansion) {
    QualType type = u.type_trees.of(cx, tree);
    if (type && type->isArray())
      type = u.types.referenceTo(type, true);
    if (type)
      params.push_back({is_expansion ? u.types.packExpansion(type) : type, name});
    return bool(type);
  };
  for (const BaseTree &b : c.tree->bases)
    if (b.is_virtual || b.access != Access::Public || !add_one(*b.type, nullptr, b.is_expansion))
      return false;
  for (const DeclTree *m : c.tree->members) {
    if (m->kind == DeclTreeKind::Function && as<FunctionTree>(m)->specifiers->is_virtual)
      return false;
    if (m->kind != DeclTreeKind::Field || (!m->name && as<VariableTree>(m)->bit_width))
      continue;
    if (m->access != Access::Public || !add_one(*as<VariableTree>(m)->type, m->name, false))
      return false;
  }
  return !params.empty();
}

// What an alias template stands for, in terms of its parameters; for a class template its own type. Null if that is no
// class made from a template.
static QualType patternOf(Unit &u, const Cx &cx, Tmpl &t, SourceLoc loc) {
  if (!u.decls.typed(t) || !t.own)
    return {};
  const std::vector<TemplateArg> own = u.templates.ownArgs(t);
  if (t.template_kind == Template::Class)
    return u.types.templateId(&t, own);
  QualType type = t.template_kind == Template::Alias && !t.builtin ? u.templates.typeOf(cx, t, own, loc) : QualType();
  // The class does not depend on the parameters.
  if (type && type->kind == TypeKind::TemplateId && type->decl == &t) {
    Cx inner;
    if (!u.templates.enter(cx, t, u.templates.bind(t.env, Templates::depthOf(t), own), inner))
      return {};
    type = u.type_trees.of(inner, *as<TypedefTree>(t.tree->pattern)->type);
  }
  if (type && type->isRecord() && type->record->instance && type->record->instance->from)
    return u.types.templateId(type->record->instance->from, type->record->instance->args);
  return type && type->kind == TypeKind::TemplateId &&
                 static_cast<const Template *>(type->decl)->template_kind == Template::Class
             ? type
             : QualType();
}

// Makes a guide of each constructor. The parameters of the guides are those of `t`, a class or an alias of one.
void Deductions::addGuides(const Cx &cx, Tmpl &t) {
  const QualType type = patternOf(u, cx, t, t.loc);
  if (!type)
    return;
  Tmpl &of = u.templates.templateOf(*type->decl);
  if (of.tree)
    u.readDefinitions(of.tree);
  // Those of the program, which can come later than the first use.
  if (of.tree && &of == &t)
    for (TemplateTree *tree : of.tree->guides) {
      bool is_known = false;
      for (const Template *g = t.guides; g; g = static_cast<const Template *>(g->next))
        is_known |= static_cast<const Tmpl *>(g)->tree == tree;
      if (is_known)
        continue;
      Cx own;
      own.errors = &u.loud, own.base = &u.tokens[tree->base];
      Tmpl &guide = u.templates.templateFor(own, *tree, of.env, of.scope);
      if (!u.decls.typed(guide) || !guide.function)
        continue;
      guide.next = t.guides;
      t.guides = &guide;
    }
  if (t.has_constructor_guides || !u.decls.typed(of) || !u.templates.definitionOf(of))
    return;
  t.has_constructor_guides = true;
  Class &c = &of == &t
                 ? u.templates.openClass(t)
                 : u.templates.patternClass(of, u.templates.bind(of.env, Templates::depthOf(of), type->args), type);
  bool has_constructor = false;
  for (DeclTree *m : c.tree->members) {
    const DeclTree *pattern = m->kind == DeclTreeKind::Template ? as<TemplateTree>(m)->pattern : m;
    if (!pattern || pattern->kind != DeclTreeKind::Function || !m->symbol ||
        as<FunctionTree>(pattern)->function_kind != FunctionKind::Constructor)
      continue;
    has_constructor = true;
    Decl *d = u.lookup.memberAt(c, *m->symbol);
    std::vector<TemplateParam> params(t.params.begin(), t.params.end());
    Errors quiet(u);
    Cx own = cx;
    own.errors = &quiet;
    Fn *f = nullptr;
    if (d && d->kind == DeclKind::Template)
      f = u.templates.flatFunction(own, static_cast<Tmpl &>(*d), params);
    else if (d && d->kind == DeclKind::Function && u.decls.typed(static_cast<Fn &>(*d)))
      f = static_cast<Fn *>(d);
    if (f)
      addGuide(u, t, params, *f, false);
  }
  GuideParams parts;
  if (!has_constructor && u.since(LangOptions::CXX20) && addParts(u, cx, of, c, parts)) {
    const bool has_plain = std::any_of(parts.begin(), parts.end(),
                                       [](const GuideParam &p) { return p.type->kind != TypeKind::PackExpansion; });
    addGuide(u, t, t.params, *functionWith(u, parts, has_plain, t.loc), true);
  }
}

// [over.match.class.deduct]: the parameters of the guide of an aggregate for a list. A member whose braces are left out
// has one for each element, and a string is taken as an array.
static void elideBraces(Unit &u, const Cx &cx, GuideParams &params, std::span<const NodeId> values) {
  GuideParams result;
  auto add = [&](auto &self, QualType type, Identifier *name) -> void {
    const size_t i = result.size();
    const QualType part = type->kind == TypeKind::RValueReference && type.element()->isArray() ? type.element() : type;
    if (i >= values.size() || cx.node(values[i]).is(NodeKind::BracedList)) {
      // It stays as it is.
    } else if (part->isArray()) {
      if (cx.node(values[i]).is(NodeKind::String) && !part.element()->isArray()) {
        type = u.types.referenceTo(u.types.qualified(part, QualType::Const), false);
      } else if (part->args.empty() && !part->is_unbounded) {
        for (uint64_t n = 0; n != part->count && result.size() < values.size(); ++n)
          self(self, part.element(), name);
        return;
      }
    } else if (!type->is_dependent && type->isRecord() && u.decls.complete(static_cast<Class &>(*type->record)) &&
               type->record->is_aggregate && !u.overloading.conversionTo(cx, values[i], type)) {
      for (const BaseClass &b : type->record->bases)
        self(self, b.record->type, name);
      for (const Field *f : type->record->fields)
        if (f->name && result.size() < values.size())
          self(self, f->type, name);
      return;
    }
    result.push_back({type, name});
  };
  for (const GuideParam &p : params)
    add(add, p.type, p.name);
  params = std::move(result);
}

// The guide of an aggregate for these values, or null if the names are not all in order.
static Tmpl *guideFor(Unit &u, const Cx &cx, Tmpl &guide, std::span<const NodeId> values, bool is_list,
                      std::span<Identifier *const> designated) {
  GuideParams params;
  size_t num_required = guide.function->num_required, next = 0;
  for (const Variable *p : guide.function->params)
    // For E{.a = x} only the members that are named have a parameter.
    if (designated.empty() || (next != designated.size() && p->name == designated[next]))
      params.push_back({p->type, p->name}), ++next;
  if (!designated.empty()) {
    if (next != designated.size())
      return nullptr;
    num_required = params.size();
  }
  // A pack of base classes that has no initializers is no parameter.
  if (params.size() > 1 && values.size() < params.size() && params.back().type->kind == TypeKind::PackExpansion)
    params.pop_back();
  if (is_list && designated.empty())
    elideBraces(u, cx, params, values);
  Tmpl *own = u.create<Tmpl>(DeclKind::Template, guide.loc, guide.name, {});
  static_cast<Template &>(*own) = guide;
  own->env = guide.env, own->own = guide.own, own->typed = State::Known;
  own->function = functionWith(u, params, std::min(num_required, params.size()), guide.loc);
  return own;
}

// The values of an aggregate, for the comparison with other guides.
static Fn *aggregateFunction(Unit &u, const Cx &cx, const Tmpl &guide, Class &r, std::span<const NodeId> values) {
  if (!r.is_aggregate)
    return nullptr;
  // Those of a designated list are all named.
  auto has_param = [&](const Identifier *name) {
    return std::any_of(guide.function->params.begin(), guide.function->params.end(),
                       [&](const Variable *p) { return p->name == name; });
  };
  GuideParams params;
  for (const BaseClass &b : r.bases)
    if (has_param(nullptr))
      params.push_back({b.record->type, nullptr});
  for (const Field *f : r.fields)
    if ((f->name || !f->is_bit_field) && has_param(f->name))
      params.push_back({f->type->isArray() ? u.types.referenceTo(f->type, true) : f->type, f->name});
  elideBraces(u, cx, params, values);
  Fn *f = functionWith(u, params, 0, guide.loc);
  f->function_kind = FunctionKind::Constructor, f->parent = &r;
  return f;
}

//===----------------------------------------------------------------------===//
// The choice
//===----------------------------------------------------------------------===//

// Whether `t`, a class template or an alias that stands for `pattern`, gives the class for some arguments.
static bool isInstanceOf(Unit &u, const Cx &cx, Tmpl &t, QualType pattern, QualType type, SourceLoc loc) {
  if (t.template_kind != Template::Alias)
    return true;
  const Instance *i = type->isRecord() ? type->record->instance : nullptr;
  Deducer d(u, cx, t.params);
  if (!i || i->from != pattern->decl || !d.matchList(pattern->args, i->args))
    return false;
  const QualType own = u.templates.typeOf(cx, t, d.found(0, t.params.size()), loc);
  return own && own->canonical == type->canonical;
}

// The class that a guide gives for the arguments; adds the function that would be called. `pattern`: what `t` stands
// for.
static QualType classOfGuide(Unit &u, const Cx &outer, Tmpl &t, QualType pattern, Tmpl &guide,
                             std::span<const NodeId> args, SmallVector<Candidate> &candidates, bool with_explicit,
                             SourceLoc loc) {
  Errors quiet(u);
  Cx cx = outer;
  cx.errors = &quiet;
  Fn *f = nullptr;
  QualType result;
  if (!guide.is_implicit_guide) {
    f = u.deduction.call(cx, guide, {}, NodeId::None, args);
    if (!f)
      return {};
    result = f->type.element();
    if (!isInstanceOf(u, cx, t, pattern, result, loc))
      return {};
  } else {
    Deducer d(u, cx, guide.params);
    d.num_class_params = t.params.size();
    if (!d.matchCall(*guide.function, args) || !u.deduction.fitsPlainParams(cx, *guide.function, args))
      return {};
    const std::vector<TemplateArg> all = d.found(0, t.params.size());
    for (size_t i = 0; i != all.size(); ++i)
      if (!d.isComplete(i) || (all[i].kind == TemplateArg::None && !u.templates.hasDefault(t, i)))
        return {};
    result = u.templates.typeOf(cx, t, all, loc);
    if (!result || !result->isRecord())
      return {};
    auto &r = static_cast<Class &>(*result->record);
    if (!r.instance || (guide.is_aggregate_guide && !u.decls.complete(r)))
      return {};
    r.is_named_in = true;
    if (guide.is_aggregate_guide) {
      f = aggregateFunction(u, cx, guide, r, args);
    } else {
      // The same constructor of that class. What is wrong in a class that is not chosen is no error, and a
      // specialization does not have it: a copy of the primary template is asked instead.
      Tmpl &of = u.templates.templateOf(*pattern->decl);
      Class &own = r.is_complete && r.instance->pattern == &of
                       ? r
                       : u.templates.patternClass(
                             of, u.templates.bind(of.env, Templates::depthOf(of), r.instance->args), result);
      if (&own != &r)
        own.made_by_guide = &r;
      Decl *member = u.lookup.memberAt(own, *static_cast<Fn *>(guide.function)->tree->symbol);
      if (member && member->kind == DeclKind::Function)
        f = static_cast<Fn *>(member);
      else if (member && member->kind == DeclKind::Template)
        f = u.deduction.call(cx, static_cast<Tmpl &>(*member), {}, NodeId::None, args);
    }
  }
  if (!f || !u.decls.typed(*f) || quiet.has_failed || (f->is_explicit && !with_explicit) ||
      !u.deduction.satisfiesConstraints(*f))
    return {};
  Candidate c;
  if (!u.overloading.makeCandidate(cx, *f, NodeId::None, args, c))
    return {};
  if (!guide.params.empty())
    c.guide = &guide;
  candidates.push_back(std::move(c));
  return result;
}

QualType Deductions::deduceClass(const Cx &cx, Tmpl &tmpl, std::span<const NodeId> args, bool is_list, InitKind kind,
                                 SourceLoc loc) {
  Tmpl &t = tmpl.target ? u.templates.templateOf(*tmpl.target) : tmpl;
  const std::string name(tmpl.name->name);
  const QualType pattern = patternOf(u, cx, t, loc);
  if (!pattern) {
    if (!cx.failed())
      cx.fail(loc, "'" + name + "' stands for no class whose template arguments can be deduced");
    return {};
  }
  Tmpl &of = u.templates.templateOf(*pattern->decl);
  addGuides(cx, t);
  if (&of != &t)
    addGuides(cx, of);
  const bool with_explicit = kind == InitKind::Direct || is_list;
  SmallVector<NodeId> items(args.begin(), args.end());
  if (is_list)
    items = u.init.listOf(cx, args[0]);
  std::vector<Identifier *> designated;
  for (NodeId &e : items)
    if (cx.node(e).is(NodeKind::Designator))
      designated.push_back(cx.node(e).name), e = cx.node(e).a;
  // A copy keeps the type, unless a guide of the program is for the class itself.
  if (items.size() == 1 && designated.empty() && cx.typeOf(items[0])->isRecord()) {
    const Record &r = *cx.typeOf(items[0])->record;
    if (r.instance && r.instance->from == &of && isInstanceOf(u, cx, t, pattern, r.type, loc)) {
      for (Template *g = of.guides; g; g = static_cast<Template *>(g->next)) {
        const std::span<const QualType> params = g->function->type->params;
        const QualType p = params.empty() ? QualType() : params[0]->isReference() ? params[0].element() : params[0];
        SmallVector<Candidate> found;
        if (!g->is_implicit_guide && p && p->kind == TypeKind::TemplateId && p->decl == &of)
          if (const QualType type =
                  classOfGuide(u, cx, t, pattern, static_cast<Tmpl &>(*g), items, found, with_explicit, loc))
            return type;
      }
      return r.type;
    }
  }
  if (is_list && !items.empty() && &of == targetOf(u.lookup.inStd("initializer_list"))) {
    // The guide for copies takes the list itself.
    Attempt attempt(cx);
    QualType element;
    const bool is_same = std::all_of(items.begin(), items.end(), [&](NodeId e) {
      const NodeId value = u.nodes.rvalue(attempt.cx, e);
      const QualType type = value == Bad ? QualType() : attempt.cx.typeOf(value).unqualified();
      element = element ? element : type;
      return type && type->canonical == element->canonical;
    });
    if (is_same)
      return u.templates.initializerListOf(cx, element, loc);
  }
  bool is_ambiguous = false;
  auto choose = [&](std::span<const NodeId> values, bool only_lists) -> QualType {
    SmallVector<Candidate> candidates;
    std::vector<QualType> results;
    std::vector<Tmpl *> guides;
    // First those of the program.
    for (Template *g = of.guides; g; g = static_cast<Template *>(g->next))
      if (!g->is_implicit_guide)
        guides.push_back(static_cast<Tmpl *>(g));
    for (Template *g = t.guides; g; g = static_cast<Template *>(g->next))
      if (g->is_implicit_guide)
        guides.push_back(static_cast<Tmpl *>(g));
    for (Tmpl *g : guides) {
      if (only_lists) {
        const std::span<const QualType> params = g->function->type->params;
        if (params.empty() || g->function->num_required > 1)
          continue;
        const QualType p = params[0]->isReference() ? params[0].element() : params[0];
        if (!u.init.isDependentInitializerList(p) && !u.init.initializerListElement(p))
          continue;
      }
      if (g->is_aggregate_guide && !(g = guideFor(u, cx, *g, values, is_list, designated)))
        continue;
      if (QualType type = classOfGuide(u, cx, t, pattern, *g, values, candidates, with_explicit, loc))
        results.push_back(type);
    }
    if (candidates.empty())
      return {};
    size_t best = 0;
    auto is_guide = [&](size_t i) { return !candidates[i].function->parent; };
    auto is_better = [&](size_t a, size_t b) {
      const int c = u.overloading.compareCandidates(candidates[a], candidates[b]);
      return c > 0 || (!c && is_guide(a) && !is_guide(b));
    };
    for (size_t i = 1; i != candidates.size(); ++i)
      if (is_better(i, best))
        best = i;
    for (size_t i = 0; i != candidates.size(); ++i)
      if (i != best && !is_better(best, i) && results[i]->canonical != results[best]->canonical) {
        is_ambiguous = true;
        cx.fail(loc, "ambiguous deduction for template arguments of '" + name + "'");
        return {};
      }
    if (kind != InitKind::Direct && candidates[best].function->is_explicit) {
      cx.fail(loc, "class template argument deduction for '" + name + "' selected an explicit " +
                       (is_guide(best) ? "deduction guide" : "constructor") + " for copy-list-initialization");
      return {};
    }
    return results[best];
  };
  QualType result;
  if (is_list && !items.empty() && designated.empty())
    result = choose(args.first(1), /*only_lists=*/true);
  if (!result && !cx.failed())
    result = choose(items, false);
  if (!result && !cx.failed() && items.empty()) {
    // All parameters may have default arguments.
    Attempt attempt(cx);
    result = u.templates.typeOf(attempt.cx, t, {}, loc);
    if (attempt.failed())
      result = {};
  }
  if (!result && !cx.failed() && items.size() == 1 && designated.empty() && cx.typeOf(items[0])->isRecord()) {
    // A copy of a base.
    auto visit = [&](auto &self, const Record &r) -> void {
      for (const BaseClass &b : r.bases)
        if (const Record &base = *b.record; base.instance && base.instance->from == &of)
          is_ambiguous |= result && result != base.type, result = base.type;
        else
          self(self, base);
    };
    if (auto &r = static_cast<Class &>(*cx.typeOf(items[0])->record); u.decls.complete(r))
      visit(visit, r);
    if (is_ambiguous)
      result = {};
  }
  if (!result && !cx.failed())
    cx.fail(loc, "no viable constructor or deduction guide for deduction of template arguments of '" + name + "'");
  return result;
}
} // namespace lamvil::front
