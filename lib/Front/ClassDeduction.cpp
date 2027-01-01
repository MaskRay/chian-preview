//===- ClassDeduction.cpp - Arguments of class templates; tuples ----------===//
#include "Front/Deduction.h"

namespace lamvil::front {
//===----------------------------------------------------------------------===//
// Structured bindings of tuples
//===----------------------------------------------------------------------===//

std::optional<int64_t> Deductions::tupleSize(const Cx &cx, QualType type, SourceLoc loc) {
  Decl *size = targetOf(u.lookup.inStd("tuple_size"));
  if (!size || size->kind != DeclKind::Template || !type->isRecord() ||
      as<Tmpl>(size)->template_kind != Template::Class)
    return -1;
  const TemplateArg own = TemplateArg::ofType(type);
  const QualType holder = u.templates.typeOf(cx, as<Tmpl>(*size), {&own, 1}, loc);
  if (!holder)
    return {};
  auto &r = as<Class>(*holder->record);
  Lookup::Found found;
  if (!u.decls.complete(r) || !u.lookup.findMembers(cx, r, u.lookup.special("value"), found, loc) || found.empty())
    return cx.failed() ? std::nullopt : std::optional<int64_t>(-1);
  Scratch scratch;
  Cx inner = cx.unevaluated();
  inner.state = &scratch.state;
  Decl *value = targetOf(found[0]);
  auto fail = [&](const std::string &what) {
    cx.fail(loc, "cannot bind this type; 'std::tuple_size<" + u.print(type) + ">::value' is not a valid " + what);
    return std::nullopt;
  };
  __int128 count = 0;
  if (value->kind == DeclKind::EnumConstant)
    count = as<EnumConstant>(value)->value;
  else if (value->kind != DeclKind::Variable ||
           !u.constants.constantInteger(inner, u.operators.nameVariable(inner, as<Var>(*value), loc), count))
    return fail("integral constant expression");
  if (count < 0 || count >= UINT32_MAX)
    return fail("size: " + std::to_string(int64_t(count)));
  return int64_t(count);
}

NodeId Deductions::tupleElement(const Cx &cx, const Var &object, uint64_t index, QualType &element, SourceLoc loc) {
  const QualType type = (object.type->isReference() ? object.type.element() : object.type);
  const TemplateArg args[] = {TemplateArg::ofInteger(u.types.sizeType(), index), TemplateArg::ofType(type)};
  NodeId e = u.operators.nameVariable(cx, object, loc);
  if (e != Bad && !object.type->isLValueReference())
    e = u.init.toXValue(cx, e, loc);
  if (e == Bad)
    return Bad;
  // A member function template get<I>() goes first.
  const Identifier *get = u.lookup.special("get");
  Lookup::Found found;
  if (!u.lookup.findMembers(cx, as<Class>(*type->record), get, found, loc))
    return Bad;
  const bool is_member = std::any_of(found.begin(), found.end(), [&](Decl *d) {
    d = targetOf(d);
    if (d->kind != DeclKind::Template)
      return false;
    auto &t = *as<Tmpl>(d);
    return t.template_kind == Template::Function && u.decls.typed(t) && !t.params.empty() &&
           t.params[0].kind == TemplateParam::Value;
  });
  if (!is_member) {
    found.clear();
    u.lookup.byArguments(cx, get, {&e, 1}, found);
  }
  const NodeId self = is_member ? e : NodeId::None;
  const std::span<const NodeId> operands(&e, is_member ? 0 : 1);
  SmallVector<Decl *> overloads;
  u.overloading.collectOverloads(found, overloads);
  if (std::ranges::none_of(overloads, [](Decl *d) { return targetOf(d)->kind == DeclKind::Template; }))
    return cx.fail(loc, "use of undeclared identifier 'get'");
  Function *f = u.overloading.resolve(cx, overloads, self, operands, {args, 1}, false, "get", loc);
  const NodeId call = f ? u.operators.buildCall(cx, *f, self, operands, loc) : Bad;
  if (call == Bad)
    return Bad;
  Decl *const element_template = targetOf(u.lookup.inStd("tuple_element"));
  if (!element_template || element_template->kind != DeclKind::Template)
    return cx.fail(loc, "cannot bind this type; there is no template 'std::tuple_element'");
  const QualType holder = u.templates.typeOf(cx, u.templates.templateOf(*element_template), args, loc);
  if (!holder || !holder->isRecord() || !u.nodes.requireComplete(cx, holder, loc))
    return Bad;
  Lookup::Found types;
  if (!u.lookup.findMembers(cx, as<Class>(*holder->record), u.lookup.special("type"), types, loc))
    return Bad;
  element = types.empty() ? QualType() : u.type_trees.ofDecl(cx, targetOf(types[0]));
  if (!element)
    return cx.failed() ? Bad
                       : cx.fail(loc, "cannot bind this type; 'std::tuple_element<" + std::to_string(index) + ", " +
                                          u.print(type) + ">::type' does not name a type");
  return call;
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

static Tmpl *createGuide(Unit &u, const Tmpl &t, std::span<const TemplateParam> params, Fn &f) {
  Tmpl *guide = u.create<Tmpl>(DeclKind::Template, f.loc, f.name, {});
  guide->template_kind = Template::Function;
  guide->params = u.arena.copy(params);
  guide->scope = t.scope, guide->env = t.env, guide->own = t.own;
  guide->typed = State::Known;
  guide->function = &f;
  return guide;
}

static void addGuide(Unit &u, Tmpl &t, std::span<const TemplateParam> params, Fn &f, bool is_aggregate) {
  Tmpl *guide = createGuide(u, t, params, f);
  guide->is_implicit_guide = true, guide->is_aggregate_guide = is_aggregate;
  guide->next_guide = t.guides;
  t.guides = guide;
}

// The parameters of the guide of an aggregate: its bases and members. False if it is none.
static bool addParts(Unit &u, const Cx &outer, const Tmpl &t, Class &c, GuideParams &params) {
  Cx cx;
  if (!u.templates.enter(outer, t, c.inner, cx))
    return false;
  auto add_one = [&](const TypeTree &tree, Identifier *name, bool is_expansion) {
    // In an instance, the bases of a pack are looked at with the class.
    if (is_expansion && !c.type->is_dependent)
      return true;
    QualType type = u.type_trees.of(cx, tree);
    if (type && type->isArray())
      type = u.types.referenceTo(type, true);
    // It has no members of such a type.
    if (type && type->isFunction())
      return false;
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
  return !params.empty() || !c.type->is_dependent;
}

// The constructors that `c` inherits have guides, too, if the base does not depend on the parameters.
static void addInheritedGuides(Unit &u, const Cx &outer, Tmpl &t, const Tmpl &of, const Class &c,
                               const NameTree &name) {
  Attempt attempt(outer);
  Cx cx;
  QualType base;
  if (!u.templates.enter(attempt.cx, of, c.inner, cx) || !u.lookup.scopeType(cx, name, base) || !base ||
      !base->isRecord() || base->is_dependent || !u.decls.complete(as<Class>(*base->record)))
    return;
  Lookup::Found found;
  u.lookup.constructorsOf(as<Class>(*base->record), found);
  for (Decl *d : found)
    if (d->kind == DeclKind::Function && u.decls.typed(as<Fn>(*d)) && as<Fn>(d)->special == SpecialMember::None)
      addGuide(u, t, t.params, as<Fn>(*d), false);
}

// What an alias template stands for, in terms of its parameters; for a class template its own type. Null if that is no
// class made from a template.
static QualType patternOf(Unit &u, const Cx &cx, Tmpl &t, SourceLoc loc) {
  if (!u.decls.typed(t) || !t.own)
    return {};
  const ArgList own = u.templates.ownArgs(t);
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
  return type && type->kind == TypeKind::TemplateId && as<Template>(type->decl)->template_kind == Template::Class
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
      for (const Template *g = t.guides; g; g = g->next_guide)
        is_known |= as<Tmpl>(g)->tree == tree;
      if (is_known)
        continue;
      Cx own;
      own.errors = &u.loud, own.base = &u.tokens[tree->base];
      Tmpl &guide = u.templates.templateFor(own, *tree, of.env, of.scope);
      if (!u.decls.typed(guide) || !guide.function)
        continue;
      guide.next_guide = t.guides;
      t.guides = &guide;
    }
  if (t.has_constructor_guides || !u.decls.typed(of))
    return;
  t.has_constructor_guides = u.templates.definitionOf(of);
  // Drop those that it had while it was only declared.
  for (Template **g = &t.guides; *g;)
    if ((*g)->is_implicit_guide)
      *g = (*g)->next_guide;
    else
      g = &(*g)->next_guide;
  // The copy deduction candidate, and one as from a constructor without parameters if there is no constructor.
  addGuide(u, t, t.params, *functionWith(u, {{type, nullptr}}, 1, t.loc), false);
  auto add_empty = [&] { addGuide(u, t, t.params, *functionWith(u, {}, 0, t.loc), false); };
  if (!t.has_constructor_guides)
    return add_empty();
  Class &c = &of == &t
                 ? u.templates.openClass(t)
                 : u.templates.patternClass(of, u.templates.bind(of.env, Templates::depthOf(of), type->args), type);
  // A constructor that makes no sense for the arguments in an alias gives no guide.
  if (&of != &t)
    c.made_by_guide = &c;
  bool has_constructor = false;
  for (DeclTree *m : c.tree->members) {
    if (m->kind == DeclTreeKind::Using && as<UsingTree>(m)->target->function_kind == FunctionKind::Constructor)
      addInheritedGuides(u, cx, t, of, c, *as<UsingTree>(m)->target);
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
      f = u.templates.flatFunction(own, as<Tmpl>(*d), params);
    else if (d && d->kind == DeclKind::Function && u.decls.typed(as<Fn>(*d)))
      f = as<Fn>(d);
    if (f)
      addGuide(u, t, params, *f, false);
  }
  if (!has_constructor)
    add_empty();
  GuideParams parts;
  if (!has_constructor && u.since(LangOptions::CXX20) && addParts(u, cx, of, c, parts)) {
    const bool has_plain = std::any_of(parts.begin(), parts.end(),
                                       [](const GuideParam &p) { return p.type->kind != TypeKind::PackExpansion; });
    addGuide(u, t, t.params, *functionWith(u, parts, has_plain, t.loc), true);
  }
}

// [over.match.class.deduct]: the parameters of the guide of an aggregate for a list. A member whose braces are left out
// has one for each element, and a string is taken as an array. `originals`: for an alias, the parameters of the guide
// of its class template, or empty. They decide, as in A<T, 3> an array of M elements still has a dependent bound.
static void elideBraces(Unit &u, const Cx &cx, GuideParams &params, std::span<const NodeId> values, bool is_list,
                        std::span<const GuideParam> originals = {}) {
  GuideParams result;
  // `is_element`: of an array whose braces are left out.
  auto add = [&](auto &self, QualType type, QualType original, Identifier *name, bool is_element) -> void {
    const size_t i = result.size();
    auto without_reference = [](QualType t) {
      return t->kind == TypeKind::RValueReference && t.element()->isArray() ? t.element() : t;
    };
    const QualType part = without_reference(type), form = without_reference(original);
    if (i >= values.size() || cx.node(values[i]).is(NodeKind::BracedList)) {
      // It stays as it is.
    } else if (part->isArray() && form->isArray()) {
      // A string stands for the whole array T a[2], also in braces. By [over.match.class.deduct]/1.5.3, it does for
      // T *a[2] and T a[2][3], too, but pointers and arrays cannot be characters: each string is an element there.
      const QualType element = form.element();
      const bool may_be_character = element->is_dependent && !element->isPointerLike() && !element->isMemberPointer() &&
                                    !element->isArray() && !is_element;
      if (u.overloading.isStringForArray(cx, form, values[i]) ||
          ((may_be_character || !is_list) && cx.node(values[i]).is(NodeKind::String))) {
        type = u.types.referenceTo(u.types.qualified(part, QualType::Const), false);
      } else if (is_list && form->args.empty() && !part->is_unbounded) {
        for (uint64_t n = 0; n != part->count && result.size() < values.size(); ++n)
          self(self, part.element(), form.element(), name, true);
        return;
      }
    } else if (is_list && !form->is_dependent && type->isRecord() && u.decls.complete(as<Class>(*type->record)) &&
               type->record->is_aggregate && !u.overloading.conversionTo(cx, values[i], type)) {
      for (const BaseClass &b : type->record->bases)
        self(self, b.record->type, b.record->type, name, false);
      for (const Field *f : type->record->fields)
        if (f->name && result.size() < values.size())
          self(self, f->type, f->type, name, false);
      return;
    }
    // The parameter for a member of type T is a pointer if the alias has an array for T.
    if (part->isArray() && !form->isArray())
      type = u.types.pointerTo(part.element());
    result.push_back({type, name});
  };
  for (size_t i = 0; i != params.size(); ++i)
    add(add, params[i].type, originals.empty() ? params[i].type : originals[i].type, params[i].name, false);
  params = std::move(result);
}

// The guide of an aggregate for these values, or null if the names are not all in order.
static Tmpl *guideFor(Unit &u, const Cx &cx, const Tmpl &of, Tmpl &guide, std::span<const NodeId> values, bool is_list,
                      std::span<Identifier *const> designated) {
  GuideParams params, originals;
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
  if (designated.empty()) {
    for (const Template *g = of.guides; g; g = g->next_guide)
      if (g != &guide && g->is_aggregate_guide && g->function->params.size() == guide.function->params.size())
        for (size_t i = 0; i != params.size(); ++i)
          originals.push_back({g->function->params[i]->type, nullptr});
    elideBraces(u, cx, params, values, is_list, originals);
  }
  Tmpl *own = u.create<Tmpl>(DeclKind::Template, guide.loc, guide.name, {});
  as<Template>(*own) = guide;
  own->env = guide.env, own->own = guide.own, own->typed = State::Known;
  own->function = functionWith(u, params, std::min(num_required, params.size()), guide.loc);
  return own;
}

// The values of an aggregate, for the comparison with other guides.
static Fn *aggregateFunction(Unit &u, const Cx &cx, const Tmpl &guide, Class &r, std::span<const NodeId> values,
                             bool is_list) {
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
  elideBraces(u, cx, params, values, is_list);
  Fn *f = functionWith(u, params, 0, guide.loc);
  f->function_kind = FunctionKind::Constructor, f->parent = &r;
  return f;
}

//===----------------------------------------------------------------------===//
// The choice
//===----------------------------------------------------------------------===//

static bool isCopyGuide(const Tmpl &t) {
  return t.is_implicit_guide && !t.is_aggregate_guide && !t.function->parent && !t.function->params.empty();
}

// Whether the class or a base of it is an instance of the template.
static bool hasInstance(Unit &u, Record &r, const Tmpl &t) {
  if (r.instance && r.instance->from == &t)
    return true;
  return u.decls.complete(as<Class>(r)) &&
         std::ranges::any_of(r.bases, [&](const BaseClass &b) { return hasInstance(u, *b.record, t); });
}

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

// Deduces from each argument that has a counterpart, also from those behind one that does not fit.
static void matchEach(Deducer &d, std::span<const TemplateArg> pattern, std::span<const TemplateArg> args) {
  auto is_single = [](const TemplateArg &a) { return a.kind != TemplateArg::Pack && !a.is_expansion; };
  size_t i = 0;
  for (; i != std::min(pattern.size(), args.size()) && is_single(pattern[i]) && is_single(args[i]); ++i)
    d.matchList(pattern.subspan(i, 1), args.subspan(i, 1));
  d.matchList(pattern.subspan(i), args.subspan(i));
}

// [over.match.class.deduct]/3: the function of a guide of the program for the alias `t` of `pattern`, whose arguments
// the parameters take: A(T) -> A<T> has the parameter const T for "template <class T> using L = A<const T>".
// `compared`: set with `result` to the guide of the alias, which the ordering of templates compares.
// False if the arguments do not tell those of the alias.
static bool callForAlias(Unit &u, const Cx &cx, Tmpl &t, QualType pattern, Tmpl &guide, std::span<const NodeId> args,
                         SourceLoc loc, Fn *&result, const Tmpl *&compared) {
  auto args_of_result = [](const Function &f) -> std::span<const TemplateArg> {
    const QualType made = f.type.element();
    return made->isRecord() && made->record->instance ? made->record->instance->args : made->args;
  };
  const std::span<const TemplateArg> made_args = args_of_result(*guide.function);
  Deducer given(u, cx, guide.params);
  given.is_ordering = true;
  // Stops at the first argument that does not fit, like clang and g++: B<long, T> does not give T for B<U, int>.
  given.matchList(made_args, pattern->args);
  // Of A<const T...>, the last element of a pack is an expansion again.
  std::span<const TemplateArg> last = pattern->args;
  while (!last.empty() && last.back().kind == TemplateArg::Pack)
    last = {last.back().pack, last.back().count};
  const bool has_expansion = !last.empty() && last.back().is_expansion;
  std::vector<bool> is_known;
  for (size_t i = 0; i != guide.params.size(); ++i) {
    std::vector<TemplateArg> &pack = given.slots[i].pack;
    is_known.push_back(guide.params[i].is_pack ? given.slots[i].is_pack_known || !pack.empty()
                                               : given.slots[i].arg.kind != TemplateArg::None);
    if (has_expansion && !pack.empty()) {
      if (pack.back().kind == TemplateArg::Type)
        pack.back().type = u.types.packExpansion(pack.back().type);
      pack.back().is_expansion = true;
    }
  }
  ArgList known = given.found(0, guide.params.size());
  for (size_t i = 0; i != known.size(); ++i)
    if (!is_known[i])
      known[i] = {};
  const size_t count = t.params.size();
  std::vector<TemplateParam> params(t.params.begin(), t.params.end());
  Fn *const f = u.templates.flatFunction(cx, guide, params, known);
  Deducer d(u, cx, params), own(u, cx, guide.params);
  if (!f || !d.matchCall(*f, args))
    return true;
  // What the result of the function says about the parameters of the alias goes before their default arguments.
  Deducer made_for(u, cx, t.params);
  made_for.is_ordering = true;
  matchEach(made_for, pattern->args, args_of_result(*f));
  // Whether only the class tells a parameter of the alias: that of L<T> = A<T, int> for A(T, U) -> A<Id<T>, U>.
  bool is_open = false;
  for (size_t i = 0; i != count; ++i) {
    const TemplateArg &arg = made_for.slots[i].arg;
    if (params[i].is_pack || d.slots[i].arg.kind != TemplateArg::None)
      continue;
    if (arg.kind == TemplateArg::None) {
      is_open |= !u.templates.hasDefault(t, i);
      continue;
    }
    if (!arg.isDependent()) {
      d.slots[i].arg = arg;
      continue;
    }
    if (!(arg == t.own->args[i])) {
      is_open = true;
      continue;
    }
    if (!u.templates.hasDefault(t, i))
      return true;
  }
  if (is_open) {
    for (size_t i = 0; i != known.size(); ++i) {
      if (!is_known[i])
        own.slots[i] = d.slots[count + i];
      else if (guide.params[i].is_pack || known[i].isDependent())
        return false;
      else
        own.slots[i].arg = known[i];
    }
    result = finish(u, cx, own, guide, args);
    compared = createGuide(u, t, params, *f);
    return true;
  }
  for (size_t i = 0; i != count; ++i)
    if (!d.isComplete(i) ||
        (!params[i].is_pack && d.slots[i].arg.kind == TemplateArg::None && !u.templates.hasDefault(t, i)))
      return false;
  const QualType type = u.templates.typeOf(cx, t, d.found(0, count), loc);
  if (!type || !type->isRecord() || !type->record->instance || !own.matchList(made_args, type->record->instance->args))
    return true;
  for (size_t i = 0; i != known.size(); ++i)
    if (!is_known[i])
      own.slots[i] = d.slots[count + i];
  result = finish(u, cx, own, guide, args);
  compared = createGuide(u, t, params, *f);
  return true;
}

// The class that a guide gives for the arguments; adds the function that would be called. `pattern`: what `t` stands
// for.
static QualType classOfGuide(Unit &u, const Cx &outer, Tmpl &t, QualType pattern, Tmpl &guide,
                             std::span<const NodeId> args, SmallVector<Candidate> &candidates, bool is_list,
                             bool with_explicit, SourceLoc loc) {
  Errors quiet(u);
  Cx cx = outer;
  cx.errors = &quiet;
  Fn *f = nullptr;
  const Tmpl *compared = &guide;
  QualType result;
  if (!guide.is_implicit_guide) {
    if (t.template_kind != Template::Alias || guide.params.empty() ||
        !callForAlias(u, cx, t, pattern, guide, args, loc, f, compared))
      f = u.deduction.call(cx, guide, {}, NodeId::None, args);
    if (!f)
      return {};
    result = f->type.element();
    if (!isInstanceOf(u, cx, t, pattern, result, loc))
      return {};
  } else {
    Deducer d(u, cx, guide.params);
    d.num_class_params = t.params.size(), d.is_aggregate = guide.is_aggregate_guide;
    if (!d.matchCall(*guide.function, args) || !u.deduction.fitsPlainParams(cx, *guide.function, args))
      return {};
    const ArgList all = d.found(0, t.params.size());
    for (size_t i = 0; i != all.size(); ++i)
      if (!d.isComplete(i) || (all[i].kind == TemplateArg::None && !u.templates.hasDefault(t, i)))
        return {};
    result = u.templates.typeOf(cx, t, all, loc);
    if (!result || !result->isRecord())
      return {};
    auto &r = as<Class>(*result->record);
    if (!r.instance)
      return {};
    // The class as made from the primary template, whose errors are not reported.
    auto make_copy = [&]() -> Class & {
      Tmpl &of = u.templates.templateOf(*pattern->decl);
      return u.templates.patternClass(of, u.templates.bind(of.env, Templates::depthOf(of), r.instance->args), result);
    };
    if (guide.is_aggregate_guide && !r.is_complete) {
      // A member whose type makes no sense is no error before the class is chosen.
      GuideParams parts;
      Attempt attempt(cx);
      Class &own = make_copy();
      own.made_by_guide = &own, own.type = u.types.record(&own);
      if (!addParts(u, attempt.cx, *own.tmpl, own, parts) || attempt.failed())
        return {};
    }
    if (guide.is_aggregate_guide && !u.decls.complete(r))
      return {};
    r.is_named_in = true;
    if (isCopyGuide(guide)) {
      f = functionWith(u, {{result, nullptr}}, 1, guide.loc);
    } else if (!guide.is_aggregate_guide && !guide.function->parent) {
      f = as<Fn>(guide.function);
    } else if (guide.is_aggregate_guide) {
      f = aggregateFunction(u, cx, guide, r, args, is_list);
    } else if (const Record *base = guide.function->parent; base && !base->type->is_dependent) {
      // Inherited: with the parameters that it has in the class.
      f = as<Fn>(guide.function);
    } else {
      // The same constructor of that class. What is wrong in a class that is not chosen is no error, and a
      // specialization does not have it: a copy of the primary template is asked instead.
      const bool is_same = r.is_complete && r.instance->pattern == &u.templates.templateOf(*pattern->decl);
      Class &own = is_same ? r : make_copy();
      if (!is_same)
        own.made_by_guide = &r;
      Decl *member = u.lookup.memberAt(own, *as<Fn>(guide.function)->tree->symbol);
      if (member && member->kind == DeclKind::Function)
        f = as<Fn>(member);
      else if (member && member->kind == DeclKind::Template)
        f = u.deduction.call(cx, as<Tmpl>(*member), {}, NodeId::None, args);
    }
  }
  if (!f || !u.decls.typed(*f) || quiet.has_failed || (f->is_explicit && !with_explicit) ||
      !u.deduction.satisfiesConstraints(*f))
    return {};
  Candidate c;
  if (!u.overloading.makeCandidate(cx, *f, NodeId::None, args, c))
    return {};
  if (!guide.params.empty())
    c.guide = compared;
  if (guide.is_implicit_guide && !guide.is_aggregate_guide && t.template_kind != Template::Alias)
    c.guide_class = &t;
  candidates.push_back(std::move(c));
  return result;
}

QualType Deductions::deduceClass(const Cx &cx, Tmpl &t, std::span<const NodeId> args, bool is_list, InitKind kind,
                                 SourceLoc loc) {
  const std::string name(t.name->name);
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
  auto choose = [&](std::span<const NodeId> values, bool only_lists) -> QualType {
    SmallVector<Candidate> candidates;
    std::vector<QualType> results;
    std::vector<Tmpl *> guides;
    // First those of the program.
    for (Template *g = of.guides; g; g = g->next_guide)
      if (!g->is_implicit_guide)
        guides.push_back(as<Tmpl>(g));
    for (Template *g = t.guides; g; g = g->next_guide)
      if (g->is_implicit_guide)
        guides.push_back(as<Tmpl>(g));
    for (Tmpl *g : guides) {
      if (only_lists) {
        if (!u.init.takesInitializerList(*g->function))
          continue;
      }
      // As in clang and g++, the aggregate gives none next to those of the program.
      if (g->is_aggregate_guide && !guides[0]->is_implicit_guide)
        continue;
      if (g->is_aggregate_guide && !(g = guideFor(u, cx, of, *g, values, is_list, designated)))
        continue;
      if (QualType type = classOfGuide(u, cx, t, pattern, *g, values, candidates, is_list, with_explicit, loc))
        results.push_back(type), candidates.back().guide_rank = !g->is_implicit_guide ? Candidate::OfProgram
                                                                : isCopyGuide(*g)     ? Candidate::OfCopy
                                                                : g->params.size() == t.params.size()
                                                                    ? Candidate::OfConstructor
                                                                    : Candidate::OfConstructorTemplate;
    }
    if (candidates.empty())
      return {};
    bool is_ambiguous;
    const Candidate *const best = u.overloading.bestCandidate(candidates, is_ambiguous);
    if (!best) {
      cx.fail(loc, "ambiguous deduction for template arguments of '" + name + "'");
      return {};
    }
    if (kind != InitKind::Direct && best->function->is_explicit) {
      cx.fail(loc, "class template argument deduction for '" + name + "' selected an explicit " +
                       (best->guide_rank == Candidate::OfProgram ? "deduction guide" : "constructor") +
                       " for copy-list-initialization");
      return {};
    }
    return results[best - candidates.data()];
  };
  QualType result;
  // The value of a class made from the template is copied; it is no element. As in clang, only a guide that is not a
  // template goes before those that take {}.
  auto takes_list = [&] {
    if (items.empty()) {
      for (const Template *g = of.guides; g; g = g->next_guide)
        if (g->params.empty() && !g->function->num_required)
          return false;
      return true;
    }
    return items.size() != 1 || !cx.typeOf(items[0])->isRecord() || !hasInstance(u, *cx.typeOf(items[0])->record, of);
  };
  if (is_list && designated.empty() && takes_list())
    result = choose(args.first(1), /*only_lists=*/true);
  if (!result && !cx.failed())
    result = choose(items, false);
  if (!result && !cx.failed())
    cx.fail(loc, "no viable constructor or deduction guide for deduction of template arguments of '" + name + "'");
  return result;
}
} // namespace lamvil::front
