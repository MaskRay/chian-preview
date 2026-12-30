//===- Declarations.cpp - Entities, and what is known of them -------------===//
#include "Front/Unit.h"
#include "Front/Walk.h"

namespace lamvil::front {
//===----------------------------------------------------------------------===//
// Contexts
//===----------------------------------------------------------------------===//

// Of a declaration in an Env.
static Cx contextIn(Unit &u, const DeclTree &t, const Env *env, BodyState *state, Errors &errors) {
  Cx cx;
  cx.env = env, cx.state = state, cx.errors = &errors;
  cx.base = &u.tokens[t.base];
  cx.is_instance = t.is_templated;
  // "this" in a lambda is that of the function or class around it.
  bool is_in_lambda = false, has_this = false;
  for (const Env *e = env; e; e = e->outer) {
    if (e->kind != Env::OfClass && e->kind != Env::OfFrame)
      continue;
    const Fn *f = e->kind == Env::OfFrame ? e->frame->function : nullptr;
    const Instance *i = f ? f->instance : e->kind == Env::OfClass ? e->cls->instance : nullptr;
    if (i && !cx.instance_depth)
      cx.instance_depth = i->depth;
    if (f && !cx.access_function)
      cx.access_function = f;
    if (e->kind == Env::OfClass && e->cls->is_lambda) {
      is_in_lambda = true;
    } else if (f && !has_this && !(f->parent && f->parent->is_lambda)) {
      has_this = true;
      if (f->parent && !f->is_static_member && f->type)
        cx.this_type = u.types.pointerTo(f->parent->type.with(f->type->method_quals));
    } else if (e->kind == Env::OfClass && is_in_lambda && !has_this) {
      has_this = true;
      cx.this_type = u.types.pointerTo(e->cls->type);
    }
    if (e->kind == Env::OfClass && !cx.access_class)
      cx.access_class = e->cls;
    if (e->kind == Env::OfClass && cx.pack_index < 0)
      cx.pack_index = e->cls->pack_index;
  }
  return cx;
}

Cx Declarations::contextOf(const Fn &f, const FunctionTree *tree, const Env *env, Frame *frame, BodyState &s,
                           Errors &errors) {
  if (frame) {
    Env own{Env::OfFrame};
    own.outer = env, own.frame = frame, own.open = env ? env->open : 0;
    env = &u.envs.emplace_back(own);
  }
  // Implicit functions are where their class is.
  const ClassTree *const cls = f.parent ? static_cast<const Class *>(f.parent)->tree : nullptr;
  Cx cx;
  if (tree)
    cx = contextIn(u, *tree, env, &s, errors);
  else if (cls)
    cx = contextIn(u, *cls, static_cast<const Class *>(f.parent)->inner, &s, errors);
  cx.state = &s, cx.errors = &errors;
  if (f.instance)
    cx.instance_depth = f.instance->depth;
  cx.is_instance |= f.instance != nullptr;
  cx.access_class = f.parent, cx.access_function = &f;
  cx.is_immediate = f.is_consteval;
  return cx;
}

Cx Declarations::contextOf(const Fn &f, BodyState &s, Errors &errors) {
  return contextOf(f, f.tree, f.env, f.frame, s, errors);
}

Cx Declarations::contextOf(const Class &c, BodyState &s, Errors &errors) {
  if (!c.tree) {
    Cx cx;
    cx.state = &s, cx.errors = &errors, cx.access_class = &c;
    return cx;
  }
  Cx cx = contextIn(u, c.tree->definition ? *c.tree->definition : *c.tree, c.inner, &s, errors);
  cx.access_class = &c;
  return cx;
}

static bool isOpen(const Env *env) { return env && env->open; }

static Class *classOf(const DeclScope *s) {
  while (s && s->kind == DeclScope::Template)
    s = s->parent;
  return s && s->kind == DeclScope::Class ? static_cast<Class *>(s->owner) : nullptr;
}

static Frame *createFrame(Unit &u, const FunctionTree &t, Fn *f) {
  return u.arena.create<Frame>(Frame{&t, f, u.arena.array<Decl *>(t.num_slots)});
}

//===----------------------------------------------------------------------===//
// Entities
//===----------------------------------------------------------------------===//

// The type of a member class or enumeration of an open class.
static QualType openMember(Unit &u, const Decl &d, const Class &outer, Identifier *name, uint32_t local_number) {
  const QualType t =
      u.types.dependentName(outer.type, name ? name : u.lookup.special("{unnamed}" + std::to_string(local_number)), {});
  bool is_partial = false;
  for (const Class *c = &outer; c; c = c->scope ? classOf(c->scope) : nullptr)
    is_partial |= c->tmpl && c->tmpl->primary;
  if (!is_partial)
    t->member = &d;
  return t;
}

static Class *createClass(Unit &u, const Cx &cx, ClassTree &t, const Env *env, DeclScope *scope) {
  auto *c = u.create<Class>(DeclKind::Record, cx.loc(t.extent), t.name, {});
  c->is_union = t.key == Tok::Union, c->is_class_keyword = t.key == Tok::Class;
  c->members.kind = DeclScope::Class, c->members.owner = c;
  c->visibility = t.visibility;
  if (scope) {
    c->scope = c->members.parent = scope;
    if (Class *outer = classOf(scope)) {
      c->is_local = outer->is_local, c->linkage = outer->linkage;
      if (outer->visibility)
        c->visibility = outer->visibility;
      if (Classes::isInTemplate(*outer))
        c->member_of = c;
      if (!t.name && !t.is_lambda)
        c->local_number = outer->num_unnamed++;
    } else {
      if (Classes::isInternalScope(scope))
        c->linkage = Linkage::Internal;
      if (!t.name && !t.is_lambda)
        c->local_number = u.num_unnamed++;
    }
  } else {
    const Fn *f = cx.state ? cx.function() : nullptr;
    c->is_local = true, c->function = f;
    // Its members can name constants of the function.
    if (f)
      cx.function()->keeps_body = true;
    c->members.parent = !f ? &u.global_names : f->parent ? &f->parent->members : f->scope;
    if (!t.is_lambda)
      c->local_number = u.emission.nextLocalNumber(f, t.name ? t.name : u.lookup.special("{unnamed}"));
    c->linkage = f && f->linkage == Linkage::External && (f->is_inline || f->is_linkonce) ? Linkage::External
                                                                                          : Linkage::Internal;
  }
  c->is_open = isOpen(env);
  const Class *const outer = scope ? classOf(scope) : nullptr;
  if (c->is_open && outer && outer->is_open && !t.is_lambda)
    c->type = openMember(u, *c, *outer, t.name, c->local_number);
  else
    c->type = u.types.record(c);
  u.templates.setTree(*c, t, env);
  Attributes attrs;
  u.type_trees.tagsOf(cx, t.attributes, attrs);
  c->abi_tags = attrs.abi_tags;
  if (attrs.visibility)
    c->visibility = attrs.visibility, c->own_visibility = attrs.own_visibility;
  return c;
}

static EnumDecl *createEnum(Unit &u, const Cx &cx, EnumTree &t, const Env *env, DeclScope *scope) {
  auto *e = u.create<EnumDecl>(DeclKind::Enum, cx.loc(t.extent), t.name, {});
  e->tree = &t, e->env = env;
  e->is_scoped = t.is_scoped;
  e->members.kind = DeclScope::Enum, e->members.owner = e;
  Class *const outer = scope ? classOf(scope) : nullptr;
  if (scope) {
    e->scope = e->members.parent = scope;
    if (!t.name)
      e->local_number = outer ? outer->num_unnamed++ : u.num_unnamed++;
  } else {
    const Fn *f = cx.state ? cx.function() : nullptr;
    e->function = f;
    e->members.parent = !f ? &u.global_names : f->parent ? &f->parent->members : f->scope;
    e->local_number = u.emission.nextLocalNumber(f, t.name ? t.name : u.lookup.special("{unnamed}"));
  }
  if (isOpen(env) && outer && outer->is_open)
    e->type = openMember(u, *e, *outer, t.name, e->local_number);
  else
    e->type = u.types.enumeration(e);
  QualType fixed = t.is_scoped ? u.types.intType() : QualType();
  if (t.underlying) {
    fixed = u.type_trees.of(cx, *t.underlying);
    if (!fixed)
      return nullptr;
    // Without qualifiers and the alignment of a typedef.
    fixed = QualType(fixed->canonical);
    if (const std::string message = u.decls.underlyingError(fixed, fixed); !message.empty())
      return cx.fail(cx.base[t.underlying->extent.first].loc, message), nullptr;
  }
  e->underlying = fixed ? fixed : u.types.get(TypeKind::UInt);
  e->is_complete = e->is_fixed = bool(fixed);
  return e;
}

// With its type: whoever finds a field needs that.
static FieldDecl *createField(Unit &u, const Cx &outer, VariableTree &t, const Env *env) {
  Scratch scratch;
  Cx cx = contextIn(u, t, env, &scratch.state, *outer.errors);
  cx.instance_depth = std::max(cx.instance_depth, outer.instance_depth);
  const SourceLoc loc = cx.loc(t.extent);
  auto fail = [&](std::string message) { return cx.fail(loc, std::move(message)), nullptr; };
  Attributes attrs;
  u.type_trees.attributesOf(cx, t.attributes, attrs);
  u.type_trees.checkPlaces(cx, t.attributes, t.bit_width ? AttributePlaces::OnBitField : AttributePlaces::OnField);
  QualType type = u.type_trees.of(cx, *t.type);
  if (type)
    type = u.type_trees.applyAttributes(cx, type, attrs, loc);
  if (!type || cx.failed())
    return nullptr;
  if (t.specifiers && t.specifiers->is_constexpr)
    return fail("non-static data member cannot be constexpr; did you intend to make it " +
                std::string(t.style != InitStyle::None ? "static?" : "const?"));
  if (type->isFunction())
    return fail("data member instantiated with function type '" + u.print(type) + "'");
  if (type->isVoid())
    return fail("field has incomplete type 'void'");
  if (const bool is_class = Nodes::isTemplateName(type);
      is_class || (u.init.containsAuto(type) && !type->is_dependent)) {
    cx.fail(cx.locOfType(*t.type), (is_class ? "use of class template '" + std::string(type->decl->name->name) +
                                                   "' requires template arguments; argument deduction"
                                             : std::string("'auto'")) +
                                       " not allowed in non-static struct member");
    return nullptr;
  }
  if (t.specifiers && t.specifiers->is_mutable && (type->isReference() || type.isConst()))
    return fail(type->isReference() ? "'mutable' cannot be applied to references"
                                    : "'mutable' and 'const' cannot be mixed");
  if (!u.type_trees.checkAlignas(cx, attrs, type))
    return nullptr;
  auto *f = u.create<FieldDecl>(DeclKind::Field, loc, t.name, type);
  f->tree = &t;
  f->align = attrs.align, f->is_packed = attrs.packed, f->is_no_unique_address = attrs.no_unique_address;
  f->is_mutable = t.specifiers && t.specifiers->is_mutable;
  f->is_anonymous = !t.name && !t.bit_width && type->isRecord();
  f->init_token = t.style != InitStyle::None;
  if (t.bit_width && !Expressions::isDependent(cx, t.bit_width->mask)) {
    const std::string what = t.name ? "bit-field '" + std::string(t.name->name) + "'" : "anonymous bit-field";
    __int128 width = 0;
    if (!u.exprs.constant(cx, *t.bit_width, width, "the width of a bit-field"))
      return nullptr;
    if (!type->isInteger() && !type->is_dependent)
      return fail(what + " has non-integral type '" + u.print(type) + "'");
    if (width < 0)
      return fail(what + " has negative width (" + std::to_string(int64_t(width)) + ")");
    if (!width && t.name)
      return fail("named " + what + " has zero width");
    if (width > UINT16_MAX)
      return fail(what + " is too wide");
    f->is_bit_field = true, f->bit_width = width;
  }
  return f;
}

static Fn *createFunction(Unit &u, const Cx &cx, FunctionTree &t, const Env *env, DeclScope *scope) {
  Fn *f = u.create<Fn>(DeclKind::Function, cx.loc(t.extent), t.name, {});
  f->tree = &t, f->env = env, f->scope = scope;
  f->first_loc = f->loc;
  f->function_kind = t.function_kind, f->op = t.op, f->is_array_operator = t.is_array_operator;
  f->has_inline_keyword = t.specifiers && t.specifiers->is_inline;
  f->declarator_token = t.base + t.extent.at;
  if (Class *c = t.is_guide ? nullptr : classOf(scope)) {
    f->parent = c;
    f->linkage = c->linkage, f->attrs.visibility = c->visibility;
    f->is_static_member = t.isStaticMember();
    return f;
  }
  const bool is_extern_c = t.specifiers && t.specifiers->is_extern_c;
  const bool is_internal = t.is_static || (Classes::isInternalScope(scope) && !is_extern_c);
  f->linkage = is_internal ? Linkage::Internal : Linkage::External;
  f->attrs.visibility = is_internal ? 0 : t.visibility;
  f->is_extern_c = is_extern_c && !is_internal;
  return f;
}

static Var *createVariable(Unit &u, const Cx &cx, VariableTree &t, const Env *env, DeclScope *scope) {
  Var *v = u.create<Var>(DeclKind::Variable, cx.loc(t.extent), t.name, {});
  v->tree = &t, v->env = env, v->scope = scope;
  v->storage = t.specifiers ? t.specifiers->storage : Storage::None;
  v->is_static_member = classOf(scope) != nullptr;
  return v;
}

bool Declarations::sameParams(QualType a, QualType b) {
  return a->is_variadic == b->is_variadic &&
         std::ranges::equal(a->params, b->params, [](QualType p, QualType q) { return p->canonical == q->canonical; });
}

Decl *Declarations::createExternalC(const Cx &cx, DeclTree &t) {
  const DeclKind kind = t.kind == DeclTreeKind::Function ? DeclKind::Function : DeclKind::Variable;
  const std::string name(t.name->name);
  Decl *known = nullptr;
  if (Symbol *s = u.global.find(t.name))
    known = u.lookup.entityOf(cx, *s);
  else if (auto it = u.unseen.find(t.name); it != u.unseen.end())
    known = it->second;
  if (known && known->kind != kind)
    return cx.fail(cx.loc(t.extent), "redefinition of '" + name + "' as different kind of symbol"), nullptr;
  if (known && kind == DeclKind::Function) {
    auto &f = static_cast<Fn &>(*known);
    const auto &tree = *as<FunctionTree>(&t);
    if (!typed(f) || !update(f))
      return nullptr;
    const QualType before = f.type;
    if (!mergeType(f, tree, cx.env, u.loud))
      return nullptr;
    // Outside of the block it has no other type, which matters if the parameters are only known here.
    if (f.frame && f.tree->definition)
      f.type = before;
    const FunctionTree *const last = f.merged;
    const bool is_valid = merge(f, tree, f.env, u.loud);
    f.merged = last;
    return is_valid ? &f : nullptr;
  }
  if (known) {
    auto &v = static_cast<Var &>(*known);
    const auto &tree = *as<VariableTree>(&t);
    if (!typed(v) || !update(v))
      return nullptr;
    const QualType before = v.type;
    if (!mergeType(v, tree, cx.env, u.loud))
      return nullptr;
    if (v.type != before && v.type->isArray())
      cx.state->outside_bounds.push_back({&v, before}), u.inner_types[&v] = v.type;
    const VariableTree *const last = v.merged;
    const bool is_valid = merge(v, tree, u.loud);
    v.merged = last;
    return is_valid ? &v : nullptr;
  }
  Entity *made;
  if (kind == DeclKind::Function) {
    Fn *f = createFunction(u, cx, *as<FunctionTree>(&t), cx.env, &u.global_names);
    if (!typed(*f))
      return nullptr;
    made = f;
  } else {
    Var *v = createVariable(u, cx, *as<VariableTree>(&t), cx.env, &u.global_names);
    if (!typed(*v))
      return nullptr;
    if (v->type->isArray() && !v->type->is_unbounded)
      cx.state->outside_bounds.push_back({v, u.types.unboundedArrayOf(v->type.element())}), u.inner_types[v] = v->type;
    made = v;
  }
  made->is_hidden = true;
  made->order = u.num_orders;
  u.unseen.emplace(t.name, made);
  return made;
}

// The block sees the array type of its own declaration `made` of `v`, which can be the same.
static bool mergeInBlock(Unit &u, const Cx &cx, Var &v, const Var &made) {
  if (u.init.containsAuto(v.type) || v.type->is_dependent || made.type->is_dependent)
    return true;
  const QualType known = v.block_type ? v.block_type : v.type;
  const QualType composite = u.types.composite(known, made.type);
  if (!composite || !u.overloading.isSame(elementOf(known), elementOf(made.type)))
    return cx.failTo(made.loc, "redeclaration of '" + std::string(v.name->name) + "' with a different type: '" +
                                   u.print(made.type) + "' vs '" + u.print(known) + "'");
  if (!made.type->isArray() || made.type->is_unbounded)
    return true;
  v.block_type = composite;
  cx.state->outside_bounds.push_back({&v, &v == &made ? u.types.unboundedArrayOf(v.type.element()) : v.type});
  v.type = composite;
  return true;
}

// What a block declares belongs to the namespace around it.
Decl *Declarations::createExternal(const Cx &cx, DeclTree &t) {
  const Scope *s = t.scope;
  while (s->kind != Scope::Namespace)
    s = s->parent;
  DeclScope *const scope = u.lookup.scopeOf(s);
  Entity *made;
  if (t.kind == DeclTreeKind::Function) {
    Fn *f = createFunction(u, cx, *as<FunctionTree>(&t), cx.env, scope);
    if (!typed(*f))
      return nullptr;
    made = f;
  } else {
    Var *v = createVariable(u, cx, *as<VariableTree>(&t), cx.env, scope);
    if (!typed(*v))
      return nullptr;
    made = v;
  }
  auto is_same = [&](const Decl &d) {
    return d.kind == made->kind && d.scope == scope && d.type &&
           (d.kind == DeclKind::Variable || sameParams(d.type, made->type));
  };
  Lookup::Found found;
  if (Symbol *newest = s->find(t.name))
    u.lookup.add(cx, newest, nullptr, found, /*with_hidden=*/true);
  auto merged = [&](Decl *d) -> Decl * {
    if (d->kind == DeclKind::Variable)
      return mergeInBlock(u, cx, static_cast<Var &>(*d), static_cast<Var &>(*made)) ? d : nullptr;
    auto &f = static_cast<Fn &>(*made);
    if (d == &f)
      return d;
    if (!checkSameResult(cx, *d, f) || !checkExceptions(static_cast<Fn &>(*d), f, *cx.errors))
      return nullptr;
    // The declaration in front of it in the block.
    for (const Symbol *s = t.symbol ? t.symbol->prev : nullptr; s && !f.primary; s = s->prev)
      if (const Decl *o = s->kind == SymbolKind::Function ? u.lookup.entityOf(cx, const_cast<Symbol &>(*s)) : nullptr;
          o && o->kind == DeclKind::Function && &static_cast<const Fn *>(o)->entity() == d)
        f.primary = static_cast<const Fn *>(o);
    if (f.primary)
      f.num_required = std::min(f.num_required, f.primary->num_required);
    if (f.num_required == f.type->params.size())
      return d;
    f.is_in_block = true;
    if (!f.primary)
      f.primary = static_cast<const Fn *>(d);
    return &f;
  };
  for (Decl *d : found) {
    d = targetOf(d);
    if ((d->kind == DeclKind::Function && typed(static_cast<Fn &>(*d)) && is_same(*d)) ||
        (d->kind == DeclKind::Variable && typed(static_cast<Var &>(*d)) && is_same(*d)))
      return merged(d);
  }
  const auto [first, last] = u.unseen.equal_range(t.name);
  for (auto it = first; it != last; ++it)
    if (is_same(*it->second))
      return merged(it->second);
  if (auto it = u.block_externals.find(t.name); it != u.block_externals.end() && is_same(*it->second))
    return it->second;
  if (!merged(made))
    return nullptr;
  made->is_hidden = true;
  made->order = u.num_orders;
  u.unseen.emplace(t.name, made);
  return made;
}

// The function or variable of a namespace, if a block or a friend declaration in a template has declared it before.
Decl *Declarations::findUnseen(Decl &e) {
  if (!e.scope || e.scope->kind != DeclScope::Namespace ||
      (e.kind != DeclKind::Template && static_cast<Entity &>(e).instance))
    return nullptr;
  const auto [first, last] = u.unseen.equal_range(e.name);
  for (auto it = first; it != last; ++it) {
    Decl &o = *it->second;
    if (o.kind != e.kind || o.scope != e.scope)
      continue;
    if (e.kind == DeclKind::Template) {
      if (isSame(static_cast<Tmpl &>(o), static_cast<Tmpl &>(e)))
        return &o;
      continue;
    }
    if (e.kind == DeclKind::Variable)
      return &o;
    if (typed(static_cast<Fn &>(e)) && sameParams(o.type, e.type) &&
        static_cast<Fn &>(o).attrs.rare->enable_if_hash == static_cast<Fn &>(e).attrs.rare->enable_if_hash)
      return &o;
  }
  return nullptr;
}

Decl *Declarations::create(const Cx &cx, DeclTree &t, const Env *env, DeclScope *scope) {
  switch (t.kind) {
  case DeclTreeKind::Class:
    return createClass(u, cx, *as<ClassTree>(&t), env, scope);
  case DeclTreeKind::Enum:
    return createEnum(u, cx, *as<EnumTree>(&t), env, scope);
  case DeclTreeKind::Field:
    return createField(u, cx, *as<VariableTree>(&t), env);
  case DeclTreeKind::Variable:
  case DeclTreeKind::Function: {
    if (!scope)
      return u.options.lang.isCXX() ? createExternal(cx, t) : createExternalC(cx, t);
    Entity *e;
    if (t.kind == DeclTreeKind::Function)
      e = createFunction(u, cx, *as<FunctionTree>(&t), env, scope);
    else
      e = createVariable(u, cx, *as<VariableTree>(&t), env, scope);
    if (t.is_templated || !u.unseen.contains(t.name))
      return e;
    if (!u.options.lang.isCXX()) {
      // A block has declared it before.
      Decl &known = *u.unseen.find(t.name)->second;
      if (known.kind != e->kind) {
        u.loud.report(e->loc, "redefinition of '" + std::string(t.name->name) + "' as different kind of symbol");
        return e;
      }
      if (known.kind == DeclKind::Function) {
        auto &f = static_cast<Fn &>(known);
        f.tree = as<FunctionTree>(&t), f.env = env, f.merged = nullptr;
        return mergeType(f, *f.tree, env, u.loud) && update(f) ? &f : nullptr;
      }
      auto &v = static_cast<Var &>(known);
      v.tree = as<VariableTree>(&t), v.env = env, v.merged = nullptr;
      return mergeType(v, *v.tree, env, u.loud) && update(v) ? &v : nullptr;
    }
    auto *const known = static_cast<Entity *>(findUnseen(*e));
    if (!known)
      return e;
    if (Scratch scratch; known->kind == DeclKind::Function &&
                         !checkSameResult(contextOf(static_cast<Fn &>(*e), scratch.state, u.loud), *known, *e))
      return e;
    // The declaration that was not seen is one more of this.
    if (known->kind == DeclKind::Function) {
      auto &f = static_cast<Fn &>(*known);
      if (f.is_defined)
        return known;
      f.tree = as<FunctionTree>(&t), f.env = env, f.merged = nullptr;
      f.frame = static_cast<Fn *>(e)->frame, f.params = static_cast<Fn *>(e)->params;
      f.has_no_variables = static_cast<Fn *>(e)->has_no_variables;
      if (f.frame)
        f.frame->function = &f;
      update(f);
    } else {
      auto &v = static_cast<Var &>(*known);
      v.tree = as<VariableTree>(&t), v.env = env, v.merged = nullptr;
      update(v);
    }
    return known;
  }
  case DeclTreeKind::Typedef: {
    auto *a = u.create<Alias>(DeclKind::Typedef, cx.loc(t.extent), t.name, {});
    a->tree = as<TypedefTree>(&t), a->env = env;
    return a;
  }
  case DeclTreeKind::Template: {
    Tmpl &made = u.templates.templateFor(cx, *as<TemplateTree>(&t), env, scope);
    if (t.is_templated || !scope || scope->kind != DeclScope::Namespace || !u.unseen.contains(made.name) ||
        made.template_kind != Template::Function)
      return &made;
    // A friend of an instance is this one.
    auto *const known = static_cast<Tmpl *>(findUnseen(made));
    if (!known)
      return &made;
    if (u.templates.definitionOf(*known)) {
      made.tree = known->tree, made.env = known->env;
      u.friend_definitions.emplace(known, &made);
    }
    u.templates.replaceTree(*known, *as<TemplateTree>(&t));
    return known;
  }
  default:
    return nullptr;
  }
}

//===----------------------------------------------------------------------===//
// Merging declarations
//===----------------------------------------------------------------------===//

static bool mergeAttributes(Unit &u, const Cx &cx, Entity &to, const Attributes &a, AttributeTrees trees,
                            SourceLoc loc) {
  to.attrs.weak |= to.is_extern_c && u.options.lang.isCXX() && contains(u.weak_names, to.name);
  if (trees.empty() && a.asm_name.empty())
    return true;
  if (!trees.empty()) {
    if (!u.type_trees.checkPlaces(cx, trees, placeOf(to)))
      return false;
    if (const std::string error = checkAttributesOf(to, a); !error.empty())
      return cx.failTo(loc, error);
  }
  to.attrs.merge(a, u.arena);
  return true;
}

QualType Declarations::typeInC(const Cx &cx, const FunctionTree &t, Frame &frame, std::vector<Variable *> &params) {
  std::vector<PackDecl *> packs;
  const QualType type = u.type_trees.ofFunction(cx, *t.type, frame, /*is_declaration=*/true, params, packs);
  if (!type)
    return {};
  Attributes attrs;
  u.type_trees.attributesOf(cx, t.attributes, attrs);
  const QualType own = u.type_trees.applyAttributes(cx, type.unqualified(), attrs, cx.loc(t.extent));
  return attrs.is_noreturn
             ? u.types.function(own.element(), own.raw()->params, own->has_prototype, own->is_variadic, true)
             : own;
}

void Declarations::checkAsmName(const Cx &cx, const Entity &e, const Attributes &a, SourceLoc loc) {
  const std::string_view old = e.attrs.rare->asm_name;
  if (!a.asm_name.empty() && a.asm_name != old && (!old.empty() || e.is_used))
    cx.errors->note(loc, !old.empty()
                             ? "conflicting asm label"
                             : std::string("cannot apply asm label to ") +
                                   (e.kind == DeclKind::Variable ? "variable" : "function") + " after its first use");
}

// Whether the function computes the bound of an array that `t` has.
static bool hasBound(const TypeTree *t) {
  for (; t; t = t->element)
    if (t->kind == TypeTreeKind::Array && t->value && t->value->kind != ExprKind::Number)
      return true;
  return false;
}

// Whether an old-style definition with `params` agrees with a prototype. The arguments are promoted; as in clang, the
// prototype can also have the types that the definition gives.
static bool fitsPrototype(TypeTable &types, QualType prototype, std::span<Variable *const> params) {
  return std::ranges::equal(prototype->params, params, [&](QualType p, const Variable *v) {
    QualType own = v->type;
    if ((own->isBuiltinInteger() && widthOf(own) < 32 && types.areCompatible(p, types.intType())) ||
        (own->kind == TypeKind::Float && types.areCompatible(p, types.get(TypeKind::Double))))
      return true;
    // Without the qualifiers of what they point to.
    for (; p->isPointer() && own->isPointer(); p = p.element())
      own = own.element();
    return types.areCompatible(p, own);
  });
}

bool Declarations::mergeType(Fn &f, const FunctionTree &t, const Env *env, Errors &errors) {
  const Cx cx = contextIn(u, t, env, nullptr, errors);
  const SourceLoc loc = cx.loc(t.extent);
  const std::string name(f.name->name);
  std::vector<Variable *> params;
  Frame *const frame = createFrame(u, t, &f);
  const QualType type = typeInC(cx, t, *frame, params);
  if (!type || errors.has_failed)
    return false;
  // Whether a union is a transparent one is known with its members.
  for (const QualType of : {f.type, type})
    for (const QualType p : of->params)
      if (p->isRecord())
        u.nodes.tryComplete(p);
  QualType composite = u.types.composite(f.type, type);
  // "float rintf(); float rintf() { }" does not have the parameters of the builtin function.
  if (t.is_definition && f.builtin && params.empty() && !f.tree->type->function->has_prototype)
    composite = type;
  const bool is_old_style = t.is_definition && !type->has_prototype,
             was_old_style = !f.type->has_prototype && !f.params.empty();
  if (!composite || (is_old_style && composite->has_prototype && !fitsPrototype(u.types, composite, params)) ||
      (was_old_style && type->has_prototype && !fitsPrototype(u.types, type, f.params)))
    return cx.failTo(loc,
                     "conflicting types for '" + name + "': '" + u.print(type) + "' and '" + u.print(f.type) + "'");
  if (t.is_static && f.linkage != Linkage::Internal)
    return cx.failTo(loc, "static declaration of '" + name + "' follows non-static declaration");
  f.type = composite;
  if (!t.is_definition)
    return true;
  f.params = u.arena.copy(std::span<Variable *const>(params));
  f.has_no_variables = false;
  f.frame = frame;
  return true;
}

bool Declarations::mergeType(Var &v, const VariableTree &t, const Env *env, Errors &errors) {
  Scratch scratch;
  const Cx cx = contextIn(u, t, env, &scratch.state, errors);
  const SourceLoc loc = cx.loc(t.extent);
  const std::string name(v.name->name);
  Attributes attrs;
  QualType type = u.type_trees.of(cx, *t.type);
  if (type)
    u.type_trees.attributesOf(cx, t.attributes, attrs), type = u.type_trees.applyAttributes(cx, type, attrs, loc);
  if (!type || errors.has_failed)
    return false;
  const Specifiers &spec = *t.specifiers;
  if (spec.is_constexpr)
    type = u.types.qualified(type, QualType::Const);
  const QualType composite = u.types.composite(v.type, type);
  // The previous declaration can be in a block.
  const auto inner = u.inner_types.find(&v);
  const bool fits_inner = inner == u.inner_types.end() || u.types.composite(inner->second, type);
  if (!composite || !fits_inner)
    return cx.failTo(loc, (spec.storage != Storage::Extern ? "redefinition of '" : "redeclaration of '") + name +
                              "' with a different type: '" + u.print(type) + "' vs '" +
                              u.print(fits_inner ? v.type : inner->second) + "'");
  u.inner_types.erase(&v);
  if ((v.tls != TLSKind::None) != spec.is_thread)
    return cx.failTo(loc, "thread-local declaration of '" + name + "' does not agree with the previous");
  if (spec.storage == Storage::Static && v.linkage != Linkage::Internal)
    return cx.failTo(loc, "static declaration of '" + name + "' follows non-static declaration");
  if (spec.storage == Storage::None && v.linkage == Linkage::Internal)
    return cx.failTo(loc, "non-static declaration of '" + name + "' follows static declaration");
  v.type = composite;
  return true;
}

bool Declarations::parametersInC(const Cx &cx, Fn &f, const FunctionTree &t, Frame &frame) {
  f.is_old_style = !t.type->function->has_prototype && !t.params.empty();
  for (const ParamTree *p : t.params)
    for (const TypeTree *x = p->type; x && x->kind == TypeTreeKind::Array; x = x->element)
      if (x->is_star)
        return cx.failTo(cx.loc(x->extent), "variable length array must be bound in function definition");
  // The bounds of arrays are read when the function begins.
  if (f.frame && f.frame->tree == &t &&
      std::ranges::none_of(t.params, [](const ParamTree *p) { return hasBound(p->type); }) &&
      std::ranges::none_of(f.params, [](const Variable *p) { return isVariablyModified(p->type); })) {
    std::ranges::copy(f.frame->slots, frame.slots.begin());
    return true;
  }
  std::vector<Variable *> params;
  if (!typeInC(cx, t, frame, params))
    return false;
  f.params = u.arena.copy(std::span<Variable *const>(params));
  f.has_no_variables = false;
  return true;
}

// It is defined in the class, as a member or a friend.
static bool isInClass(const FunctionTree &t) {
  return t.specifiers && t.owner && !(t.qualified && t.qualified->isQualified()) && t.is_definition;
}

// The names of the definition count: a parameter without one is not stored.
void Declarations::nameParameters(Fn &f, const FunctionTree &t) {
  size_t at = 0, num_packs = 0;
  for (size_t i = 0; i != t.params.size(); ++i) {
    const ParamTree *const p = t.params[i];
    size_t count = 1;
    if (p->is_pack && num_packs < f.packs.size())
      count = f.packs[num_packs++]->elements.size();
    // void f(const int a); void f(int a) { ++a; }
    const unsigned quals = qualsOf(*p), old_quals = i < f.tree->params.size() ? qualsOf(*f.tree->params[i]) : 0;
    for (; count-- && at < f.params.size(); ++at) {
      Variable &v = *f.params[at];
      v.name = p->name;
      if (quals != old_quals)
        v.type = u.types.qualified(v.type.unqualified(), (v.type.quals() & ~old_quals) | quals);
    }
  }
}

void Declarations::makeParameters(Fn &f) {
  if (!f.has_no_variables)
    return;
  f.has_no_variables = false;
  if (!f.tree)
    return u.classes.createOther(f);
  const FunctionTree &t = *f.tree;
  const Cx cx = contextIn(u, t, f.env, nullptr, u.loud);
  const std::span<const QualType> types = f.type.raw()->params;
  std::vector<Variable *> params;
  for (size_t i = 0; i != types.size(); ++i) {
    const ParamTree &p = *t.params[i];
    Var *const v = u.type_trees.parameter(cx, p, types[i].with(qualsOf(p)), i);
    v->function = &f;
    // The frame can be older than a symbol that only the body needs.
    if (p.symbol && f.frame && f.frame->tree == &t && p.symbol->slot < f.frame->slots.size())
      f.frame->slots[p.symbol->slot] = v;
    params.push_back(v);
  }
  f.params = u.arena.copy(std::span<Variable *const>(params));
  for (const FunctionTree *d = f.merged ? &t : nullptr; d; d = d == f.merged ? nullptr : d->next_declaration)
    if (d->is_definition && !d->is_deleted && !d->is_defaulted)
      nameParameters(f, *d);
}

bool Declarations::enterOutline(Cx &cx, const FunctionTree &t) {
  if (t.owner && t.owner->function) {
    if (!t.owner->is_lambda || !enterOutline(cx, *t.owner->function))
      return false;
    // Copies can be const: then the parser knows neither the variables around the lambda nor *this.
    const LambdaTree &l = *t.owner->lambda;
    if (std::ranges::any_of(l.captures, &CaptureTree::is_star_this))
      return false;
    if (l.captures_by_copy ||
        std::ranges::any_of(l.captures, [](const CaptureTree &c) { return c.name && !c.by_reference; }))
      for (const Env *e = cx.env; e && e->kind == Env::OfFrame; e = e->outer)
        e->frame->is_hidden = true;
  } else if (t.owner && !t.is_templated) {
    Class *const owner = u.lookup.classOfTree(cx, *t.owner);
    if (!owner)
      return false;
    cx.env = owner->inner;
    if (!t.isStaticMember())
      cx.this_type = u.types.pointerTo(owner->type.with(t.type->function->quals));
  }
  Env *const env = u.arena.create<Env>(Env::OfFrame);
  env->outer = cx.env, env->frame = createFrame(u, t, nullptr);
  env->frame->is_outline = true;
  cx.env = env;
  return true;
}

void Declarations::outlined(const Cx &cx, Symbol &s, Decl *&slot) {
  if (s.kind == SymbolKind::Using) {
    slot = s.target() ? u.lookup.entityOf(cx, *s.target(), s.target_class()) : nullptr;
    return;
  }
  if (!s.tree || s.is_pack || s.is_broken)
    return;
  Cx own = cx.unevaluated();
  own.base = &u.tokens[s.tree->base];
  if (s.tree->kind == DeclTreeKind::Typedef) {
    if (const QualType type = u.type_trees.of(own, *as<TypedefTree>(s.tree)->type)) {
      Alias *const a = u.create<Alias>(DeclKind::Typedef, 0, s.name, type);
      a->typed = State::Known;
      slot = a;
    }
    return;
  }
  const bool is_param = s.tree->kind == DeclTreeKind::Param;
  if (!is_param && s.tree->kind != DeclTreeKind::Variable)
    return;
  const auto &t = static_cast<const VariableTree &>(*s.tree);
  const Specifiers *const spec = t.specifiers;
  bool declares = !is_param && (!spec || spec->storage != Storage::None || spec->is_thread);
  NameWalker walker;
  walker.name = [](const NameTree &) {};
  walker.expression = [&](const ExprTree &e) {
    return !(declares |= e.kind == ExprKind::Lambda || e.kind == ExprKind::Statement);
  };
  walker.walk(t.type), walker.walk(t.init);
  Attributes attrs;
  if (spec)
    u.type_trees.attributesOf(own, spec->attributes, attrs);
  u.type_trees.attributesOf(own, t.attributes, attrs);
  QualType type = declares ? QualType() : u.type_trees.of(own, *t.type);
  if (type)
    type = u.type_trees.applyAttributes(own, type, attrs, 0);
  if (type && is_param)
    type = u.type_trees.adjustParameter(type);
  if (!type || isVariablyModified(type))
    return;
  if (spec && spec->is_constexpr)
    type = u.types.qualified(type, QualType::Const);
  Var *const v = u.create<Var>(DeclKind::Variable, 0, s.name, type);
  v->is_local = true, v->typed = State::Known;
  v->is_constexpr = spec && spec->is_constexpr;
  slot = v;
  const bool is_deduced =
      u.init.containsAuto(type) || u.init.isDeducedClass(type) || (type->isArray() && type->is_unbounded);
  if (is_param || (!is_deduced && !Classes::isTopConst(type)))
    return;
  const NodeId value = t.init.empty() ? Bad : u.exprs.initializer(own, type, t.style, t.init, 0, t.type);
  if (value == Bad && is_deduced)
    slot = nullptr;
  if (value == Bad)
    return;
  v->type = type;
  v->init = value, v->body = &cx.body(), v->initialized = State::Known;
}

// What one more declaration says about the function, whose type is known.
bool Declarations::merge(Fn &f, const FunctionTree &t, const Env *env, Errors &errors) {
  Scratch scratch;
  const Cx cx = contextIn(u, t, env, &scratch.state, errors);
  Attributes attrs;
  u.type_trees.attributesOf(cx, t.attributes, attrs);
  if (!t.asm_name.empty())
    attrs.asm_name = t.asm_name;
  const SourceLoc loc = cx.loc(t.extent);
  checkAsmName(cx, f, attrs, loc);
  if (!mergeAttributes(u, cx, f, attrs, t.attributes, loc))
    return false;
  const Specifiers *const own = &t != f.tree && u.options.lang.isCXX() ? t.specifiers : nullptr;
  if (own && own->is_extern_c && !own->is_friend && !t.is_static && !f.is_extern_c && !f.parent &&
      f.linkage == Linkage::External)
    return cx.failTo(loc, "declaration of '" + u.operators.nameOf(f) + "' has a different language linkage");
  if (const Specifiers *s = t.specifiers) {
    f.is_inline |= s->is_inline || s->is_constexpr || s->is_consteval;
    f.is_constexpr |= s->is_constexpr || s->is_consteval || (f.parent && f.parent->is_lambda);
    f.is_consteval |= s->is_consteval;
    const bool is_open = s->explicit_value && (Expressions::isDependent(cx, s->explicit_value->mask) ||
                                               (f.parent && Classes::isSpecialized(*f.parent)));
    f.is_explicit |= s->is_explicit && !is_open;
    if (s->explicit_value && !is_open && !(f.instance && f.instance->from)) {
      const std::optional<bool> value = u.exprs.condition(cx, *s->explicit_value);
      if (!value)
        return false;
      f.is_explicit = *value;
    }
    f.is_virtual |= s->is_virtual;
  }
  if (!u.options.lang.isCXX()) {
    // C99: one declaration without inline or with extern makes the definition external. GNU: one with inline and
    // without extern does.
    const bool has_inline = t.specifiers && t.specifiers->is_inline;
    const bool has_extern = t.specifiers && t.specifiers->storage == Storage::Extern;
    f.is_extern_inline |= !has_inline || has_extern;
    f.is_gnu_external |= has_inline && !has_extern;
    f.has_inline_keyword |= has_inline;
  }
  f.is_override |= t.is_override, f.is_final |= t.is_final, f.is_pure |= t.is_pure;
  f.is_inline |= isInClass(t) || t.is_deleted;
  f.is_deleted |= t.is_deleted, f.is_defaulted |= t.is_defaulted;
  f.is_defaulted_later |= t.is_defaulted && f.tree && !f.tree->is_defaulted;
  f.is_defined |= t.is_deleted || t.is_defaulted;
  // Behind the class only the entity knows whose friend it is; see define.
  if (t.is_defaulted && f.function_kind == FunctionKind::Operator && f.op != Tok::Equal &&
      (f.parent || t.specifiers->is_friend)) {
    u.classes.checkDefaultedComparison(cx, f, cx.loc(t.extent));
    if (cx.failed())
      return false;
  }
  // Other files have the instances, too.
  const bool is_instance = (f.instance && !f.instance->is_explicit_specialization) ||
                           (f.parent && Classes::isInTemplate(*f.parent) && !f.instance);
  f.is_linkonce =
      u.options.lang.isCXX() && (f.is_inline || (is_instance && t.is_definition)) && f.linkage == Linkage::External;
  if (const FunctionTypeTree &type = *t.type->function; type.isNoexcept() && !f.type.isNoexcept())
    f.type = u.types.method(f.type, f.type->method_quals, f.type->ref_qualifier, true);

  // Default arguments come from all declarations; packs have none.
  size_t index = 0, num_packs = 0;
  for (const ParamTree *p : t.params) {
    if (p->is_pack && num_packs < f.packs.size()) {
      index += f.packs[num_packs++]->elements.size();
      continue;
    }
    if (p->style != InitStyle::None) {
      f.num_required = std::min<uint32_t>(f.num_required, index);
      break;
    }
    ++index;
  }
  if (u.options.lang.isCXX() && &t != f.tree && !f.tmpl && !f.instance && !is_instance && t.specifiers &&
      !errors.isQuiet() &&
      (!checkExceptions(cx, f, t) || !checkConstexpr(cx, f, t) || (t.is_defaulted && !checkDefaulted(cx, f))))
    return false;
  if (t.is_definition && !t.is_deleted && !t.is_defaulted) {
    f.loc = cx.loc(t.extent);
    f.is_defined = true;
    f.is_static_storage = f.linkage == Linkage::Internal;
    if (!f.has_no_variables && u.options.lang.isCXX())
      nameParameters(f, t);
  }
  f.merged = &t;
  return !errors.has_failed;
}

// The declaration with the body is none of those that `f` has.
bool Declarations::addDefinition(Fn &f, const FunctionTree &t, const Env *env) {
  const FunctionTree *const merged = f.merged;
  makeParameters(f);
  if (!merge(f, t, env, u.loud))
    return false;
  f.merged = merged;
  return true;
}

bool Declarations::update(Fn &f) {
  for (;;) {
    const FunctionTree *next = f.merged ? f.merged->next_declaration : f.tree;
    if (!next)
      return true;
    // typeof(f) f;
    f.merged = next;
    if (!u.options.lang.isCXX() && next != f.tree && !mergeType(f, *next, f.env, u.loud))
      return false;
    if (!merge(f, *next, f.env, u.loud))
      return false;
  }
}

//===----------------------------------------------------------------------===//
// Types of declarations
//===----------------------------------------------------------------------===//

bool Declarations::typed(Fn &f) {
  if (f.typed == State::Known || !f.tree)
    return f.typed = State::Known, true;
  if (f.typed != State::Unknown)
    return false;
  f.typed = State::InProgress;
  // An instance whose declaration makes no sense is none.
  Errors quiet(u);
  const auto *const cls = static_cast<const Class *>(f.parent);
  Errors &errors = (f.instance && f.instance->from) || (cls && cls->made_by_guide) ? quiet : u.loud;
  const FunctionTree &t = *f.tree;
  Cx cx = contextIn(u, t, f.env, nullptr, errors);
  cx.ignores_access = f.ignores_access;
  if (!cx.access_function)
    cx.access_function = &f;
  if (f.instance)
    cx.instance_depth = std::max(cx.instance_depth, f.instance->depth);
  auto fail = [&] {
    if (!errors.isQuiet() && f.function_kind != FunctionKind::Constructor && f.name)
      u.broken_classes.insert(f.name->name);
    return f.typed = State::Failed, false;
  };
  f.frame = createFrame(u, t, &f);
  std::vector<Variable *> params;
  std::vector<PackDecl *> packs;
  QualType type = u.options.lang.isCXX()
                      ? u.type_trees.ofFunction(cx, *t.type, *f.frame, /*is_declaration=*/true, params, packs)
                      : typeInC(cx, t, *f.frame, params);
  if (type && t.converted) {
    const QualType result = u.type_trees.of(cx, *t.converted);
    type = result ? u.types.method(u.types.function(result, type.raw()->params, true, false), type->method_quals,
                                   type->ref_qualifier, type.isNoexcept())
                  : QualType();
  }
  if (type && u.options.lang.isCXX() && !t.attributes.empty()) {
    Attributes attrs;
    u.type_trees.attributesOf(cx, t.attributes, attrs), type = u.type_trees.applyAttributes(cx, type, attrs, f.loc);
  }
  if (!type || errors.has_failed)
    return fail();
  if (f.function_kind == FunctionKind::Destructor && !f.parent && !t.qualified) {
    errors.report(f.loc, "destructor must be a non-static member function");
    return fail();
  }
  // [except.spec]
  if (f.function_kind == FunctionKind::Operator && f.op == Tok::Delete && !t.type->function->has_noexcept &&
      !t.type->function->may_throw && u.since(LangOptions::CXX11))
    type = u.types.method(type, type->method_quals, type->ref_qualifier, true);
  f.type = type;
  f.params = u.arena.copy(std::span<Variable *const>(params));
  f.packs = u.arena.copy(std::span<PackDecl *const>(packs));
  f.has_no_variables = params.empty() && !type->params.empty();
  while (f.num_required != type->params.size() && type->params[f.num_required]->kind != TypeKind::PackExpansion)
    ++f.num_required;
  f.requires_token = t.type->function->requires_clause ? t.base + t.type->function->requires_clause->extent.first : 0;
  f.is_exception_known = t.type->function->may_throw;
  f.has_deduced_result = u.init.containsAuto(type.element());
  f.typed = State::Known;
  if (!merge(f, t, f.env, errors) ||
      (u.options.lang.isCXX() && !(f.instance && f.instance->from) && !checkFunction(cx, f)))
    return fail();
  f.special = Classes::specialMember(f);
  if (f.function_kind == FunctionKind::Constructor && f.num_required <= 1 && !type->params.empty() &&
      type->params[0]->isRecord() && type->params[0]->record == f.parent && !(f.instance && f.instance->from)) {
    errors.report(f.loc, "copy constructor must pass its first argument by reference");
    return fail();
  }
  if (f.name)
    if (const uint16_t id = f.name->builtin; id && u.options.builtin && f.is_extern_c &&
                                             builtinInfo(id).name == f.name->name && *builtinInfo(id).type &&
                                             u.builtins.isCompatibleBuiltin(f.type, id)) {
      f.builtin = id;
      f.attrs.is_noreturn |= isNoReturn(Builtin(id));
      // "double ceil();" declares it with the parameters that are known, a definition has its own.
      if (!f.type->has_prototype && !t.is_definition)
        if (const QualType own = u.types.composite(f.type, u.builtins.builtinType(builtinInfo(id))))
          f.type = own;
    }
  if (!update(f))
    return fail();
  if (f.parent)
    u.templates.noteOtherFile(f);
  return true;
}

bool Declarations::typed(Var &v) {
  if (v.typed == State::Known || !v.tree)
    return v.typed = State::Known, true;
  if (v.typed != State::Unknown)
    return false;
  v.typed = State::InProgress;
  Errors quiet(u);
  Errors &errors = v.instance && v.instance->from ? quiet : u.loud;
  const VariableTree &t = *v.tree;
  const Specifiers &spec = *t.specifiers;
  Scratch scratch;
  Cx cx = contextIn(u, t, v.env, &scratch.state, errors);
  cx.ignores_access = v.ignores_access;
  auto fail = [&] { return v.typed = State::Failed, false; };
  QualType type = u.type_trees.of(cx, *t.type);
  Attributes attrs;
  if (type)
    u.type_trees.attributesOf(cx, t.attributes, attrs), type = u.type_trees.applyAttributes(cx, type, attrs, v.loc);
  if (!type || errors.has_failed)
    return fail();
  if (spec.is_constexpr)
    type = u.types.qualified(type, QualType::Const);
  if (type->isVoid() && (u.options.lang.isCXX() || spec.storage != Storage::Extern)) {
    if (hasError(t.init))
      cx.errors->silence();
    else
      cx.fail(v.loc, "variable has incomplete type 'void'");
    return fail();
  }
  if (t.style == InitStyle::None && !v.instance && (spec.storage == Storage::Extern || classOf(v.scope)) &&
      !t.qualified && (Nodes::isTemplateName(type) || u.init.containsAuto(type))) {
    std::string words = u.print(type);
    if (words.ends_with("<>"))
      words.resize(words.size() - 2);
    cx.fail(v.loc, "declaration of variable '" + std::string(v.name->name) + "' with deduced type '" + words +
                       "' requires an initializer");
    return fail();
  }
  v.type = type;
  if (!u.type_trees.checkAlignas(cx, attrs, type))
    return fail();
  if (const Class *c = classOf(v.scope)) {
    v.linkage = c->linkage, v.attrs.visibility = c->visibility;
  } else {
    const bool is_const = !type->isReference() && Classes::isTopConst(type) && !type.isVolatile();
    const bool is_internal =
        spec.storage == Storage::Static || (Classes::isInternalScope(v.scope) && !spec.is_extern_c) ||
        (u.options.lang.isCXX() && is_const && !v.tmpl && spec.storage != Storage::Extern && !spec.is_inline);
    v.linkage = is_internal ? Linkage::Internal : Linkage::External;
    v.attrs.visibility = is_internal ? 0 : t.visibility;
    v.is_extern_c = spec.is_extern_c && !is_internal;
  }
  v.typed = State::Known;
  u.emission.setThread(v, spec);
  if ((v.is_static_member && !v.instance && !checkStaticMember(cx, v)) || !merge(v, t, errors))
    return fail();
  // The type in the definition of a static member can need the complete class.
  if (const Class *c = classOf(v.scope); !(c && c->is_being_defined) && !update(v))
    return fail();
  // The initializer in the class has the rest of the type.
  if (v.is_static_member && !v.instance && t.style != InitStyle::None && !isOpen(v.env) &&
      (u.init.containsAuto(type) || (type->isArray() && type->is_unbounded)))
    return initialize(v) || fail();
  return true;
}

bool Declarations::merge(Var &v, const VariableTree &t, Errors &errors) {
  Scratch scratch;
  const Cx cx = contextIn(u, t, v.env, &scratch.state, errors);
  const Specifiers &spec = *t.specifiers;
  Attributes attrs;
  u.type_trees.attributesOf(cx, t.attributes, attrs);
  if (!t.asm_name.empty())
    attrs.asm_name = t.asm_name;
  // The type of a hidden one is from a block.
  if ((&t != v.tree || v.is_hidden) && u.options.lang.isCXX()) {
    QualType type = u.type_trees.of(cx, *t.type);
    if (type)
      type = u.type_trees.applyAttributes(cx, type, attrs, v.loc);
    if (!type || errors.has_failed)
      return false;
    if (spec.is_constexpr)
      type = u.types.qualified(type, QualType::Const);
    if (u.init.containsAuto(v.type)) {
      if (!u.init.containsAuto(type))
        v.type = type;
    } else if (!u.init.containsAuto(type)) {
      const QualType composite = u.types.composite(v.type, type);
      const QualType in_block = v.block_type && !u.types.composite(v.block_type, type) ? v.block_type : QualType();
      if (!composite || in_block || !u.overloading.isSame(elementOf(v.type), elementOf(type)))
        return cx.failTo(cx.loc(t.extent),
                         (spec.storage != Storage::Extern ? "redefinition of '" : "redeclaration of '") +
                             std::string(t.name->name) + "' with a different type: '" + u.print(type) + "' vs '" +
                             u.print(in_block ? in_block : v.type) + "'");
      v.type = composite;
    }
    if (&t != v.tree && !v.is_static_member && !v.is_hidden) {
      const SourceLoc loc = cx.loc(t.extent);
      const std::string name(t.name->name);
      if (spec.storage == Storage::None && v.tree->specifiers->storage == Storage::Static)
        return cx.failTo(loc, "non-static declaration of '" + name + "' follows static declaration");
      const bool is_external = v.linkage == Linkage::External;
      if (is_external && spec.storage == Storage::Static)
        return cx.failTo(loc, "static declaration of '" + name + "' follows non-static declaration");
      if (is_external && spec.is_extern_c && !v.is_extern_c)
        return cx.failTo(loc, "declaration of '" + name + "' has a different language linkage");
    }
  }
  attrs.align = std::max(attrs.align, v.attrs.align);
  const SourceLoc loc = cx.loc(t.extent);
  checkAsmName(cx, v, attrs, loc);
  if (!mergeAttributes(u, cx, v, attrs, t.attributes, loc))
    return false;
  v.is_inline |= spec.is_inline || (v.is_static_member && spec.is_constexpr && u.since(LangOptions::CXX17));
  v.is_constexpr |= spec.is_constexpr;
  const Class *const c = classOf(v.scope);
  // The definition of a member of a class template.
  const bool is_of_instance =
      c && t.qualified && !(v.instance && v.instance->is_explicit_specialization) && Classes::isInTemplate(*c);
  v.is_linkonce |= (v.is_inline || is_of_instance) && v.linkage == Linkage::External;
  // Other files may use the member, as the constexpr can be missing in the class, or they are C++14.
  if (t.qualified && v.is_static_member && v.is_constexpr && v.is_linkonce && !spec.is_inline && !is_of_instance)
    v.is_used = true;
  v.merged = &t;
  return !errors.has_failed;
}

bool Declarations::update(Var &v) {
  for (;;) {
    const VariableTree *next = v.merged ? v.merged->next_declaration : v.tree;
    if (!next)
      return true;
    v.merged = next;
    if (!u.options.lang.isCXX() && next != v.tree && !mergeType(v, *next, v.env, u.loud))
      return false;
    if (!merge(v, *next, u.loud))
      return false;
  }
}

bool Declarations::typed(Alias &a) {
  if (a.typed == State::Known || !a.tree)
    return a.typed = State::Known, true;
  if (a.typed != State::Unknown)
    return false;
  a.typed = State::InProgress;
  const TypedefTree &t = *a.tree;
  Errors quiet(u);
  const Class *const around = classOf(a.scope);
  const Cx cx = contextIn(u, t, a.env, nullptr, around && around->made_by_guide ? quiet : u.loud);
  Attributes attrs;
  QualType type = u.type_trees.of(cx, *t.type);
  if (type && !t.attributes.empty())
    type = u.type_trees.withAttributes(cx, type, t.attributes, attrs);
  a.type = type;
  a.typed = type ? State::Known : State::Failed;
  if (type && t.symbol && t.symbol->prev && !checkTypedef(cx, a))
    return a.typed = State::Failed, false;
  // typedef struct { } X; gives the class its name.
  if (type && t.unnamed && u.options.lang.isCXX() && !type.quals() && type.raw() == type->canonical) {
    auto name = [&](auto &tag) {
      // The next one without a name gets its number.
      if (tag.scope && !classOf(tag.scope) && tag.local_number + 1 == u.num_unnamed)
        --u.num_unnamed;
      tag.name = t.name, tag.local_number = 0;
    };
    if (type->isRecord() && !type->record->name && !type->record->is_lambda)
      name(*type->record);
    else if (type->isEnum() && !type->enumeration->name)
      name(*type->enumeration);
  }
  return bool(type);
}

bool Declarations::typed(Tmpl &t) { return u.templates.typed(t); }

//===----------------------------------------------------------------------===//
// Whether two declarations are of the same function
//===----------------------------------------------------------------------===//

bool Declarations::isSame(Fn &a, Fn &b) {
  if (!typed(a) || !typed(b) || !sameParams(a.type, b.type) ||
      a.attrs.rare->enable_if_hash != b.attrs.rare->enable_if_hash)
    return false;
  if (a.parent && (a.type->method_quals != b.type->method_quals || a.type->ref_qualifier != b.type->ref_qualifier))
    return false;
  if (a.function_kind == FunctionKind::Conversion && !u.overloading.isSame(a.type.element(), b.type.element()))
    return false;
  return isSameClause(a, b);
}

bool Declarations::isSameClause(Fn &a, Fn &b) {
  const ExprTree *const x = a.tree ? a.tree->type->function->requires_clause : nullptr;
  const ExprTree *const y = b.tree ? b.tree->type->function->requires_clause : nullptr;
  if (!x && !y)
    return true;
  Scratch s, r;
  Errors quiet;
  return u.templates.isSameConstraint(contextOf(a, s.state, quiet), x, contextOf(b, r.state, quiet), y);
}

bool Declarations::isSame(Tmpl &a, Tmpl &b) {
  return typed(a) && typed(b) && a.function && b.function &&
         isSame(static_cast<Fn &>(*a.function), static_cast<Fn &>(*b.function)) &&
         a.function->type.element()->canonical == b.function->type.element()->canonical &&
         u.templates.isSameParams(a, b);
}

bool Declarations::isSameFunction(const FunctionTree &a, const Env *a_env, const FunctionTree &b, const Env *b_env) {
  auto type_of = [&](const FunctionTree &t, const Env *env) {
    Errors quiet;
    const Cx cx = contextIn(u, t, env, nullptr, quiet);
    std::vector<Variable *> params;
    std::vector<PackDecl *> packs;
    Fn own;
    return u.type_trees.ofFunction(cx, *t.type, *createFrame(u, t, &own), /*is_declaration=*/true, params, packs);
  };
  const QualType x = type_of(a, a_env), y = type_of(b, b_env);
  return x && y && sameParams(x, y);
}

static const FunctionTree *patternOf(const DeclTree *t) {
  if (t && t->kind == DeclTreeKind::Template)
    t = as<TemplateTree>(t)->pattern;
  return t && t->kind == DeclTreeKind::Function ? as<FunctionTree>(t) : nullptr;
}

static bool mayBeSame(const FunctionTree &a, const FunctionTree &b) {
  return a.function_kind == b.function_kind && a.op == b.op && a.is_array_operator == b.is_array_operator &&
         mayHaveSameParams(a, b);
}

Symbol *Declarations::previous(const Scope &in, DeclTree &later) {
  const FunctionTree &t = *patternOf(&later);
  if (!u.options.lang.isCXX()) {
    Symbol *const s = in.find(t.name);
    return s && s->kind == SymbolKind::Function ? s : nullptr;
  }
  Decl *made = nullptr;
  Cx cx;
  Class *owner = nullptr;
  for (Symbol *s = in.find(t.name); s; s = s->prev) {
    const FunctionTree *old = s->tree && s->tree->kind == later.kind ? patternOf(s->tree) : nullptr;
    // The friends of a class template are others for each instance.
    if (!old || s->is_templated > later.is_templated || (s->is_hidden && s->is_templated) || !mayBeSame(*old, t))
      continue;
    if (!made) {
      if (t.owner)
        owner = u.lookup.classOfTree(cx, *t.owner);
      if (t.owner && !owner)
        return nullptr;
      const Env *env = owner ? owner->inner : nullptr;
      cx = contextIn(u, later, env, nullptr, u.loud);
      DeclScope *const scope = in.kind == Scope::Class ? &owner->members : u.lookup.scopeOf(&in);
      if (later.kind == DeclTreeKind::Template)
        made = &u.templates.templateFor(cx, *as<TemplateTree>(&later), env, scope);
      else
        made = createFunction(u, cx, const_cast<FunctionTree &>(t), env, scope);
    }
    Decl *d = u.lookup.entityOf(cx, *s, in.kind == Scope::Class ? owner : nullptr);
    if (!d || d->kind != made->kind)
      continue;
    if (d->kind == DeclKind::Function) {
      auto &f = static_cast<Fn &>(*d), &g = static_cast<Fn &>(*made);
      if (!typed(f)) {
        // The error is not in the later one.
        u.loud.goOn();
        continue;
      }
      if (isSame(f, g)) {
        Scratch scratch;
        checkSameResult(contextOf(g, scratch.state, u.loud), f, g);
        // The others are checked when they are merged.
        if (t.qualified && later.is_templated) {
          Scratch scratch;
          const Cx own = contextOf(g, scratch.state, u.loud);
          if (checkExceptions(own, f, t))
            checkConstexpr(own, f, t);
        }
        return s;
      }
      continue;
    }
    if (auto &a = static_cast<Tmpl &>(*d), &b = static_cast<Tmpl &>(*made); isSame(a, b)) {
      Scratch scratch;
      // In a class the condition is read later.
      if ((!t.owner || t.qualified) && !u.diags.sources.isSystem(b.loc))
        if (const Cx own = contextOf(static_cast<Fn &>(*b.function), scratch.state, u.loud);
            checkExceptions(own, static_cast<Fn &>(*a.function), t))
          checkConstexpr(own, static_cast<Fn &>(*a.function), t);
      return s;
    }
  }
  return nullptr;
}

//===----------------------------------------------------------------------===//
// Classes
//===----------------------------------------------------------------------===//

static void hideBase(Class &c) {
  if (!std::exchange(c.is_hidden_base, true))
    for (const BaseClass &b : c.bases)
      hideBase(static_cast<Class &>(*b.record));
}

bool Declarations::completeBases(Class &c) {
  if (c.bases_known == State::Known || !c.tree)
    return true;
  if (c.bases_known != State::Unknown || !u.templates.chooseDefinition(c))
    return false;
  const ClassTree *t = c.tree->definition;
  // The parser is still in front of the brace.
  if (!t || !t->inner)
    return false;
  c.bases_known = State::InProgress;
  Scratch scratch;
  Errors quiet;
  Cx cx = contextIn(u, *t, c.env, &scratch.state, c.made_by_guide ? quiet : u.loud);
  cx.access_class = &c;
  if (c.instance)
    cx.instance_depth = std::max(cx.instance_depth, c.instance->depth);
  std::vector<BaseClass> bases;
  const bool is_in_template = Classes::isInTemplate(c);
  auto add = [&](const Cx &cx, const BaseTree &b) {
    const SourceLoc loc = cx.loc(b.extent);
    const QualType type = u.type_trees.of(cx, *b.type);
    if (!type)
      return false;
    if (type->is_dependent && (c.is_open || isOpen(c.env)))
      return true;
    if (!type->isRecord())
      return cx.failTo(loc, "base specifier must name a class");
    Class &base = static_cast<Class &>(*type->record);
    if (base.is_union)
      return cx.failTo(loc, "unions cannot be base classes");
    if (!complete(base))
      return base.completed == State::Failed ? cx.followTo(loc, {})
                                             : cx.failTo(loc, "base class has incomplete type '" + u.print(type) + "'");
    if (base.is_final)
      return cx.failTo(loc, "base '" + u.print(type) + "' is marked 'final'");
    if (std::ranges::any_of(bases, [&](const BaseClass &o) { return o.record == &base; }))
      return cx.failTo(loc, "base class '" + u.print(type) + "' specified more than once as a direct base class");
    bases.push_back({&base, b.is_virtual, b.access, 0, is_in_template && b.type->mask});
    c.has_hidden_base |= b.access != Access::Public || base.has_hidden_base;
    if (b.access != Access::Public)
      hideBase(base);
    return true;
  };
  for (const BaseTree &b : t->bases) {
    const bool is_valid =
        b.is_expansion ? u.exprs.expand(cx, *b.type, [&](const Cx &one) { return add(one, b); }) : add(cx, b);
    // The class goes on without it.
    if (!is_valid && !cx.errors->goOn())
      return c.bases_known = State::Failed, false;
  }
  c.bases = u.arena.copy(std::span<const BaseClass>(bases));
  c.bases_known = State::Known;
  return true;
}

// Of a friend template.
bool Declarations::checkFriendParams(const Cx &cx, const FriendTree &t) {
  const DeclTree *d = t.type && t.type->kind == TypeTreeKind::Tag ? t.type->decl : t.decl;
  if (d && d->kind == DeclTreeKind::Class)
    d = as<ClassTree>(d)->tmpl;
  return !d || d->kind != DeclTreeKind::Template || u.templates.checkOuterParams(cx, as<TemplateTree>(d)->params);
}

// friend void f(A<T>); The function is another one for each instance, unless its type shows that it is not.
bool Declarations::addFriend(const Cx &cx, Class &c, const FriendTree &t, SmallVector<const Decl *> &friends) {
  if (!checkFriendParams(cx, t))
    return false;
  // template <class T> friend void A<T>::f(); or struct A<T>::B; The members of all instances.
  auto is_of_all = [&](const NameTree *n) {
    const NameTree *const scope = n ? n->scope() : nullptr;
    return scope && scope->symbol && scope->has_args && (scope->mask & ~UsesFrame & ~listsBelow(c.tree->depth));
  };
  auto add_of_all = [&](const NameTree &n, Identifier *name, const Extent &extent) {
    auto *member = u.create<UsingDecl>(DeclKind::Using, cx.loc(extent), name, {});
    member->target = u.lookup.entityOf(cx, *n.scope()->symbol, n.scope()->in());
    // In the class itself its name is that of the instance.
    if (member->target && member->target->kind == DeclKind::Record) {
      const auto &r = static_cast<const Class &>(*member->target);
      member->target = r.instance ? const_cast<Template *>(r.instance->from) : r.tmpl;
    }
    friends.push_back(member);
    return member->target != nullptr;
  };
  if (t.type) {
    const NameTree *const n = t.type->kind == TypeTreeKind::Name ? t.type->name : nullptr;
    if (is_of_all(n))
      return add_of_all(*n, n->id, t.type->extent);
    // In a template: template <class U> friend struct A<T>::B;
    if (n && n->scope() && n->has_template_keyword && !n->has_args) {
      Lookup::Found found;
      if (!u.lookup.find(cx, *n, found))
        return false;
      if (found.empty() || found[0]->kind != DeclKind::Template)
        return cx.failTo(cx.loc(n->extent),
                         "redefinition of '" + std::string(n->id->name) + "' as different kind of symbol");
      friends.push_back(found[0]);
      return true;
    }
    // That of a local class can declare one of the block, which comes later.
    if (Symbol *s = n ? n->symbol : nullptr; s && s->is_local && s->kind == SymbolKind::Class) {
      Scratch scratch;
      Cx around = cx;
      scratch.state.function = const_cast<Fn *>(static_cast<const Fn *>(c.function)), around.state = &scratch.state;
      if (!u.stmts.declareLocal(around, *s->tree))
        return false;
    }
    auto add = [&](const Cx &one) {
      const QualType type = u.type_trees.of(one, *t.type);
      if (type && type->isRecord())
        friends.push_back(type->record);
      return bool(type);
    };
    return t.is_expansion ? u.exprs.expand(cx, *t.type, add) : add(cx);
  }
  DeclTree &d = *t.decl;
  Symbol *const s = d.symbol;
  const FunctionTree *const f = patternOf(&d);
  // Known only here: friend void T::f();
  const bool is_member = f && f->qualified && f->qualified->isQualified();
  if (f && is_of_all(f->qualified))
    return add_of_all(*f->qualified, f->name, f->extent);
  auto no_match = [&](const DeclScope &scope) {
    const auto *const owner = scope.kind == DeclScope::Class ? static_cast<const Record *>(scope.owner) : nullptr;
    return cx.failTo(cx.loc(f->extent), "friend declaration of '" + std::string(f->name->name) +
                                            "' does not match any declaration in " +
                                            (owner         ? "'" + u.print(owner->type) + "'"
                                             : scope.owner ? "namespace '" + qualifiedName(*scope.owner) + "'"
                                                           : "the global namespace"));
  };
  // template <class T> friend void A<T>::B::f();
  const bool is_open = is_member && d.kind == DeclTreeKind::Template && f->qualified->scope() &&
                       f->qualified->scope()->mask & ~UsesFrame & ~listsBelow(c.tree->depth);
  if (!s && (!is_member || is_open))
    return true;
  if (!f) {
    // template <class T> template <class U> friend class A<T>::B; is a member of the class that is open.
    Class *const owner = s->scope && s->scope->kind == Scope::Class
                             ? u.lookup.classOfTree(cx, *as<ClassTree>(s->scope->owner))
                             : nullptr;
    if (s->kind == SymbolKind::Template && s->tree != &d) {
      // The first friend with an instance declares it, wherever it is written.
      if (s->is_hidden && !s->entity && as<TemplateTree>(s->tree)->depth)
        s->tree = &d;
      const Token *at = cx.base + d.extent.first;
      if (const std::string message =
              u.templates.differenceOf(as<TemplateTree>(s->tree)->params, as<TemplateTree>(&d)->params, at);
          !message.empty())
        return cx.failTo(at->loc, message);
    }
    if (Decl *tmpl = u.lookup.entityOf(cx, *s, owner))
      friends.push_back(tmpl);
    return true;
  }
  auto add = [&](Decl *e, const Decl *own) {
    friends.push_back(e);
    // One with a scope is found in that alone.
    if (!f->qualified)
      c.friend_functions.push_back(e);
    u.friend_owners.emplace(e, &c);
    if (e != own && f->is_definition)
      u.friend_definitions.emplace(e, own);
  };
  auto create_own = [&]() -> Tmpl & {
    return u.templates.templateFor(cx, *as<TemplateTree>(&d), c.inner, u.lookup.scopeOf(d.scope));
  };
  // The class that has the member can have this one as a friend.
  auto check_access = [&](const Decl &e, const Class *naming = nullptr) {
    if (!is_member || e.access == Access::Public || c.is_open)
      return;
    Attempt attempt(cx);
    attempt.cx.access_class = &c;
    if (!u.operators.checkAccess(attempt.cx, e, cx.loc(f->extent), naming))
      cx.failTo(cx.loc(f->extent), "friend function '" + u.operators.nameOf(e) + "' is a " +
                                       (e.access == Access::Protected ? "protected" : "private") + " member of '" +
                                       u.print(static_cast<const Record *>(e.scope->owner)->type) + "'");
  };
  const bool is_template = d.kind == DeclTreeKind::Template;
  const DepthMask constraints = Templates::maskOfConstraints(is_template ? as<TemplateTree>(&d) : nullptr, *f);
  // With a constraint on parameters around it, it is a function of this instance alone.
  const bool is_own = is_template ? (constraints & listsBelow(c.tree->depth)) != 0
                                  : d.is_templated && f->type->function->requires_clause;
  // Each instance of a class defines its friends.
  auto check_again = [&](Decl &known) {
    const auto [begin, end] = u.friend_owners.equal_range(&known);
    if (!f->is_definition || !d.is_templated ||
        (is_own && std::none_of(begin, end, [&](const auto &owner) { return owner.second == &c; })))
      return true;
    const bool is_defined = is_template ? u.templates.definitionOf(static_cast<const Tmpl &>(known)) != nullptr
                                        : static_cast<const Fn &>(known).tree &&
                                              (static_cast<const Fn &>(known).tree->is_definition ||
                                               u.templates.definitionOf(static_cast<const Fn &>(known)).tree);
    if (!is_defined && !u.friend_definitions.contains(&known))
      return true;
    add(&known, &known);
    return cx.failTo(cx.loc(f->extent), "redefinition of '" + u.operators.nameOf(known) + "'");
  };
  if (d.kind == DeclTreeKind::Template && (!is_member || is_open)) {
    if (!s->is_templated || s->tree != &d) {
      Decl *e = u.lookup.entityOf(cx, *s);
      if (!e)
        return false;
      if (!check_again(*e))
        return true;
      add(e, f->is_definition ? &create_own() : e);
      // An error in this declaration is none of the class.
      auto &known = static_cast<Tmpl &>(*e);
      if (const FunctionTree *old = patternOf(known.tree); old && !old->type->function->saysSame(*f->type->function))
        if (Tmpl &own = create_own(); typed(known) && typed(own))
          checkExceptions(static_cast<Fn &>(*known.function), static_cast<Fn &>(*own.function), *cx.errors);
      return true;
    }
    auto &own = create_own();
    own.is_hidden = true, own.order = s->order;
    Decl *known = findUnseen(own);
    for (Symbol *o = s->scope ? s->scope->find(s->name) : s; o && !known; o = o->prev)
      if (!o->is_templated && o->kind == SymbolKind::Template && (o->entity || o->order < s->order))
        if (Decl *e = u.lookup.entityOf(cx, *o);
            e && e->kind == DeclKind::Template && isSame(static_cast<Tmpl &>(*e), own))
          known = e;
    if (!known)
      u.unseen.emplace(own.name, &own);
    else if (!check_again(*known))
      return true;
    add(known ? known : &own, &own);
    return true;
  }
  if (f->qualified || !s->is_templated || s->tree != &d) {
    // It names what is there.
    DeclScope *scope = u.lookup.scopeOf(d.scope);
    if (QualType owner; is_member) {
      if (!u.lookup.scopeType(cx, *f->qualified, owner))
        return false;
      if (owner && !owner->isRecord())
        return true;
      const Symbol *const in = f->qualified->scope() ? f->qualified->scope()->symbol : nullptr;
      if (owner)
        scope = &static_cast<Class *>(owner->record)->members;
      else if (!in || in->kind == SymbolKind::Namespace)
        scope = u.lookup.scopeOf(in ? in->members() : &u.global);
    } else if (s->scope && s->scope->kind == Scope::Class) {
      Class *in = u.lookup.classOfTree(cx, *as<ClassTree>(s->scope->owner));
      if (!in)
        return true;
      scope = &in->members;
    }
    Lookup::Found found;
    if (d.kind == DeclTreeKind::Template) {
      if (!u.lookup.find(cx, *f->qualified, found, /*may_be_missing=*/true))
        return false;
      Tmpl &own = create_own();
      for (Decl *e : found)
        if (e = targetOf(e); e->kind == DeclKind::Template && isSame(static_cast<Tmpl &>(*e), own))
          return check_access(*e), add(e, e), true;
      // As clang does, one of a class template may name nothing.
      return d.is_templated || no_match(*scope);
    }
    Fn *own = createFunction(u, cx, const_cast<FunctionTree &>(*f), c.inner, scope);
    if (f->qualified ? !u.lookup.find(cx, *f->qualified, found, /*may_be_missing=*/!s)
                     : (u.lookup.add(cx, s, nullptr, found, true), false))
      return false;
    if (!typed(*own))
      return false;
    // No name finds an implicit destructor.
    if (own->parent && own->function_kind == FunctionKind::Destructor && found.empty() &&
        complete(static_cast<Class &>(*own->parent)))
      found.push_back(own->parent->destructor);
    const auto *const naming =
        is_member && scope->kind == DeclScope::Class ? static_cast<Class *>(scope->owner) : nullptr;
    for (Decl *e : found) {
      e = targetOf(e);
      if (e->kind == DeclKind::Function && isSame(static_cast<Fn &>(*e), *own)) {
        if (!check_again(*e))
          return true;
        check_access(*e, naming);
        add(e, own);
        if (f->is_definition)
          return addDefinition(static_cast<Fn &>(*e), *f, c.inner);
        // An error in this declaration is none of the class.
        auto &known = static_cast<Fn &>(*e);
        if (update(known) && (is_member || d.is_templated) && checkExceptions(known, *own, *cx.errors) && is_member)
          checkConstexpr(cx, known, *f);
        return true;
      }
    }
    std::vector<TemplateArg> args;
    if (f->qualified && f->qualified->has_args && !u.templates.argsOf(cx, f->qualified->args(), args))
      return false;
    for (Decl *e : found)
      if (e = targetOf(e); e->kind == DeclKind::Template)
        if (Fn *g = u.deduction.fromType(cx, static_cast<Tmpl &>(*e), args, own->type)) {
          check_access(*e, naming);
          friends.push_back(g->instance && g->instance->from ? static_cast<const Decl *>(g->instance->from) : g);
          return true;
        }
    if (!f->qualified || (!s && (f->qualified->mask & ~UsesFrame)))
      return true;
    return no_match(*scope);
  }
  DeclScope *const scope = u.lookup.scopeOf(d.scope);
  Fn *made = createFunction(u, cx, const_cast<FunctionTree &>(*f), c.inner, scope);
  made->is_hidden = true, made->order = s->order;
  if (!typed(*made))
    return false;
  Fn *known = is_own ? nullptr : static_cast<Fn *>(findUnseen(*made));
  if (is_own)
    for (Decl *e : c.friend_functions)
      if (e->kind == DeclKind::Function && e->name == made->name && isSame(static_cast<Fn &>(*e), *made))
        known = static_cast<Fn *>(e);
  for (Symbol *o = s->scope ? s->scope->find(s->name) : s; o && !known && !is_own; o = o->prev)
    if (!o->is_templated && o->kind == SymbolKind::Function && (o->entity || o->order < s->order))
      if (Decl *e = u.lookup.entityOf(cx, *o); e && isSame(static_cast<Fn &>(*e), *made))
        known = static_cast<Fn *>(e);
  if (!known) {
    u.unseen.emplace(made->name, made);
    add(made, made);
    return true;
  }
  if (!checkSameResult(cx, *known, *made))
    return false;
  if (!check_again(*known))
    return true;
  add(known, made);
  return !f->is_definition || known->is_defined || addDefinition(*known, *f, c.inner);
}

// Whether the class is the same without the member function.
static bool isPlain(const FunctionTree &f) {
  const Specifiers &s = *f.specifiers;
  return f.function_kind == FunctionKind::Plain && f.op != Tok::Equal && !s.is_virtual && !f.is_override &&
         !f.is_final && !f.is_defaulted && f.asm_name.empty() && f.attributes.empty() && s.attributes.empty();
}

// The names of the virtual functions of all bases.
static void addVirtualNames(const Record &r, std::vector<const Identifier *> &names) {
  for (const BaseClass &b : r.bases) {
    if (!b.record->is_dynamic)
      continue;
    for (const Function *f : b.record->virtual_functions)
      if (f->function_kind != FunctionKind::Destructor && std::ranges::find(names, f->name) == names.end())
        names.push_back(f->name);
    addVirtualNames(*b.record, names);
  }
}
static bool hasDefaultArgument(const FunctionTree &t) { return !t.params.empty() && !t.params.back()->init.empty(); }

bool Declarations::complete(Class &c) {
  if (c.is_complete || c.completed == State::Known || !c.tree)
    return c.is_complete;
  if (c.is_open || c.completed != State::Unknown || !u.templates.chooseDefinition(c))
    return false;
  ClassTree *const t = c.tree->definition;
  // A class in an instance has the depth of that.
  const Class *instance = &c;
  while (instance && !instance->instance)
    instance = classOf(instance->scope);
  if (instance && (instance->instance->depth > Templates::max_depth || u.isStackLow()))
    return c.completed = State::Failed, u.templates.failDepth(u.loud, c.loc);
  if (!t || !t->is_read)
    return false;
  if (!completeBases(c)) {
    if (c.bases_known == State::Failed)
      c.completed = State::Failed;
    return false;
  }
  c.completed = State::InProgress, c.is_being_defined = true;
  const Errors::Inner inner(u.loud);
  c.is_final = t->is_final, c.is_class_keyword = t->key == Tok::Class;
  Scratch scratch;
  Cx cx = contextOf(c, scratch.state, u.loud);
  if (c.instance)
    cx.instance_depth = std::max(cx.instance_depth, c.instance->depth);
  Attributes attrs;
  u.type_trees.attributesOf(cx, t->attributes, attrs);
  if (!attrs.abi_tags.empty())
    c.abi_tags = attrs.abi_tags;
  c.is_not_instantiated |= attrs.is_not_instantiated;
  if (attrs.visibility)
    c.visibility = attrs.visibility, c.own_visibility = attrs.own_visibility;

  const bool is_in_template = Classes::isInTemplate(c);
  std::vector<Field *> fields;
  std::vector<Fn *> functions;
  SmallVector<const Decl *> friends;
  auto fail = [&] {
    c.is_being_defined = false, c.completed = State::Failed;
    return false;
  };
  // Without a member that has an error the class goes on. False if that was the last one to look for.
  auto go_on = [&] {
    if (c.name && u.hasErrors())
      u.broken_classes.insert(c.name->name), t->has_broken_member = true;
    return cx.errors->goOn();
  };
  // Then only what names a plain function needs it.
  const bool skips_plain = u.waitsAt(cx.loc(t->extent));
  // These may override something without a word.
  std::vector<const Identifier *> virtual_names;
  if (skips_plain && t->inner) {
    addVirtualNames(c, virtual_names);
    for (const Identifier *name : virtual_names)
      t->inner->find(name);
    if (!virtual_names.empty())
      u.joinMembers(*t);
  }
  for (DeclTree *m : t->members) {
    if (cx.failed() && !go_on())
      return fail();
    if (skips_plain && m->kind == DeclTreeKind::Function && isPlain(*as<FunctionTree>(m)) &&
        std::ranges::find(virtual_names, m->name) == virtual_names.end())
      continue;
    if (m->kind == DeclTreeKind::Friend) {
      if (!addFriend(cx, c, *as<FriendTree>(m), friends))
        go_on();
      continue;
    }
    if (m->kind == DeclTreeKind::StaticAssert) {
      if (!u.stmts.staticAssert(cx, *as<StaticAssertTree>(m)))
        go_on();
      continue;
    }
    if (m->kind == DeclTreeKind::Using) {
      const auto &use = *as<UsingTree>(m);
      const bool is_constructor = use.target->function_kind == FunctionKind::Constructor;
      if (!is_constructor && u.diags.sources.isSystem(cx.loc(m->extent)))
        continue;
      auto inherit = [&](const Cx &one) {
        QualType type;
        if (!u.lookup.scopeType(one, *use.target, type) || !checkUsing(one, c, use, type))
          return false;
        return !is_constructor || !type || !type->isRecord() ||
               u.classes.inheritConstructors(one, c, static_cast<Class &>(*type->record), one.loc(m->extent));
      };
      if ((use.is_expansion ? !u.exprs.expand(cx, *use.target, inherit) : !inherit(cx)) ||
          (!is_constructor && is_in_template && !c.is_open && !checkUsingInInstance(cx, c, use)))
        go_on();
      continue;
    }
    if (m->kind == DeclTreeKind::Template && is_in_template && !c.is_open &&
        !u.templates.checkOuterParams(cx, as<TemplateTree>(m)->params))
      go_on();
    if (!m->symbol || m->kind == DeclTreeKind::Template)
      continue;
    // The member that this declares, and not a class of somewhere else.
    if (!m->symbol->scope || m->symbol->scope->owner != t)
      continue;
    Decl *d = u.lookup.memberAt(c, *m->symbol);
    if (!d) {
      if (!cx.failed() && !u.hasErrors())
        cx.fail(cx.loc(m->extent), "a member of '" + u.print(c.type) + "' has an error");
      continue;
    }
    switch (d->kind) {
    case DeclKind::Field:
      // Its type can name something with an error.
      if (!d->type->is_dependent || c.is_open) {
        fields.push_back(static_cast<Field *>(d));
        // The type of a member function can name what is in it.
        if (fields.back()->is_anonymous)
          c.fields = u.arena.copy(std::span<Field *const>(fields));
      } else
        cx.errors->silence();
      if (!is_in_template && static_cast<FieldDecl *>(d)->tree->style != InitStyle::None)
        u.unchecked.push_back(d);
      break;
    case DeclKind::Function: {
      auto &f = static_cast<Fn &>(*d);
      if (!typed(f))
        continue;
      if ((m->symbol->prev && !is_in_template && !checkOverload(cx, c, f, *m->symbol)) ||
          (f.is_defaulted && !checkDefaulted(cx, f)))
        continue;
      if (f.function_kind == FunctionKind::Destructor)
        c.destructor = &f;
      if (!f.is_static_member)
        functions.push_back(&f);
      if (as<FunctionTree>(m)->is_definition && !f.is_defaulted && !f.is_deleted) {
        if (!f.attrs.rare->asm_name.empty())
          u.unit.definitions.push_back(&f);
        if (f.attrs.used && !c.instance)
          u.client.first_uses.push_back(&f);
        if (!is_in_template)
          u.unchecked.push_back(&f);
      } else if (!is_in_template && hasDefaultArgument(*as<FunctionTree>(m))) {
        u.unchecked.push_back(&f);
      }
      break;
    }
    case DeclKind::Variable: {
      auto &v = static_cast<Var &>(*d);
      if (!typed(v))
        continue;
      // An instance of the class has the initializers of its variables that are not inline.
      if (v.tree->style != InitStyle::None && (!is_in_template || (!v.is_inline && !c.made_by_guide)))
        u.unchecked.push_back(&v);
      // Its initializer runs even if nothing uses it.
      if (v.is_inline && !v.is_constexpr && !(v.type.isConst() && v.type->isArithmetic()) && !is_in_template)
        u.client.first_uses.push_back(&v);
      break;
    }
    case DeclKind::Record:
      if (!is_in_template && as<ClassTree>(m)->is_definition)
        complete(static_cast<Class &>(*d));
      break;
    case DeclKind::Enum:
      if (!is_in_template && as<EnumTree>(m)->is_definition)
        complete(static_cast<EnumDecl &>(*d));
      break;
    case DeclKind::Typedef:
      if (!is_in_template || as<TypedefTree>(m)->unnamed)
        typed(static_cast<Alias &>(*d));
      break;
    default:
      break;
    }
  }
  c.friends = u.arena.copy(std::span<const Decl *const>(friends));
  c.is_being_defined = false;
  if (!is_in_template)
    declareSpecializations(c);
  if ((cx.failed() && !go_on()) || !(u.options.lang.isCXX() ? u.classes.finish(cx, c, fields, functions, attrs)
                                                            : u.classes.finishC(cx, c, fields, attrs)))
    return fail();
  if (attrs.transparent_union && c.is_union)
    c.is_transparent_union = true;
  c.may_alias |= attrs.may_alias;
  c.completed = State::Known;
  if (!checkRepeated(cx, c, t->repeated))
    return fail();
  return c.is_complete;
}

// Why an enumeration with the underlying type `old` cannot be declared again with `given`, or "".
std::string Declarations::underlyingError(QualType given, QualType old) {
  if (!given || !old || given->is_dependent)
    return {};
  if (!given->isBuiltinInteger())
    return "non-integral type '" + u.print(given) + "' is an invalid underlying type";
  return old->is_dependent || given->canonical == old->canonical
             ? ""
             : "enumeration redeclared with different underlying type '" + u.print(given) + "' (was '" + u.print(old) +
                   "')";
}

bool Declarations::complete(EnumDecl &e) {
  if (e.completed == State::Known || !e.tree)
    return true;
  if (e.completed != State::Unknown)
    return false;
  u.readDefinitions(e.tree);
  const EnumTree *const t = e.tree->definition;
  // The parser is still in it.
  if (!t || (t->enumerators.empty() && t->inner && t->inner->count))
    return false;
  if (u.isStackLow())
    return u.templates.failDepth(u.loud, e.loc);
  e.completed = State::InProgress;
  e.is_defined = true;
  e.slots = u.arena.array<Decl *>(t->enumerators.size());
  Scratch scratch;
  const Cx cx = contextIn(u, *t, e.env, &scratch.state, u.loud);
  Attributes attrs;
  u.type_trees.attributesOf(cx, t->attributes, attrs);
  if (!u.options.lang.isCXX())
    return completeC(cx, e, *t, attrs);
  if (t != e.tree && e.is_fixed && t->underlying && (t->underlying->mask || e.tree->underlying->mask))
    if (const std::string message = underlyingError(u.type_trees.of(cx, *t->underlying), e.underlying);
        !message.empty())
      return cx.fail(cx.loc(t->extent), message), e.completed = State::Failed, false;
  const QualType fixed = e.is_fixed ? e.underlying : QualType();
  __int128 value = -1, min = 0, max = 0;
  std::vector<EnumConstant *> constants;
  QualType type = fixed ? fixed : u.types.intType();
  auto fail = [&](SourceLoc loc, std::string message) {
    if (!cx.failed())
      cx.fail(loc, std::move(message));
    for (EnumConstant *c : constants)
      c->type = e.type;
    return e.completed = State::Failed, false;
  };
  for (const EnumeratorTree *k : t->enumerators) {
    const SourceLoc loc = cx.loc(k->extent);
    const std::string name(k->name->name);
    ++value;
    // As for clang, one with an error has the value behind the one before it.
    if (k->value && Expressions::isDependent(cx, k->value->mask)) {
      value = k->value->mask & HasError ? value : 0;
    } else if (k->value) {
      const SourceLoc at = cx.loc(k->value->extent);
      const NodeId whole = u.exprs.check(cx, *k->value);
      const QualType from = whole == Bad ? QualType() : cx.typeOf(whole);
      NodeId n = whole;
      if (fixed && from && from->isReal() && !from->isInteger())
        n = cx.fail(at, "conversion from '" + u.print(from) + "' to '" + u.print(fixed) +
                            "' is not allowed in a converted constant expression");
      else if (n != Bad)
        n = fixed ? u.init.convertCopy(cx, fixed, n, "converting to", at) : u.operators.contextualInteger(cx, n);
      if (__int128 known = 0, given = 0; n != Bad && u.constants.constantInteger(cx, n, known)) {
        value = known;
        if (fixed && from->isInteger() && u.since(LangOptions::CXX11) && !u.options.narrowing &&
            u.constants.constantInteger(cx, whole, given) && given != known)
          n = cx.fail(at, "enumerator value evaluates to " + std::to_string((long long)given) +
                              ", which cannot be narrowed to type '" + u.print(fixed) + "'");
      } else if (n != Bad) {
        u.constants.failTo(cx, at,
                           fixed ? "enumerator value is not a constant expression"
                                 : "expression is not an integral constant expression");
        n = Bad;
      }
      if (n == Bad && !cx.errors->goOn())
        return fail(loc, "enumerator value for '" + name + "' is not an integer constant");
      if (n != Bad && !fixed)
        type = cx.typeOf(n)->isEnum() || cx.typeOf(n)->isBool() ? u.types.intType() : cx.typeOf(n);
    } else if (!fixed && value > INT32_MAX) {
      const bool is_unsigned = !isSigned(type);
      type = u.types.get(value <= UINT32_MAX && is_unsigned ? TypeKind::UInt
                         : value > INT64_MAX                ? TypeKind::ULong
                                                            : TypeKind::Long);
    } else if (fixed && !fixed->is_dependent && __int128(wrap(value, fixed)) != value) {
      cx.fail(loc, "enumerator value " + std::to_string((long long)value) +
                       " is not representable in the underlying type '" + u.print(fixed) + "'");
      if (!cx.errors->goOn())
        return fail(loc, {});
      value = wrap(value, fixed);
    }
    min = std::min(min, value), max = std::max(max, value);
    auto *c = u.create<EnumConstant>(DeclKind::EnumConstant, loc, k->name, type);
    c->value = value;
    c->scope = e.is_scoped ? &e.members : e.scope;
    c->access = e.is_scoped ? Access::Public : e.access;
    constants.push_back(c);
    e.slots[k->index] = c;
  }
  if (!fixed) {
    TypeKind kind = min < 0 ? (min >= INT32_MIN && max <= INT32_MAX ? TypeKind::Int : TypeKind::Long)
                            : (max <= UINT32_MAX ? TypeKind::UInt : TypeKind::ULong);
    if (attrs.packed)
      kind = min < 0 ? (min >= -128 && max <= 127       ? TypeKind::SChar
                        : min >= -32768 && max <= 32767 ? TypeKind::Short
                                                        : kind)
                     : (max <= 255     ? TypeKind::UChar
                        : max <= 65535 ? TypeKind::UShort
                                       : kind);
    e.underlying = u.types.get(kind);
    // An unsigned type only holds values that a signed one has as well: then that is what it is promoted to.
    const TypeKind promoted = kind < TypeKind::Int || (kind == TypeKind::UInt && max <= INT32_MAX) ? TypeKind::Int
                              : kind == TypeKind::ULong && max <= INT64_MAX                        ? TypeKind::Long
                                                                                                   : kind;
    e.promoted = u.types.get(promoted);
  }
  for (EnumConstant *c : constants)
    c->type = e.type;
  e.is_complete = true;
  e.constants = u.arena.copy(std::span<const EnumConstant *const>(constants.data(), constants.size()));
  e.completed = State::Known;
  return true;
}

bool Declarations::completeC(const Cx &cx, EnumDecl &e, const EnumTree &t, const Attributes &attrs) {
  const QualType fixed = e.is_fixed ? e.underlying : QualType();
  __int128 value = -1, min = 0, max = 0;
  std::vector<EnumConstant *> constants;
  QualType type = fixed ? e.type : u.types.intType();
  for (const EnumeratorTree *k : t.enumerators) {
    const SourceLoc loc = cx.loc(k->extent);
    ++value;
    if (k->value) {
      const NodeId n = u.nodes.rvalue(cx, u.exprs.check(cx, *k->value));
      ConstantValue v;
      if (n == Bad || k->value->mask & HasError)
        return e.completed = State::Failed, false;
      if (!cx.typeOf(n)->isInteger() || !u.constants.foldInteger(cx, n, v)) {
        cx.fail(loc, "the value of '" + std::string(k->name->name) + "' is not an integer constant expression");
        return e.completed = State::Failed, false;
      }
      value = v.bits;
      // Until the end the constant has the type of the expression, or int if that holds it.
      if (!fixed)
        type = value >= INT32_MIN && value <= INT32_MAX ? u.types.intType() : cx.typeOf(n);
    } else if (!fixed && __int128(wrap(value, type)) != value) {
      type = u.types.get(isSigned(type) && value <= INT64_MAX ? TypeKind::Long : TypeKind::ULong);
    }
    min = std::min(min, value), max = std::max(max, value);
    auto *c = u.create<EnumConstant>(DeclKind::EnumConstant, loc, k->name, type);
    c->value = value, c->scope = e.scope;
    constants.push_back(c);
    e.slots[k->index] = c;
  }
  if (!fixed) {
    TypeKind kind = min < 0 ? (min >= INT32_MIN && max <= INT32_MAX ? TypeKind::Int : TypeKind::Long)
                            : (max <= UINT32_MAX ? TypeKind::UInt : TypeKind::ULong);
    if (attrs.packed)
      kind = min < 0 ? (min >= -128 && max <= 127       ? TypeKind::SChar
                        : min >= -32768 && max <= 32767 ? TypeKind::Short
                                                        : kind)
                     : (max <= 255     ? TypeKind::UChar
                        : max <= 65535 ? TypeKind::UShort
                                       : kind);
    e.underlying = u.types.get(kind);
    Attributes own = attrs;
    if (!attrs.mode.empty())
      e.underlying = u.type_trees.applyAttributes(cx, e.underlying, own, e.loc);
    // Constants that do not all fit in int have the type of the enumeration.
    if (min < INT32_MIN || max > INT32_MAX)
      for (EnumConstant *c : constants)
        c->type = u.options.lang.standard == LangOptions::C23 ? e.type : u.types.get(kind);
  }
  e.is_complete = true;
  e.constants = u.arena.copy(std::span<const EnumConstant *const>(constants.data(), constants.size()));
  e.completed = State::Known;
  return checkRepeated(cx, e, t.repeated);
}

//===----------------------------------------------------------------------===//
// Bodies and initializers
//===----------------------------------------------------------------------===//

void Declarations::checkPattern(FunctionTree &t) {
  Symbol *const s = t.symbol;
  if (!s || !s->scope || t.is_checked || u.diags.sources.isSystem(u.tokens[t.base + t.extent.at].loc))
    return;
  Cx cx;
  cx.errors = &u.loud, cx.base = &u.tokens[t.base];
  Decl *d = nullptr;
  if (s->scope->kind == Scope::Class) {
    Class *const c = u.lookup.classOfTree(cx, *as<ClassTree>(s->scope->owner));
    d = c ? u.lookup.memberAt(*c, *s) : nullptr;
  } else if (s->scope->kind == Scope::Namespace && !s->is_templated) {
    d = u.lookup.entityOf(cx, *s);
  }
  if (d && d->kind == DeclKind::Template)
    d = u.templates.typed(static_cast<Tmpl &>(*d)) ? static_cast<Tmpl &>(*d).function : nullptr;
  if (!d || d->kind != DeclKind::Function || !typed(static_cast<Fn &>(*d)) ||
      static_cast<Fn &>(*d).checked != State::Unknown)
    return;
  checkBody(static_cast<Fn &>(*d), /*is_pattern=*/true);
}

// Whether the type of a member is being found: members behind it, as a static_assert, may need that type.
static bool isTypingMember(const Class &c) {
  return c.completed == State::Unknown && std::ranges::any_of(c.slots, [](const Decl *d) {
           return d && ((d->kind == DeclKind::Typedef && static_cast<const Alias *>(d)->typed == State::InProgress) ||
                        (d->kind == DeclKind::Variable && static_cast<const Var *>(d)->typed == State::InProgress) ||
                        (d->kind == DeclKind::Function && static_cast<const Fn *>(d)->typed == State::InProgress));
         });
}

void Declarations::completeUnlessTyping(Class &c) {
  if (!isTypingMember(c))
    complete(c);
}

bool Declarations::checkBody(Fn &f, bool is_pattern) {
  if (f.checked == State::Known)
    return true;
  if (u.isStackLow())
    return u.templates.failDepth(u.loud, f.loc);
  u.readDefinitions(f.tree);
  if (f.checked != State::Unknown || !typed(f) || (f.tree && !f.is_condition && !update(f)))
    return false;
  // A constraint in the class can need the function.
  if (f.parent && !f.is_condition && !(is_pattern && static_cast<Class *>(f.parent)->is_open) &&
      !isTypingMember(static_cast<Class &>(*f.parent)) && !complete(static_cast<Class &>(*f.parent)) &&
      !f.parent->is_complete && !f.parent->is_lambda &&
      !(static_cast<Class *>(f.parent)->completed == State::InProgress && static_cast<Class *>(f.parent)->env))
    return false;
  if (f.checked != State::Unknown)
    return f.checked == State::Known;
  if (f.is_deleted)
    return false;
  if (f.is_defaulted || f.inherited || (!f.tree && f.parent && f.parent->is_lambda))
    return u.classes.synthesizeBody(f) && (u.checkUnused(f), true);
  const auto [t, env] = u.templates.definitionOf(f);
  if (!t)
    return false;
  const Unit::BodyReader reader(u, *t, is_pattern);
  if (!t->body)
    return false;
  if (f.attrs.needs_extension) {
    u.loud.unsupported(f.loc, "attribute 'target'");
    return false;
  }
  if (!f.is_defined && !addDefinition(f, *t, env))
    return false;
  f.checked = State::InProgress;
  f.is_body_parsed = f.is_body_pending = true;
  const Errors::Inner inner(u.loud);
  auto body = std::make_unique<Body>();
  BodyState state{*body, &f};
  Frame *const frame = createFrame(u, *t, &f);
  if (f.is_condition)
    frame->tree = f.condition_of;
  const Cx outer = contextOf(f, t, env, frame, state, u.loud);
  Cx cx = outer;
  cx.is_discarded = is_pattern;
  if (t->order)
    cx.order = t->order;
  f.body_loc = cx.loc(t->body->extent);
  // Most tokens have less than one node.
  body->nodes.reserve((t->body->extent.last - t->body->extent.first) * 3 / 4 + 16);
  if (body->scopes.empty())
    body->scopes.push({0, 0});
  const bool is_ready = cx.instance_depth > Templates::max_depth
                            ? (u.templates.failDepth(u.loud, f.loc), false)
                            : u.options.lang.isCXX() || parametersInC(cx, f, *t, *frame);
  const NodeId root = is_ready ? u.stmts.functionBody(cx, f, *t) : Bad;
  for (const auto &[v, type] : std::views::reverse(state.outside_bounds))
    v->type = type;
  f.is_body_pending = false;
  f.checked = root == Bad ? State::Failed : State::Known;
  if (root == Bad)
    return false;
  if (is_pattern)
    return true;
  t->is_checked = !state.has_discarded;
  f.body = body.release();
  u.checkUnused(f);
  return true;
}

bool Declarations::result(Fn &f, const Cx &cx, SourceLoc loc) {
  if (!typed(f))
    return false;
  if (!f.has_deduced_result || !u.init.containsAuto(f.type.element()))
    return true;
  if (!f.is_body_pending)
    checkBody(f);
  if (f.checked == State::Failed)
    cx.follow(loc, "function '" + u.operators.nameOf(f) + "' has an error");
  else if (u.init.containsAuto(f.type.element()) && !cx.failed())
    cx.fail(loc,
            "function '" + u.operators.nameOf(f) + "' with deduced return type cannot be used before it is defined");
  return !u.init.containsAuto(f.type.element());
}

bool Declarations::isNoexcept(const Function &function) {
  Fn &f = static_cast<Fn &>(const_cast<Function &>(function));
  if (!typed(f))
    return false;
  if (f.type.isNoexcept() || f.attrs.nothrow)
    return true;
  const FunctionTree *t = f.inherited ? nullptr : f.tree;
  while (t && !t->type->function->noexcept_value)
    t = t->next_declaration;
  if (!t || f.exception_known != State::Unknown)
    return u.classes.isImplicitNoexcept(f);
  if (u.isStackLow())
    return u.templates.failDepth(u.loud, f.loc);
  f.exception_known = State::InProgress, f.is_exception_known = true;
  u.classes.createThis(f);
  Scratch scratch;
  scratch.state.function = &f;
  const Cx cx = contextOf(f, t, f.env, frameFor(f, *t), scratch.state, u.loud).unevaluated();
  const ExprTree &condition = *t->type->function->noexcept_value;
  const std::optional<bool> value =
      Expressions::isDependent(cx, condition.mask) ? std::optional(false) : u.exprs.condition(cx, condition);
  f.exception_known = value ? State::Known : State::Failed;
  if (value && *value)
    f.type = u.types.method(f.type, f.type->method_quals, f.type->ref_qualifier, true);
  return value && *value;
}

QualType Declarations::typeOf(const Function &f) {
  if (u.types.has_noexcept_types && Classes::hasOpenNoexcept(f))
    isNoexcept(f);
  return f.type;
}

// The frame in which the names of a declaration are those of the parameters of the function.
Frame *Declarations::frameFor(Fn &f, const FunctionTree &t) {
  if (f.frame && f.frame->tree == &t)
    return f.frame;
  makeParameters(f);
  Frame *const frame = createFrame(u, t, &f);
  size_t index = 0, num_packs = 0;
  for (const ParamTree *p : t.params) {
    Decl *d = nullptr;
    if (p->is_pack && num_packs < f.packs.size()) {
      index += f.packs[num_packs]->elements.size();
      d = f.packs[num_packs++];
    } else if (index < f.params.size()) {
      d = f.params[index++];
    }
    if (p->symbol)
      frame->slots[p->symbol->slot] = d;
  }
  return frame;
}

NodeId Declarations::defaultArgument(const Cx &outer, Fn &f, size_t param, SourceLoc loc) {
  if (f.inherited)
    return defaultArgument(outer, static_cast<Fn &>(*f.inherited), param, loc);
  makeParameters(f);
  Variable &p = *f.params[param];
  // The number of its declaration: packs in front of it have several parameters.
  size_t index = 0, number = 0;
  if (f.tree && f.tree->type->function->named)
    number = param;
  else if (f.tree)
    for (size_t num_packs = 0; number != f.tree->params.size(); ++number) {
      const bool is_pack = f.tree->params[number]->is_pack && num_packs < f.packs.size();
      if (!is_pack && index == param)
        break;
      index += is_pack ? f.packs[num_packs++]->elements.size() : 1;
    }
  const FunctionTree *t = f.tree;
  while (t && (number >= t->params.size() || t->params[number]->style == InitStyle::None))
    t = t->next_declaration;
  if (!t && f.primary)
    return defaultArgument(outer, const_cast<Fn &>(*f.primary), param, loc);
  if (!t)
    return outer.fail(loc, "missing argument");
  const ParamTree &tree = *t->params[number];
  if (tree.symbol && tree.symbol->is_broken)
    return outer.errors->silence(), Bad;
  if (tree.init.empty())
    return outer.fail(loc, "default argument is used before the class is complete");
  if (p.is_evaluating)
    return outer.fail(loc, "recursive evaluation of a default argument");
  p.is_evaluating = true;
  Cx cx = contextOf(f, t, f.env, frameFor(f, *t), *outer.state, *outer.errors);
  cx.is_unevaluated = outer.is_unevaluated, cx.is_immediate = outer.is_immediate;
  cx.is_discarded = outer.is_discarded;
  cx.default_loc = outer.default_loc ? outer.default_loc : loc;
  cx.is_default_argument = true, cx.default_of = &p;
  cx.instance_depth = std::max(cx.instance_depth, outer.instance_depth);
  const Errors::Default written(*cx.errors, loc, cx.loc(tree.init[0]->extent));
  NodeId value = u.exprs.check(cx, *tree.init[0]);
  if (value != Bad)
    value = u.init.convertCopy(cx, p.type, value, "passing to a parameter of type", loc);
  p.is_evaluating = false;
  // Only the first use reports it.
  if (value == Bad && tree.symbol && !t->is_templated && !cx.errors->isQuiet())
    tree.symbol->is_broken = true;
  return value;
}

bool Declarations::checkDefaultArguments(const Cx &cx, Fn &f) {
  for (size_t i = 0; f.tree && i != std::min(f.tree->params.size(), f.type->params.size()); ++i) {
    const ParamTree &p = *f.tree->params[i];
    if (p.is_pack)
      break;
    if (p.init.empty())
      continue;
    Attempt attempt(cx);
    attempt.cx.errors = cx.errors, attempt.cx.is_unevaluated = false;
    if (defaultArgument(attempt.cx, f, i, contextIn(u, *f.tree, nullptr, nullptr, u.loud).loc(p.extent)) == Bad)
      return false;
  }
  return true;
}

NodeId Declarations::fieldInitializer(const Cx &outer, FieldDecl &f, SourceLoc loc) {
  const VariableTree &t = *f.tree;
  const auto &c = static_cast<const Class &>(*f.scope->owner);
  if (f.has_error || (f.tree->symbol && f.tree->symbol->is_broken))
    return outer.errors->silence(), Bad;
  if (t.init.empty() || f.is_evaluating)
    return outer.fail(loc, "default member initializer for '" + std::string(f.name->name) +
                               "' needed within definition of enclosing class outside of member functions");
  Cx cx = outer;
  cx.env = c.inner, cx.base = &u.tokens[t.base];
  cx.access_class = &c, cx.is_instance = t.is_templated;
  cx.pack_index = c.pack_index;
  // The program reads it again for each constructor.
  cx.default_loc = outer.default_loc ? outer.default_loc : loc;
  cx.is_default_argument = false, cx.default_of = &f;
  QualType type = f.type;
  const Errors::Default written(*cx.errors, loc, cx.loc(t.init[0]->extent));
  f.is_evaluating = true;
  const NodeId value = u.exprs.initializer(cx, type, t.style, t.init, loc, t.type);
  f.is_evaluating = false;
  f.has_error = value == Bad && !cx.errors->isQuiet();
  f.is_checked = value != Bad;
  return value;
}

void Declarations::checkUnused(Decl &d) {
  const bool is_system = u.diags.sources.isSystem(d.loc);
  Scratch scratch;
  Cx cx;
  // What an unused initializer uses is not used.
  cx.state = &scratch.state, cx.errors = &u.loud, cx.is_discarded = true;
  switch (d.kind) {
  case DeclKind::Field: {
    auto &f = static_cast<FieldDecl &>(d);
    if (is_system || f.is_checked)
      return;
    cx.initialized_object = u.nodes.opaque(cx, u.types.pointerTo(static_cast<Class *>(f.scope->owner)->type), f.loc);
    fieldInitializer(cx, f, f.loc);
    return;
  }
  case DeclKind::Variable: {
    auto &v = static_cast<Var &>(d);
    // The declaration of an explicit specialization that followed has no initializer.
    const bool is_special = v.instance && v.instance->is_explicit_specialization;
    if (v.initialized == State::Unknown && (v.is_noted ? u.emission.hasDefinition(v) : !is_system && !is_special))
      initialize(v);
    return;
  }
  case DeclKind::Function: {
    auto &f = static_cast<Fn &>(d);
    if (is_system && !f.is_noted)
      return;
    // Only a call needs the value of a consteval function in a default argument.
    cx.is_immediate = true;
    for (size_t i = 0; f.tree && !f.tree->is_templated && f.typed == State::Known && i != f.type->params.size(); ++i)
      if (i < f.tree->params.size() && !f.tree->params[i]->is_pack && !f.tree->params[i]->init.empty()) {
        defaultArgument(cx, f, i, contextIn(u, *f.tree, nullptr, nullptr, u.loud).loc(f.tree->params[i]->extent));
        if (u.loud.has_failed && !u.loud.goOn())
          return;
      }
    if (f.checked == State::Unknown && f.tree && f.tree->definition &&
        !(f.instance && f.instance->is_extern && !f.is_inline))
      checkBody(f);
    u.emission.freeBody(f);
    return;
  }
  default:
    return;
  }
}

bool Declarations::initialize(Var &v) {
  if (v.initialized == State::Known || !v.tree || v.is_local)
    return true;
  u.readDefinitions(v.tree);
  if (v.initialized != State::Unknown || !typed(v) || !update(v))
    return false;
  if (u.isStackLow())
    return u.templates.failDepth(u.loud, v.loc);
  const VariableTree *t = v.tree;
  while (t && t->style == InitStyle::None)
    t = t->next_declaration;
  // Without one: the definition, if there is any.
  if (!t)
    for (const VariableTree *d = v.tree; d; d = d->next_declaration)
      if (d->specifiers->storage != Storage::Extern && (!v.is_static_member || d->qualified || v.is_inline))
        t = d;
  if (!t)
    return true;
  // What the class declares can need the value, and functions that the initializer calls need the class.
  if (Class *const c = v.is_static_member ? Templates::classAround(v.scope) : nullptr; c && !isTypingMember(*c)) {
    complete(*c);
    if (v.initialized != State::Unknown)
      return v.initialized == State::Known;
  }
  v.initialized = State::InProgress;
  Body &globals = u.unit.globals;
  if (globals.scopes.empty())
    globals.scopes.push({0, 0});
  BodyState state{globals};
  state.is_shared = true;
  Cx cx = contextIn(u, *t, v.env, &state, u.loud);
  if (v.instance)
    cx.instance_depth = std::max(cx.instance_depth, v.instance->depth);
  cx.initialized_variable = &v;
  auto fail = [&] { return v.initialized = State::Failed, false; };
  const Specifiers &spec = *t->specifiers;
  const SourceLoc loc = cx.loc(t->extent);
  const Errors::Default written(u.loud, v.loc, loc);
  // Naming a member does not complete its class.
  if (cx.instance_depth > Templates::max_depth)
    return u.templates.failDepth(u.loud, loc), fail();
  QualType type = v.type;
  NodeId value = u.exprs.initializer(cx, type, t->style, t->init, loc, t->type);
  if (value != Bad && value != NodeId::None)
    value = u.init.fullExpression(cx, value);
  if (value == Bad || cx.failed()) {
    u.setBroken(v.is_constexpr || u.init.containsAuto(v.type) ? v.name : nullptr);
    return fail();
  }
  const QualType declared = std::exchange(v.type, type);
  if (value != NodeId::None && Nodes::isOpen(cx, value))
    return v.initialized = State::Known, true;
  if (type != declared && !u.type_trees.checkAlignas(cx, *t, type))
    return fail();
  if (!u.options.lang.isCXX()) {
    v.flexible_end = state.flexible_end;
    if (!v.is_constexpr && value != NodeId::None && !u.constants.foldStatic(cx, value))
      return fail();
    v.init = value, v.body = &globals;
    v.initialized = State::Known;
    return !v.is_constexpr || u.constants.checkConstant(cx, v) || fail();
  }
  if (type != declared && !v.instance) {
    if (const std::pair key(&spec, v.env); std::exchange(deduced_in, key) != key)
      deduced = {};
    if (!u.init.checkSameAuto(cx, deduced, declared, *t, type))
      return fail();
  }
  const bool is_in_class = v.is_static_member && !t->qualified;
  if (!is_in_class || v.is_inline) {
    if (!u.nodes.requireComplete(cx, type, loc, "variable has incomplete type") ||
        (type->isRecord() && !u.classes.checkConcrete(cx, type, loc, "variable")))
      return fail();
    const QualType element = elementOf(type);
    if (element->isRecord() && !v.attrs.no_destroy &&
        !u.classes.useDestructor(cx, *element->record, loc, type->isArray() ? "temporary of type" : "variable of type"))
      return fail();
  }
  v.init = value, v.body = &globals;
  v.initialized = State::Known;
  if ((v.is_constexpr || spec.is_constinit) && !u.constants.checkConstant(cx, v))
    return fail();
  if (!u.emission.checkThread(cx, v, spec))
    return fail();
  return true;
}

//===----------------------------------------------------------------------===//
// Declarations of the file, in the order of the source
//===----------------------------------------------------------------------===//

// The function has a body now.
void Declarations::define(Fn &f, const FunctionTree &t) {
  // Of a class with an error.
  if (f.function_kind == FunctionKind::Destructor && !f.parent)
    return u.loud.follow(f.loc, "destructor must be a non-static member function");
  if (t.is_deleted)
    return;
  if (t.is_defaulted) {
    Scratch scratch;
    const SourceLoc loc = u.tokens[t.base + t.extent.at].loc;
    if (!f.parent && f.function_kind == FunctionKind::Operator)
      u.classes.checkDefaultedComparison(contextOf(f, scratch.state, u.loud), f, loc);
    if (u.loud.has_failed)
      return;
    // Outside of the class it is a definition that other files do not have.
    u.classes.finishDefaultedLater(contextOf(f, scratch.state, u.loud), f, loc);
    if (!f.is_inline && !f.is_deleted) {
      f.is_linkonce = false;
      emit(f);
    }
    return;
  }
  if (!u.options.lang.isCXX())
    return defineC(f);
  if (!f.is_inline || !f.attrs.rare->asm_name.empty())
    u.unit.definitions.push_back(&f);
  // Arm: one that turns out to be inline does not decide where the virtual table goes.
  if (u.options.target.isMacOS() && f.is_inline && f.parent && f.parent->key_function == &f) {
    const Function *next = nullptr;
    for (const Function *v : f.parent->virtual_functions)
      if (v->parent == f.parent && !v->is_pure && !v->is_inline && (!next || v->order < next->order))
        next = v;
    f.parent->key_function = next;
  }
  if (!f.is_inline && !(f.attrs.is_target && f.linkage == Linkage::Internal)) {
    if (checkBody(f) && u.emission.isEmittedAtOnce(f))
      emit(f);
  } else if ((f.attrs.used && !(f.parent && f.parent->instance)) || (f.parent && f.parent->key_function == &f)) {
    u.client.first_uses.push_back(&f);
  }
  if ((f.checked == State::Unknown || hasDefaultArgument(t)) && !(f.parent && f.parent->instance))
    u.unchecked.push_back(&f);
}

void Declarations::defineC(Fn &f) {
  if ((f.checked != State::Unknown || f.is_deferred) && !f.is_available_externally)
    return u.loud.report(f.loc, "redefinition of '" + std::string(f.name->name) + "'");
  // GNU: the definition replaces an inline one.
  if (std::exchange(f.is_available_externally, false)) {
    std::erase(u.deferred, &f);
    delete std::exchange(f.body, nullptr);
    f.checked = State::Unknown;
  } else {
    u.unit.definitions.push_back(&f);
  }
  const bool is_at_once = f.attrs.used || f.attrs.is_constructor || f.attrs.is_destructor;
  // Most of the many functions for single instructions are not used.
  const bool waits = (f.attrs.is_target || f.attrs.always_inline) && f.linkage == Linkage::Internal && !is_at_once;
  if (!waits && !checkBody(f))
    return;
  // Whether it is external is known at the end of the file: a later declaration may say so.
  f.is_available_externally = u.emission.isInlineOnly(f);
  if (waits || !u.emission.isEmittedAtOnce(f)) {
    f.is_deferred = true;
    return u.deferred.push_back(&f);
  }
  if (u.hasErrors())
    return;
  f.is_emitted = true;
  std::unique_ptr<Body> own(std::exchange(f.body, nullptr));
  u.client.define(f, *own);
}

void Declarations::defineC(Var &v, const VariableTree &t) {
  if (t.style != InitStyle::None) {
    if (v.is_defined && !v.is_tentative)
      return u.loud.report(u.tokens[t.base + t.extent.at].loc, "redefinition of '" + std::string(v.name->name) + "'");
    if (!initialize(v))
      return;
    v.is_defined = true, v.is_tentative = false;
    u.unit.definitions.push_back(&v);
  } else if (t.specifiers->storage == Storage::Extern || !v.attrs.rare->alias.empty()) {
    if (!v.attrs.rare->alias.empty())
      u.unit.definitions.push_back(&v);
  } else if (!v.is_defined) {
    v.is_defined = v.is_tentative = true;
    u.unit.definitions.push_back(&v);
  }
}

void Declarations::define(Var &v, const VariableTree &t) {
  if (!u.options.lang.isCXX())
    return defineC(v, t);
  const bool has_init = t.style != InitStyle::None;
  if (!has_init) {
    if (t.specifiers->storage == Storage::Extern || !v.attrs.rare->alias.empty()) {
      if (!v.attrs.rare->alias.empty())
        u.unit.definitions.push_back(&v);
      return;
    }
    // "template <> int F<char>::n;" only declares.
    if (v.is_static_member && v.instance && v.instance->is_explicit_specialization && !v.is_inline)
      return;
    // The definition of a member that has its initializer in the class.
    if (v.is_static_member && (v.is_inline || (v.tree != &t && v.tree->style != InitStyle::None))) {
      if (!v.is_inline) {
        v.is_defined = true;
        if (initialize(v))
          u.unit.definitions.push_back(&v);
      } else if (v.is_used) {
        u.client.first_uses.push_back(&v);
      }
      return;
    }
  }
  if (v.is_defined) {
    u.loud.report(u.tokens[t.base + t.extent.at].loc, "redefinition of '" + std::string(v.name->name) + "'");
    return;
  }
  if (initialize(v))
    u.emission.defineStatic({}, v, v.loc, nullptr);
}

// A union without a name, whose symbol has the name of the first member.
void Declarations::declareAnonymousUnion(const Cx &cx, VariableTree &t, DeclScope *scope) {
  const SourceLoc loc = cx.loc(t.extent);
  const QualType type = u.type_trees.of(cx, *t.type);
  if (!type || !u.nodes.requireComplete(cx, type, loc))
    return;
  if (t.specifiers->storage != Storage::Static && !Classes::isInternalScope(scope)) {
    cx.fail(loc, "anonymous unions at namespace or global scope must be declared 'static'");
    return;
  }
  if (t.anonymous_members.empty())
    return;
  Var *v = u.create<Var>(DeclKind::Variable, loc, t.anonymous_members[0]->name, type);
  v->typed = State::Known, v->initialized = State::Known;
  v->scope = scope, v->linkage = Linkage::Internal;
  const NodeId value = u.init.initializeDefault(cx, type, loc);
  if (value == Bad)
    return;
  v->init = value, v->body = &cx.body();
  u.emission.defineStatic(cx, *v, loc, nullptr);
  for (Symbol *s : t.anonymous_members) {
    const NodeId part = u.nodes.member(cx, u.nodes.reference(cx, v, loc), s->name, false, loc);
    if (part == Bad)
      return;
    Var *alias = u.create<Var>(DeclKind::Variable, loc, s->name, cx.typeOf(part));
    alias->typed = alias->initialized = State::Known;
    alias->alias = part, alias->body = &cx.body(), alias->scope = scope;
    s->entity = alias;
  }
}

static bool hasInlineVariable(const ClassTree &c) {
  return std::ranges::any_of(c.members, [](const DeclTree *m) {
    if (m->kind == DeclTreeKind::Class)
      return hasInlineVariable(*as<ClassTree>(m));
    const Specifiers *s = m->kind == DeclTreeKind::Variable ? as<VariableTree>(m)->specifiers : nullptr;
    return s && s->is_inline;
  });
}

// Whether nothing happens if nobody ever uses the name.
bool Declarations::mayWait(const DeclTree &t) const {
  if (!u.options.lang.isCXX() || !t.symbol || t.symbol->entity || t.is_templated ||
      !u.client.isInHeader(u.tokens[t.base + t.extent.at].loc))
    return false;
  switch (t.kind) {
  case DeclTreeKind::Function: {
    const auto &f = *as<FunctionTree>(&t);
    const Specifiers *s = f.specifiers;
    if (f.qualified || (f.is_definition &&
                        !(s && (s->is_inline || s->is_constexpr || s->is_consteval || s->storage == Storage::Static))))
      return false;
    // Attributes that define or keep something.
    static constexpr std::string_view names[] = {"alias",  "constructor", "destructor", "ifunc",
                                                 "retain", "used",        "weakref"};
    for (const AttributeTrees list :
         {f.attributes, s ? s->attributes : AttributeTrees(), f.type ? f.type->attributes : AttributeTrees()})
      for (const AttributeTree &a : list) {
        std::string_view name = a.name ? a.name->name : "";
        if (name.starts_with("__") && name.ends_with("__") && name.size() > 4)
          name = name.substr(2, name.size() - 4);
        if (std::ranges::find(names, name) != std::end(names))
          return false;
      }
    return true;
  }
  case DeclTreeKind::Variable: {
    const auto &v = *as<VariableTree>(&t);
    return t.name && v.specifiers && !v.qualified &&
           (v.specifiers->is_constexpr || (v.specifiers->storage == Storage::Extern && v.style == InitStyle::None));
  }
  case DeclTreeKind::Class:
    return !as<ClassTree>(&t)->qualified && !hasInlineVariable(*as<ClassTree>(&t));
  case DeclTreeKind::Enum:
  case DeclTreeKind::Typedef:
    return true;
  default:
    return false;
  }
}

// template <> of all parameters.
void Declarations::specialize(const Cx &cx, TemplateTree &tree, DeclScope *scope) {
  Decl *d = u.templates.declareSpecialization(cx, tree, scope);
  if (!d || cx.failed())
    return;
  if (d->kind == DeclKind::Function) {
    const FunctionTree &f = *as<FunctionTree>(tree.pattern);
    if (f.is_definition)
      define(static_cast<Fn &>(*d), f);
  } else if (d->kind == DeclKind::Variable) {
    define(static_cast<Var &>(*d), *as<VariableTree>(tree.pattern));
  } else if (d->kind == DeclKind::Record && scope->kind != DeclScope::Class &&
             as<ClassTree>(tree.pattern)->is_definition && !u.num_readers) {
    complete(static_cast<Class &>(*d));
  }
}

void Declarations::declareSpecializations(Class &c) {
  const ClassTree *const tree = c.tree && c.tree->definition ? c.tree->definition : c.tree;
  // The parser can still add some.
  while (tree && !c.is_open && c.num_specializations < tree->specializations.size()) {
    TemplateTree &t = *tree->specializations[c.num_specializations++];
    BodyState state{u.unit.globals};
    state.is_shared = true;
    specialize(contextOf(c, state, u.loud), t, &c.members);
  }
}

void Declarations::declare(DeclTree &t) {
  // An explicit specialization has a list without parameters, which does not count.
  if (t.is_templated || u.loud.has_failed)
    return;
  if (mayWait(t)) {
    // What needs the members of a class completes it.
    if (t.kind != DeclTreeKind::Class)
      u.waiting[t.symbol].push_back(&t);
    if (u.options.reads_all && !u.diags.sources.isSystem(u.tokens[t.base + t.extent.at].loc))
      u.unnamed.push_back(&t);
    return;
  }
  Body &globals = u.unit.globals;
  if (globals.scopes.empty())
    globals.scopes.push({0, 0});
  BodyState state{globals};
  state.is_shared = true;
  const Cx cx = contextIn(u, t, nullptr, &state, u.loud);
  DeclScope *const scope = u.lookup.scopeOf(t.scope);
  switch (t.kind) {
  case DeclTreeKind::StaticAssert: {
    Scratch scratch;
    Cx own = cx;
    own.state = &scratch.state;
    u.stmts.staticAssert(own, *as<StaticAssertTree>(&t));
    return;
  }
  case DeclTreeKind::Asm:
    u.unit.assembler.push_back(as<AsmTree>(&t)->text);
    return;
  case DeclTreeKind::Binding:
    u.stmts.bind(cx, *as<BindingTree>(&t), NodeId::None, nullptr, scope);
    return;
  case DeclTreeKind::Instantiation:
    u.templates.instantiate(cx, *as<InstantiationTree>(&t));
    return;
  case DeclTreeKind::Template: {
    auto &tree = *as<TemplateTree>(&t);
    if (tree.is_member_specialization)
      return u.templates.specializeMember(cx, tree);
    // checkPattern() looks at definitions.
    const FunctionTree *const f =
        tree.pattern && tree.pattern->kind == DeclTreeKind::Function ? as<FunctionTree>(tree.pattern) : nullptr;
    if ((tree.has_class_param || (f && (!f->is_definition || f->function_kind == FunctionKind::Literal))) &&
        u.options.reads_all && !u.diags.sources.isSystem(cx.loc(t.extent)))
      u.unnamed.push_back(&t);
    if (tree.is_specialization && tree.params.empty())
      specialize(cx, tree, scope);
    return;
  }
  case DeclTreeKind::Variable:
    if (!t.name)
      return declareAnonymousUnion(cx, *as<VariableTree>(&t), scope);
    break;
  case DeclTreeKind::Class:
  case DeclTreeKind::Enum:
  case DeclTreeKind::Typedef:
  case DeclTreeKind::Function:
    break;
  default:
    return;
  }

  const NameTree *const special = t.kind == DeclTreeKind::Enum ? as<EnumTree>(&t)->qualified : nullptr;
  Decl *d = t.symbol ? u.lookup.entityOf(cx, *t.symbol, special ? special->in() : nullptr) : nullptr;
  if (!d) {
    if (!cx.failed() && !u.hasErrors())
      cx.fail(cx.loc(t.extent), "the declaration has an error");
    return;
  }
  // A type that has waited is completed when somebody needs that: now something in it may be in progress.
  if (u.num_readers && (d->kind == DeclKind::Record || d->kind == DeclKind::Enum || d->kind == DeclKind::Typedef))
    return;
  switch (d->kind) {
  case DeclKind::Record:
    if (t.kind == DeclTreeKind::Class && as<ClassTree>(&t)->is_definition && !complete(static_cast<Class &>(*d)) &&
        !cx.failed() && !u.hasErrors())
      cx.fail(d->loc, "the class '" + u.print(d->type) + "' has an error");
    return;
  case DeclKind::Enum:
    if (t.kind == DeclTreeKind::Enum && as<EnumTree>(&t)->is_definition)
      complete(static_cast<EnumDecl &>(*d));
    return;
  case DeclKind::Typedef:
    typed(static_cast<Alias &>(*d));
    return;
  case DeclKind::Function: {
    auto &f = static_cast<Fn &>(*d);
    const auto &tree = *as<FunctionTree>(&t);
    if (!typed(f) || !update(f))
      return;
    f.is_hidden = false;
    if (tree.is_definition)
      return define(f, tree);
    if (!f.attrs.rare->alias.empty())
      u.unit.definitions.push_back(&f);
    if (hasDefaultArgument(tree))
      u.unchecked.push_back(&f);
    return;
  }
  case DeclKind::Variable: {
    auto &v = static_cast<Var &>(*d);
    if (!typed(v) || !update(v)) {
      // Its value and the next declarator can have errors of their own.
      const auto &tree = *as<VariableTree>(&t);
      if (v.typed == State::Failed && u.loud.has_failed && u.loud.goOn() && tree.style == InitStyle::Copy)
        u.exprs.check(cx, *tree.init[0]);
      return;
    }
    v.is_hidden = false;
    define(v, *as<VariableTree>(&t));
    return;
  }
  default:
    return;
  }
}
} // namespace lamvil::front
