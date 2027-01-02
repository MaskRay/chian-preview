//===- References.cpp - What each name in the source means ----------------===//
#include "Front/References.h"
#include "Front/Initialization.h"
#include "Front/Parser.h"
#include "Front/Walk.h"
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace lamvil::front {
using hir::Declaration;
using hir::Reference;

static const TypeTree *withoutReference(const TypeTree *t) {
  while (t && (t->kind == TypeTreeKind::LValueReference || t->kind == TypeTreeKind::RValueReference ||
               t->kind == TypeTreeKind::Qualified))
    t = t->element;
  return t;
}

static bool isConst(const TypeTree *t) {
  for (; t; t = t->element)
    if (t->quals & QualType::Const)
      return true;
    else if (t->kind != TypeTreeKind::LValueReference && t->kind != TypeTreeKind::RValueReference &&
             t->kind != TypeTreeKind::Qualified)
      break;
  return false;
}

// Of a pointer or an array.
static const TypeTree *elementOf(const TypeTree *t) {
  t = withoutReference(t);
  return t && (t->kind == TypeTreeKind::Pointer || t->kind == TypeTreeKind::Array) ? t->element : nullptr;
}

const Symbol *References::symbolOf(const NameTree &n) {
  // In a specialization of A the A of A<x> is the template.
  if (n.symbol && n.symbol->is_injected && n.has_args)
    if (const TemplateTree *const own = as<ClassTree>(n.symbol->tree)->tmpl; own && own->primary)
      return own->primary;
  if (n.symbol || !n.scope())
    return n.symbol;
  return memberOf(classOf(symbolOf(*n.scope())), n.id);
}

const Symbol *References::memberOf(const ClassTree *c, const Identifier *id) {
  if (!c || !c->inner || !num_steps)
    return nullptr;
  --num_steps;
  // Completion asks while the classes are read, the index at the end.
  if (const Symbol *const s = u.cursor ? c->inner->find(id) : c->inner->findKnown(id)) {
    // using Base::id; of a base that depends on parameters.
    if (s->kind == SymbolKind::Using && !s->target() && s->tree && s->tree->kind == DeclTreeKind::Using)
      if (const NameTree *const named = as<UsingTree>(s->tree)->target; named && named->scope())
        if (const Symbol *const member = memberOf(classOf(symbolOf(*named->scope())), named->id))
          return member;
    return s;
  }
  for (const BaseTree &b : c->bases)
    if (const Symbol *const s = memberOf(classOf(b.type), id))
      return s;
  return nullptr;
}

const Symbol *References::memberOf(const ExprTree &member) {
  if (member.a()->kind == ExprKind::This) {
    const Scope *s = member.name->from;
    while (s && !(s->kind == Scope::Class && !as<ClassTree>(s->owner)->is_lambda))
      s = s->parent;
    return s ? memberOf(as<ClassTree>(s->owner)->definition, member.name->id) : nullptr;
  }
  const TypeTree *const object = typeOf(*member.a());
  return memberOf(classOf(member.op == Tok::Arrow ? elementOf(object) : object), member.name->id);
}

const Symbol *References::calledBy(const Symbol *s, const ExprTree &call, bool in_const) {
  const size_t num_args = call.list().size();
  if (std::ranges::any_of(call.list(), [](const ExprTree *a) { return a->kind == ExprKind::Expansion; }))
    return s;
  // In a const member function, *this and its members are const.
  bool is_const = in_const;
  if (const ExprTree &callee = *call.a(); callee.kind == ExprKind::Member && callee.a()->kind != ExprKind::This) {
    const TypeTree *const object = typeOf(*callee.a());
    const Symbol *const member = callee.a()->kind == ExprKind::Name ? symbolOf(*callee.a()->name) : nullptr;
    is_const = isConst(callee.op == Tok::Arrow ? elementOf(object) : object) ||
               (in_const && callee.op == Tok::Dot && member && member->kind == SymbolKind::Field);
  }
  const Symbol *best = s;
  int best_score = -1;
  for (const Symbol *c = s; c; c = c->prev) {
    const DeclTree *const t = patternOf(*c);
    if (!t || t->kind != DeclTreeKind::Function)
      continue;
    const auto &f = *as<FunctionTree>(t);
    bool is_open = f.type->function->is_variadic;
    size_t least = 0, most = 0;
    for (const ParamTree *p : f.params) {
      // f(void) has one that is none.
      if (p->is_object || (p->type->kind == TypeTreeKind::Builtin && p->type->builtin == TypeKind::Void))
        continue;
      is_open |= p->is_pack;
      most += !p->is_pack;
      least += !p->is_pack && p->init.empty();
    }
    if (num_args < least || (num_args > most && !is_open))
      continue;
    const int score =
        2 * (bool(f.type->function->quals & QualType::Const) == is_const) + (num_args == most && !is_open);
    if (score > best_score)
      best = c, best_score = score;
  }
  return best;
}

const ClassTree *References::classOf(const Symbol *s) {
  s = targetOf(const_cast<Symbol *>(s));
  const DeclTree *const t = s ? patternOf(*s) : nullptr;
  if (t && t->kind == DeclTreeKind::TemplateParam)
    return classOf(as<TemplateParamTree>(t)->default_arg.type);
  if (!t || (t->kind != DeclTreeKind::Class && t->kind != DeclTreeKind::Typedef))
    return nullptr;
  if (t->kind == DeclTreeKind::Typedef)
    return classOf(as<TypedefTree>(t)->type);
  const ClassTree &c = *as<ClassTree>(t);
  // class A; class A {}: the definition waits until something needs it.
  if (!c.definition && u.cursor)
    u.readDefinitions(t);
  return c.definition;
}

const ClassTree *References::classOf(const TypeTree *t) {
  t = withoutReference(t);
  if (!t || !num_steps)
    return nullptr;
  --num_steps;
  if (t->kind == TypeTreeKind::Name || t->kind == TypeTreeKind::Deduced)
    return classOf(symbolOf(*t->name));
  return t->kind == TypeTreeKind::Tag && t->decl->kind == DeclTreeKind::Class ? as<ClassTree>(t->decl)->definition
                                                                              : nullptr;
}

const ClassTree *References::likelyClassOf(const ExprTree &object, bool is_arrow) {
  num_steps = max_steps;
  const TypeTree *const type = typeOf(object);
  return classOf(is_arrow ? elementOf(type) : type);
}

const TypeTree *References::declaredTypeOf(const ExprTree &e, uint32_t &base) {
  num_steps = max_steps, type_base = base;
  const ExprTree &named = e.kind == ExprKind::Call ? *e.a() : e;
  const Symbol *const s = named.kind == ExprKind::Name     ? symbolOf(*named.name)
                          : named.kind == ExprKind::Member ? memberOf(named)
                                                           : nullptr;
  const DeclTree *const t = s ? patternOf(*targetOf(const_cast<Symbol *>(s))) : nullptr;
  // The result of a function, but not the type of its name.
  if (t && (t->kind == DeclTreeKind::Function) != (e.kind == ExprKind::Call))
    return nullptr;
  const TypeTree *const type = typeOf(e);
  base = type_base;
  return type;
}

const ClassTree *References::likelyClassOf(const TypeTree &type) {
  num_steps = max_steps;
  return classOf(&type);
}

// The parameter T that a type is, or null.
static const Symbol *typeParamOf(const TypeTree *type) {
  type = withoutReference(type);
  const Symbol *const s = type && type->kind == TypeTreeKind::Name ? type->name->symbol : nullptr;
  return s && s->kind == SymbolKind::TypeParam ? s : nullptr;
}

std::vector<References::Demand> References::demandsOf(const ExprTree &object, bool is_arrow, const ExprTree *clause) {
  num_steps = max_steps;
  const TypeTree *const type = typeOf(object);
  const TypeTree *const value = is_arrow ? elementOf(type) : type;
  return value ? demandsOf(*value, /*is_scope=*/false, clause) : std::vector<Demand>();
}

std::vector<References::Demand> References::demandsOf(const TypeTree &type, bool is_scope, const ExprTree *clause) {
  struct Constraint {
    const ExprTree *value;
    const Symbol *param;
    uint32_t base;
  };
  std::vector<Constraint> constraints;
  // C<args> for the parameter `i` of C.
  auto add_concept = [&](const NameTree *n, size_t i) {
    num_steps = max_steps;
    const Symbol *const s = n ? targetOf(const_cast<Symbol *>(symbolOf(*n))) : nullptr;
    const auto *const t = s && s->tree && s->tree->kind == DeclTreeKind::Template ? as<TemplateTree>(s->tree) : nullptr;
    // A parameter without a name has no symbol.
    if (t && t->value && i < t->params.size() && t->params[i]->symbol &&
        std::ranges::find(constraints, t->params[i]->symbol, &Constraint::param) == constraints.end())
      constraints.push_back({t->value, t->params[i]->symbol, t->base});
  };
  if (const TypeTree *const t = withoutReference(&type); t->kind == TypeTreeKind::Auto)
    add_concept(t->name, 0);
  if (const Symbol *const s = typeParamOf(&type)) {
    const auto &p = *as<TemplateParamTree>(s->tree);
    constraints.push_back({p.requires_clause, s, p.base});
    constraints.push_back({clause, s, p.base});
    add_concept(p.constraint, 0);
  }
  std::vector<Demand> demands;
  for (size_t i = 0; i != constraints.size(); ++i) {
    const Constraint c = constraints[i];
    std::unordered_map<const NameTree *, const ExprTree *> calls;
    auto add = [&](const NameTree &n) {
      if (n.id && std::ranges::find(demands, n.id, &Demand::name) == demands.end())
        demands.push_back({n.id, calls[&n], c.base});
    };
    NameWalker walker;
    walker.name = [&](const NameTree &n) {
      if (is_scope && n.scope() && n.scope()->symbol == c.param)
        add(n);
    };
    walker.expression = [&](const ExprTree &e) {
      num_steps = max_steps;
      if (e.kind == ExprKind::Call && (e.a()->kind == ExprKind::Name || e.a()->kind == ExprKind::Member)) {
        calls[e.a()->name] = &e;
      } else if (e.kind == ExprKind::Member && !is_scope) {
        const TypeTree *const object = typeOf(*e.a());
        if (typeParamOf(e.op == Tok::Arrow ? elementOf(object) : object) == c.param)
          add(*e.name);
      } else if (e.kind == ExprKind::Name && e.name->has_args) {
        const std::span<const ArgTree> args = e.name->args();
        for (size_t k = 0; k != args.size(); ++k)
          if (typeParamOf(args[k].type) == c.param)
            add_concept(e.name, k);
      }
      return true;
    };
    walker.walk(c.value);
  }
  return demands;
}

// Those that the symbol and the ones behind it in its scope declare, in the order of the source.
static std::vector<const FunctionTree *> functionsOf(const Symbol *s) {
  std::vector<const FunctionTree *> functions;
  for (; s; s = s->prev)
    if (const DeclTree *const t = patternOf(*targetOf(const_cast<Symbol *>(s))); t && t->kind == DeclTreeKind::Function)
      functions.insert(functions.begin(), as<FunctionTree>(t));
  return functions;
}

std::vector<const FunctionTree *> References::likelyFunctionsOf(const ExprTree &callee) {
  num_steps = max_steps;
  const Symbol *const s = callee.kind == ExprKind::Name     ? symbolOf(*callee.name)
                          : callee.kind == ExprKind::Member ? memberOf(callee)
                                                            : nullptr;
  // auto f = [](int i) {};
  if (const DeclTree *const t = s ? patternOf(*s) : nullptr; t && ValueTree::isKind(t->kind))
    if (const auto &init = as<ValueTree>(t)->init; init.size() == 1 && init[0]->kind == ExprKind::Lambda) {
      const LambdaTree &l = *init[0]->lambda;
      return {l.call ? l.call : as<FunctionTree>(l.call_template->pattern)};
    }
  return functionsOf(s);
}

std::vector<const FunctionTree *> References::likelyConstructorsOf(const TypeTree &type) {
  num_steps = max_steps;
  const ClassTree *const c = classOf(&type);
  return functionsOf(c && c->inner ? c->inner->find(u.lookup.id_ctor) : nullptr);
}

// Of a variable, or the result of a function.
const TypeTree *References::typeOf(const Symbol *s) {
  s = targetOf(const_cast<Symbol *>(s));
  const DeclTree *const t = s ? patternOf(*s) : nullptr;
  if (!t || !num_steps)
    return nullptr;
  --num_steps;
  type_base = t->base;
  if (t->kind == DeclTreeKind::Function)
    return as<FunctionTree>(t)->type->element;
  if (!ValueTree::isKind(t->kind))
    return nullptr;
  const auto &v = *as<ValueTree>(t);
  // auto *p = f();
  const TypeTree *type = withoutReference(v.type);
  while (type && type->kind == TypeTreeKind::Pointer)
    type = withoutReference(type->element);
  return type && type->kind == TypeTreeKind::Auto && v.init.size() == 1 ? typeOf(*v.init[0]) : v.type;
}

const TypeTree *References::typeOf(const ExprTree &e) {
  auto pointer_to = [&](const TypeTree *type) {
    auto *const pointer = u.arena.create<TypeTree>();
    pointer->kind = TypeTreeKind::Pointer, pointer->element = const_cast<TypeTree *>(type);
    return pointer;
  };
  switch (e.kind) {
  case ExprKind::Paren:
    return typeOf(*e.a());
  case ExprKind::Name:
    return typeOf(symbolOf(*e.name));
  case ExprKind::Member:
    return typeOf(memberOf(e));
  case ExprKind::Call:
    return typeOf(*e.a());
  case ExprKind::Unary:
    return e.op == Tok::Star  ? elementOf(typeOf(*e.a()))
           : e.op == Tok::Amp ? pointer_to(withoutReference(typeOf(*e.a())))
                              : nullptr;
  case ExprKind::Subscript:
    return elementOf(typeOf(*e.a()));
  case ExprKind::Conditional:
    return typeOf(*e.b());
  case ExprKind::New: {
    const TypeTree *const type = e.allocation->type;
    return pointer_to(type && type->kind == TypeTreeKind::Array ? type->element : type);
  }
  case ExprKind::Binary:
    return e.op == Tok::Comma ? typeOf(*e.b()) : e.op == Tok::Equal ? typeOf(*e.a()) : nullptr;
  case ExprKind::Cast:
  case ExprKind::NamedCast:
  case ExprKind::Construct:
    return e.type;
  // That of a call, as for the name of a function.
  case ExprKind::Lambda:
    return (e.lambda->call ? e.lambda->call : as<FunctionTree>(e.lambda->call_template->pattern))->type->element;
  default:
    return nullptr;
  }
}

// Of the definition if it is a class or an enumeration.
SourceLoc References::locOf(const DeclTree &tree) const {
  const DeclTree *t = tree.kind == DeclTreeKind::Template && as<TemplateTree>(&tree)->pattern
                          ? as<TemplateTree>(&tree)->pattern
                          : &tree;
  if (t->kind == DeclTreeKind::Class && as<ClassTree>(t)->definition)
    t = as<ClassTree>(t)->definition;
  else if (t->kind == DeclTreeKind::Enum && as<EnumTree>(t)->definition)
    t = as<EnumTree>(t)->definition;
  // The class of a lambda is not declared, its operator() is.
  if (const LambdaTree *const l = t->kind == DeclTreeKind::Class ? as<ClassTree>(t)->lambda : nullptr)
    if (const DeclTree *const call = l->call            ? static_cast<const DeclTree *>(l->call)
                                     : l->call_template ? l->call_template->pattern
                                                        : nullptr)
      t = call;
  for (auto it = redeclared.find(t); it != redeclared.end(); it = redeclared.find(t))
    t = it->second;
  // A builtin template is nowhere.
  if (t->kind == DeclTreeKind::Typedef && !t->name)
    return 0;
  if (t->kind == DeclTreeKind::Class && !as<ClassTree>(t)->definition)
    undefined_classes.insert(as<ClassTree>(t));
  return u.tokens[t->base + t->extent.at].loc;
}

SourceLoc References::locOf(const Decl &d) const {
  // An implicit member is where its class is defined, not where it was first declared.
  if (const auto *f = d.kind == DeclKind::Function ? &static_cast<const Function &>(d) : nullptr;
      f && f->is_implicit && f->parent)
    return locOf(*f->parent);
  const DeclTree *const t = treeOf(d);
  return t ? locOf(*t) : d.loc;
}

const Symbol &References::firstOf(const Symbol &symbol) const {
  const Symbol *s = &symbol;
  for (;;) {
    if (s->kind == SymbolKind::Set)
      s = s->set()[0];
    else if (s->target())
      s = s->target();
    else if (s->kind == SymbolKind::Typedef && s->prev && s->prev->kind == SymbolKind::Typedef)
      s = s->prev;
    else
      break;
  }
  return *s;
}

SourceLoc References::declarationOf(const Symbol &symbol) const {
  const Symbol *const s = &firstOf(symbol);
  if (s->kind == SymbolKind::Namespace)
    return s->members()->entity() ? s->members()->entity()->loc : 0;
  if (const auto *b = s->tree && s->tree->kind == DeclTreeKind::Binding ? as<BindingTree>(s->tree) : nullptr)
    for (size_t i = 0; i != b->names.size(); ++i)
      if (b->names[i] == s)
        return u.tokens[b->base + b->places[i]].loc;
  return s->tree ? locOf(*s->tree) : s->entity ? s->entity->loc : 0;
}

SourceLoc References::declaredBy(const DeclTree &t) const {
  const DeclTree *const of =
      t.kind == DeclTreeKind::Template && as<TemplateTree>(&t)->pattern ? as<TemplateTree>(&t)->pattern : &t;
  if (const auto target = friend_targets.find(of); target != friend_targets.end())
    return locOf(*target->second);
  return specializations.contains(of) || !t.symbol ? locOf(*of) : declarationOf(*t.symbol);
}

void References::specialize(const DeclTree &t, const Decl &d) {
  const DeclTree *&first = first_specializations[&d];
  if (first && t.kind == DeclTreeKind::Class && as<ClassTree>(&t)->is_definition && first != &t)
    redeclared[first] = &t, first = &t;
  else if (first && first != &t)
    redeclared[&t] = first;
  else
    first = &t;
}

void References::befriend(const Cx &cx, const FunctionTree &f, const Decl &target) {
  friend_targets.try_emplace(&f, &target);
  choose(cx, cx.loc(f.extent), target);
}

void References::noteType(const void *variable, QualType type) {
  if (type->is_dependent)
    return;
  QualType named = type;
  while (named->isPointer() || named->isReference() || named->isArray())
    named = named.element();
  const Decl *const d = named->isRecord() ? static_cast<const Decl *>(named->record)
                        : named->isEnum() ? static_cast<const Decl *>(named->enumeration)
                                          : nullptr;
  const auto [it, is_new] = variable_types.try_emplace(variable, VariableType{type, d});
  if (!is_new && it->second.type != type)
    it->second.type = {};
  if (!is_new && it->second.named != d)
    it->second.named = nullptr;
}

// Whether the last parameter of `f` is Args &&... of a pack of its own list, as that of make_unique.
static bool isForwarding(const Function &f) {
  const auto *const tree = static_cast<const Fn &>(f).tree;
  if (!tree || tree->params.empty() || !tree->params.back()->is_pack)
    return false;
  const TypeTree *const type = withoutReference(tree->params.back()->type);
  const Symbol *const s = type && type->kind == TypeTreeKind::Name ? type->name->symbol : nullptr;
  return s && s->kind == SymbolKind::TypeParam && s->tree && s->tree->depth + 1 == tree->depth;
}

References::Choice *References::chosenAt(SourceLoc loc, const Identifier *name) {
  if (const auto it = choices.find(loc); it != choices.end())
    for (Choice &c : it->second)
      if (c.name == name)
        return &c;
  return nullptr;
}

void References::choose(const Cx &cx, SourceLoc loc, const Decl &d, bool is_guess) {
  // What has no place, as the value of a template parameter in an instance, leaves the name to the tree.
  if (!loc || !d.name || !locOf(d))
    return;
  // What a default argument or member initializer calls where it is used is where it is written.
  loc = cx.errors->written(loc);
  const auto *f = d.kind == DeclKind::Function ? &static_cast<const Function &>(d) : nullptr;
  const bool is_unspelled = f && ((!f->is_implicit && f->function_kind == FunctionKind::Constructor) ||
                                  f->function_kind == FunctionKind::Conversion);
  const Identifier *const unspelled = is_unspelled ? writtenName(*f) : nullptr;
  // All constructors have one name, and A(S(n)) calls two of them at one place.
  const bool is_constructor = unspelled && f->function_kind == FunctionKind::Constructor;
  const Identifier *const name = is_constructor ? &u.identifiers.get("{ctor} " + std::string(unspelled->name)) : d.name;
  // The variables of parameters are those of the first declaration of the function.
  is_guess |=
      d.kind == DeclKind::Variable ? !as<Variable>(d).is_static_member : isFunctionLike(&d) && cx.errors->isQuiet();
  const Choice chosen = {name, locOf(d), is_guess, isFunctionLike(&d), f && f->is_virtual, unspelled};
  if (Choice *const c = chosenAt(loc, name); !c)
    choices[loc].push_back(chosen);
  else if (c->is_guess && !is_guess)
    *c = chosen;
  if (f && isForwarding(*f)) {
    // In a forwarding function, the call is a link of the chain and not where the object is asked for. Constructors are
    // links only, for make_shared: a construction that is written has its own reference.
    if (const Function *const caller = cx.function(); caller && isForwarding(*caller))
      forwarding[caller].calls.push_back(f);
    else if (f->function_kind != FunctionKind::Constructor)
      forwarding_calls.push({loc, f});
  }
}

void References::constructs(const Cx &cx, const Decl &constructor) {
  if (const Function *const f = cx.function(); f && isForwarding(*f))
    forwarding[f].constructors.push_back(static_cast<const Function *>(&constructor));
}

void References::placeConversion(const Cx &cx, SourceLoc loc, SourceLoc at) {
  loc = cx.errors->written(loc), at = cx.errors->written(at);
  if (!at || at == loc)
    return;
  const auto it = choices.find(loc);
  if (it == choices.end())
    return;
  // Only constructors and conversion functions have no name in the source.
  for (const Choice &c : std::exchange(it->second, Choices()))
    if (const SourceLoc place = c.unspelled ? at : loc; !chosenAt(place, c.name))
      choices[place].push_back(c);
}

void References::placeElement(const Cx &cx, SourceLoc loc, SourceLoc at) {
  if (Choice *const c = chosenAt(cx.errors->written(loc), u.lookup.special("operator*")))
    c->unspelled = c->name;
  // The conversion of the element to the type of the variable is there, too.
  placeConversion(cx, loc, at);
}

void References::nameClass(const Cx &cx, SourceLoc loc, const Decl &c) {
  named_classes.try_emplace(cx.errors->written(loc), &c);
}

// The explicit or partial specialization that the template-id at `loc` means, as clang has it; 0 if it is none.
SourceLoc References::specializationAt(SourceLoc loc) const {
  const auto it = named_classes.find(loc);
  const DeclTree *const t = it != named_classes.end() ? treeOf(*it->second) : nullptr;
  return t && specializations.contains(t) ? locOf(*t) : 0;
}

const Identifier *References::writtenName(const Function &f) {
  switch (f.function_kind) {
  case FunctionKind::Constructor:
    return f.parent->name;
  case FunctionKind::Destructor:
    return f.parent->name ? &u.identifiers.get("~" + std::string(f.parent->name->name)) : f.name;
  case FunctionKind::Conversion:
    return &u.identifiers.get("operator " + u.print(f.type->element));
  default:
    return f.name;
  }
}

void References::addOverride(const Function &f, const Function &overridden) {
  if (!f.is_implicit)
    add(f.loc, writtenName(f), locOf(overridden), Reference::Override);
}

void References::add(SourceLoc loc, const Identifier *name, SourceLoc declared, uint8_t roles) {
  if (!declared || declared == loc)
    return;
  // In C a tag is looked up as "struct x".
  if (const size_t space = name->name.find(' '); space != name->name.npos && name->name.starts_with("struct "))
    name = &u.identifiers.get(name->name.substr(space + 1));
  const DeclTree *const c = container ? *container : nullptr;
  found.push({loc, declared, c ? declaredBy(*c) : 0, name, roles});
}

// Whether the declaration says that it is virtual, or the analysis knows.
static bool isVirtualFunction(const Symbol &s) {
  if (s.kind != SymbolKind::Function)
    return false;
  if (s.entity && s.entity->kind == DeclKind::Function && static_cast<const Function &>(*s.entity).is_virtual)
    return true;
  const auto *f = s.tree && s.tree->kind == DeclTreeKind::Function ? as<FunctionTree>(s.tree) : nullptr;
  return f && (f->is_override || f->is_final || (f->specifiers && f->specifiers->is_virtual));
}

void References::addName(SourceLoc loc, const NameTree &n, const Symbol *s, const Symbol *likely, DepthMask mask,
                         uint8_t roles) {
  const Choice *const c = chosenAt(loc, n.id);
  // An instance knows which function a name means, but its class can be a specialization that has other members.
  const bool is_overloaded = !s || (s->prev && declaresFunction(*s)) || s->kind == SymbolKind::Set;
  const bool is_open = !is_overloaded && !n.symbol && mask & ~UsesFrame;
  const bool is_chosen = c && !is_open && (!c->is_guess || !n.symbol);
  // What names a class in another way is not the base, except a member of an unknown class.
  if (s &&
      ((s->kind == SymbolKind::Typedef && !(n.isQualified() && mask & ~UsesFrame)) || s->kind == SymbolKind::TypeParam))
    roles &= ~Reference::Base;
  // A call that returns a reference is read at the name of the function, which is not.
  const bool is_value =
      is_chosen ? !c->is_function : !s || s->kind == SymbolKind::Variable || s->kind == SymbolKind::Field;
  if (is_value && std::ranges::binary_search(reads, loc))
    roles |= Reference::Read;
  // As to clang, also if the class of the object is known.
  if (roles & Reference::Call && !n.isQualified() && (is_chosen ? c->is_virtual : likely && isVirtualFunction(*likely)))
    roles |= Reference::Dynamic;
  // Where the arguments are dependent, the name is that of the primary template.
  const SourceLoc special = n.has_args && !(mask & ~UsesFrame) ? specializationAt(loc) : 0;
  add(loc, n.id, special ? special : is_chosen ? c->declared : likely ? declarationOf(*likely) : 0, roles);
}

// The function that an operator calls, unless that depends on the types of an instance.
bool References::addOperator(const ExprTree &e, uint32_t base) {
  uint32_t at = e.extent.at, chosen = at;
  // Null: the one that is there.
  const Identifier *wanted = nullptr;
  switch (e.kind) {
  case ExprKind::Number:
  case ExprKind::Character:
  case ExprKind::String:
  case ExprKind::Unary:
  case ExprKind::Postfix:
  case ExprKind::Binary:
  case ExprKind::Subscript:
    break;
  case ExprKind::Call:
    // Both calls in f(1)(2) are at the place of f.
    if (e.a()->kind == ExprKind::Call)
      return false;
    wanted = u.lookup.special("operator()"), at = e.a()->extent.last + 1;
    // In (*p)(), the analysis has the call where what is in the parentheses is.
    for (const ExprTree *callee = e.a(); callee->kind == ExprKind::Paren; callee = callee->a())
      chosen = callee->a()->extent.at;
    break;
  case ExprKind::Member:
    wanted = u.lookup.special("operator->"), at = e.a()->extent.last + 1;
    break;
  default:
    return false;
  }
  if (e.mask & ~UsesFrame)
    return false;
  const auto it = choices.find(u.tokens[base + chosen].loc);
  if (it == choices.end())
    return false;
  bool is_found = false;
  for (const Choice &c : it->second)
    // No conversion function and no operator new.
    if (const Identifier *const id = c.name;
        wanted ? id == wanted
               : id->name.starts_with("operator") && id->name[8] != ' ' && id != u.lookup.special("operator()"))
      add(u.tokens[base + at].loc, id, c.declared, Reference::Call), is_found = true;
  return is_found;
}

// Others than the first one name that, and constructors and destructors their class.
void References::addDeclaration(const DeclTree &d) {
  if (!d.name)
    return;
  const SourceLoc loc = u.tokens[d.base + d.extent.at].loc;
  if (const auto target = friend_targets.find(&d); target != friend_targets.end())
    return add(loc, d.name, locOf(*target->second));
  if (!d.symbol)
    return;
  add(loc, d.name, declarationOf(*d.symbol));
  if (d.kind != DeclTreeKind::Function)
    return;
  const auto &f = *as<FunctionTree>(&d);
  const bool is_destructor = f.function_kind == FunctionKind::Destructor;
  const Scope *const s = d.symbol->scope;
  if ((is_destructor || f.function_kind == FunctionKind::Constructor) && s && s->kind == Scope::Class && s->owner->name)
    add(u.tokens[d.base + d.extent.at + is_destructor].loc, s->owner->name, locOf(*s->owner));
}

static SourceLoc namespaceOf(const Scope *s) {
  while (s && s->kind != Scope::Namespace)
    s = s->parent;
  return s && s->entity() ? s->entity()->loc : 0;
}

SourceLoc References::parentOf(const Scope *s) const {
  if (s && (s->kind == Scope::Class || s->kind == Scope::Enum))
    return locOf(*s->owner);
  if (s && s->kind == Scope::Namespace)
    return s->entity() ? s->entity()->loc : 0;
  const DeclTree *const c = container ? *container : nullptr;
  return c ? declaredBy(*c) : 0;
}

SourceLoc References::typeNamed(const TypeTree *t) {
  while (const TypeTree *const element = elementOf(t))
    t = element;
  t = withoutReference(t);
  if (!t)
    return 0;
  if (t->kind == TypeTreeKind::Tag)
    return locOf(*t->decl);
  if (t->kind != TypeTreeKind::Name)
    return 0;
  num_steps = max_steps;
  const Symbol *const s = symbolOf(*t->name);
  if (!s)
    return 0;
  const SymbolKind kind = firstOf(*s).kind;
  return kind == SymbolKind::Class || kind == SymbolKind::Enum || kind == SymbolKind::Typedef ||
                 kind == SymbolKind::Template || kind == SymbolKind::TypeParam || kind == SymbolKind::TemplateParam
             ? declarationOf(*s)
             : 0;
}

void References::declareNamespace(SourceLoc loc, SourceLoc first, SourceLoc last, const Scope &around,
                                  const Identifier *name, SourceLoc declared, Declaration::Kind kind) {
  // clang has no definitions of namespaces.
  const Declaration line = {
      loc, first, last, declared, parentOf(&around), 0, name, kind, kind != Declaration::Namespace};
  identifyNamespace(line, around);
  declarations.push(line);
}

void References::declare(const DeclTree &d, bool is_lambda) {
  const DeclTree &of =
      d.kind == DeclTreeKind::Template && as<TemplateTree>(&d)->pattern ? *as<TemplateTree>(&d)->pattern : d;
  if (&of == declared_pattern)
    return;
  if (&of != &d)
    declared_pattern = &of;
  if (d.kind == DeclTreeKind::Instantiation)
    instantiated = as<InstantiationTree>(&d)->decl;
  if (d.kind == DeclTreeKind::Friend) {
    const auto &f = *as<FriendTree>(&d);
    if (f.type && f.type->kind == TypeTreeKind::Tag)
      befriended = f.type->decl;
    else if (container && *container && (*container)->is_templated && f.decl && f.decl->kind == DeclTreeKind::Template)
      befriended = as<TemplateTree>(f.decl)->pattern;
  }
  // As clang: no explicit instantiation, and a friend class only for a template that a class which is none befriends.
  if ((&of == befriended && of.kind == DeclTreeKind::Class) || &of == instantiated)
    return;
  auto loc = [&](uint32_t token) { return u.tokens[d.base + token].loc; };
  const Symbol *symbol = of.symbol ? of.symbol : d.symbol;
  const Scope *scope = symbol ? symbol->scope : of.scope;
  // A friend is of the scope of what it names, not of the class that it is written in.
  const auto target = friend_targets.find(&of);
  if (const DeclTree *const t = target != friend_targets.end() ? treeOf(*target->second) : nullptr) {
    const DeclTree *const pattern =
        t->kind == DeclTreeKind::Template && as<TemplateTree>(t)->pattern ? as<TemplateTree>(t)->pattern : t;
    symbol = pattern->symbol ? pattern->symbol : t->symbol;
    scope = symbol ? symbol->scope : pattern->scope;
  }
  Declaration out = {loc(of.extent.at), loc(d.extent.first), loc(d.extent.last), 0, parentOf(scope), 0, of.name};
  if (target != friend_targets.end())
    out.declared = locOf(*target->second);
  else
    out.declared = specializations.contains(&of) || !symbol ? locOf(of) : declarationOf(*symbol);
  out.is_definition = true, out.tree = &of;
  const bool is_member = scope && scope->kind == Scope::Class;
  // In C a tag that is declared in a class is of the scope around it, and yet a part of the class to an index.
  if (!u.options.lang.isCXX() && (of.kind == DeclTreeKind::Class || of.kind == DeclTreeKind::Enum) && container &&
      *container && (*container)->kind == DeclTreeKind::Class)
    out.parent = declaredBy(**container);
  switch (of.kind) {
  case DeclTreeKind::Variable: {
    const auto &v = *as<VariableTree>(&of);
    out.type = typeNamed(v.type);
    if (const auto it = variable_types.find(&of); !out.type && it != variable_types.end() && it->second.named)
      out.type = locOf(*it->second.named);
    out.kind = is_member ? Declaration::StaticMember : Declaration::Variable;
    const Specifiers *const s = v.specifiers;
    if (s)
      out.storage = s->storage;
    // A static member is only declared in its class, unless it is inline.
    out.is_definition = is_member && !of.qualified()
                            ? s && (s->is_inline || s->is_constexpr)
                            : !s || s->storage != Storage::Extern || v.style != InitStyle::None;
    if (s && s->storage == Storage::Extern && !is_member)
      out.parent = namespaceOf(scope);
    break;
  }
  case DeclTreeKind::Field:
    // An unnamed bit-field, or the member that an anonymous union is.
    if (!of.name)
      return;
    out.kind = Declaration::Field;
    out.type = typeNamed(as<VariableTree>(&of)->type);
    noteNumber(out, of);
    break;
  case DeclTreeKind::Binding: {
    const auto &b = *as<BindingTree>(&of);
    out.kind = Declaration::Variable;
    for (size_t i = 0; i != b.names.size(); ++i) {
      out.loc = out.declared = out.first = out.last = loc(b.places[i]), out.name = b.names[i]->name;
      const auto it = variable_types.find(b.names[i]);
      out.type = it != variable_types.end() && it->second.named ? locOf(*it->second.named) : 0;
      identify(out, d);
      declarations.push(out);
    }
    return;
  }
  case DeclTreeKind::Function: {
    const auto &f = *as<FunctionTree>(&of);
    if (f.is_guide)
      return;
    out.is_definition = f.is_definition;
    if (f.specifiers)
      out.storage = f.specifiers->storage;
    // Only the declaration in the class says that it is static.
    const DeclTree *const first = symbol ? patternOf(firstOf(*symbol)) : nullptr;
    const bool is_static =
        as<FunctionTree>(first && first->kind == DeclTreeKind::Function ? first : &of)->isStaticMember();
    out.kind = f.function_kind == FunctionKind::Constructor  ? Declaration::Constructor
               : f.function_kind == FunctionKind::Destructor ? Declaration::Destructor
               : f.function_kind == FunctionKind::Conversion ? Declaration::Conversion
               : !is_member                                  ? Declaration::Function
               : is_static                                   ? Declaration::StaticMethod
                                                             : Declaration::Method;
    if (out.kind == Declaration::Conversion) {
      // The type as it is written.
      std::string text = "operator";
      for (uint32_t i = d.base + of.extent.at + 1; !u.tokens[i].is(Tok::LParen); ++i) {
        const Token &t = u.tokens[i];
        const bool is_word = t.is(Tok::Identifier) || isKeyword(t.kind);
        text += (is_word && isalnum(text.back()) ? " " : "") +
                std::string(t.is(Tok::Identifier) ? t.ident->name : spelling(t.kind));
      }
      out.name = &u.identifiers.get(text);
    } else if (is_member && out.kind == Declaration::Constructor) {
      out.name = scope->owner->name;
    } else if (is_member && out.kind == Declaration::Destructor && scope->owner->name) {
      out.name = &u.identifiers.get("~" + std::string(scope->owner->name->name));
    }
    // What a block declares with linkage belongs to the namespace.
    if (!is_member)
      out.parent = namespaceOf(scope);
    // The class of a lambda is not declared.
    if (is_lambda)
      out.parent = parentOf(nullptr);
    identify(out, d);
    declarations.push(out);
    if (f.is_definition)
      for (const ParamTree *p : f.params)
        if (p->name && !p->sized) {
          Declaration param = {loc(p->extent.at),
                               loc(p->extent.first),
                               loc(p->extent.last),
                               loc(p->extent.at),
                               is_lambda ? parentOf(nullptr) : out.declared,
                               typeNamed(p->type),
                               p->name,
                               Declaration::Parameter,
                               true};
          param.tree = p;
          identify(param, *p);
          declarations.push(param);
        }
    return;
  }
  case DeclTreeKind::Class: {
    const auto &c = *as<ClassTree>(&of);
    out.kind = c.key == Tok::Union   ? Declaration::Union
               : c.key == Tok::Class ? Declaration::Class
                                     : Declaration::Struct;
    out.is_definition = c.is_definition;
    break;
  }
  case DeclTreeKind::Enum: {
    const auto &e = *as<EnumTree>(&of);
    out.kind = Declaration::Enum, out.is_definition = e.is_definition;
    identify(out, d);
    declarations.push(out);
    for (const EnumeratorTree *x : e.enumerators) {
      Declaration value = {loc(x->extent.at),
                           loc(x->extent.first),
                           loc(x->extent.last),
                           loc(x->extent.at),
                           out.declared,
                           0,
                           x->name,
                           Declaration::Enumerator,
                           true};
      noteNumber(value, *x);
      identify(value, *x);
      declarations.push(value);
    }
    return;
  }
  case DeclTreeKind::Typedef:
    out.kind = Declaration::TypeAlias;
    out.type = typeNamed(as<TypedefTree>(&of)->type);
    break;
  case DeclTreeKind::TemplateParam: {
    const auto &p = *as<TemplateParamTree>(&of);
    // "auto" as the type of a parameter of a function declares none.
    if (!of.name || p.is_invented)
      return;
    out.kind = p.param_kind == SymbolKind::TypeParam       ? Declaration::TemplateTypeParameter
               : p.param_kind == SymbolKind::TemplateParam ? Declaration::TemplateTemplateParameter
                                                           : Declaration::NonTypeTemplateParameter;
    out.type = typeNamed(p.type);
    break;
  }
  case DeclTreeKind::Using: {
    if (!of.name)
      return;
    out.kind = Declaration::Using, out.declared = out.loc, out.is_definition = false;
    // Of an inherited constructor, that of the base.
    if (const NameTree *const target = as<UsingTree>(&of)->target; of.name->name.starts_with('{') && target->scope())
      out.name = target->scope()->id;
    uint32_t i = d.base + d.extent.first;
    while (i && !u.tokens[i].is(Tok::Using))
      --i;
    out.first = u.tokens[i].loc;
    break;
  }
  case DeclTreeKind::Template:
    if (!as<TemplateTree>(&of)->value || !of.name)
      return;
    out.kind = Declaration::Concept;
    out.last = loc(as<TemplateTree>(&of)->value->extent.last);
    break;
  default:
    return;
  }
  // The extent of an alias or a variable ends in front of the semicolon.
  if (of.kind != DeclTreeKind::Class && of.kind != DeclTreeKind::Enum && u.tokens[d.base + d.extent.last].is(Tok::Semi))
    out.last = loc(d.extent.last - 1);
  identify(out, d);
  declarations.push(out);
}

// Outer expressions come first, and what is converted is mostly the outer one.
void References::notePlaces(const ExprTree &e, uint32_t base) {
  const uint32_t first = base + e.extent.first;
  SourceLoc start = u.tokens[first].loc;
  if (e.kind == ExprKind::New) {
    if (const TypeTree *t = e.allocation->type; t && t->kind == TypeTreeKind::Name)
      start = u.tokens[base + t->name->extent.at].loc;
  }
  if (const SourceLoc at = u.tokens[base + e.extent.at].loc; at != start)
    places.try_emplace(at, start);
  if (first)
    if (const Token &before = u.tokens[first - 1]; before.is(Tok::Return) || before.is(Tok::CoReturn))
      places.try_emplace(before.loc, start);
}

void References::addPreprocessing() {
  if (!u.preprocessing)
    return;
  for (const PreprocessingRecord::Include &i : u.preprocessing->includes)
    u.client.include(i.first, i.last, i.file->path);
  for (const PreprocessingRecord::Skipped &s : u.preprocessing->skipped)
    u.client.skipped(s.first, s.last);
  for (const PreprocessingRecord::Definition &m : u.preprocessing->definitions) {
    Declaration d;
    d.loc = d.first = d.declared = m.loc;
    d.last = m.last;
    d.name = m.name;
    d.kind = Declaration::Macro;
    d.is_definition = true;
    d.id = identifyMacro(m);
    declarations.push(d);
  }
}

void References::addBodyNames() {
  if (!u.preprocessing || u.preprocessing->spelled.empty())
    return;
  auto key = [](const PreprocessingRecord::Spelled &s) { return std::pair(s.at, s.name); };
  OwnedVec<PreprocessingRecord::Spelled> names;
  for (const PreprocessingRecord::Spelled &s : u.preprocessing->spelled)
    names.push(s);
  std::ranges::sort(names, {}, key);
  const uint32_t num = found.size();
  for (uint32_t i = 0; i != num; ++i) {
    const Reference r = found[i];
    for (const PreprocessingRecord::Spelled &s : std::ranges::equal_range(names, std::pair(r.loc, r.name), {}, key))
      found.push({s.loc, r.declared, 0, r.name, 0, true});
  }
}

// The constructors and conversions that were chosen, each in the innermost span around it.
void References::addUnspelled(OwnedVec<Span> &spans) {
  OwnedVec<hir::Reference> calls;
  for (const auto &[place, list] : choices) {
    if (constructors.contains(place))
      continue;
    const auto it = places.find(place);
    const SourceLoc loc = it != places.end() ? it->second : place;
    for (const Choice &c : list)
      if (c.unspelled && c.declared != loc)
        calls.push({loc, c.declared, 0, c.unspelled, Reference::Call | Reference::Implicit});
  }
  // The calls of constructors that forwarding functions make for their callers.
  for (const ForwardingCall &call : forwarding_calls) {
    SmallVector<const Function *, 8> reached = {call.callee};
    for (size_t i = 0; i != reached.size(); ++i) {
      const auto it = forwarding.find(reached[i]);
      if (it == forwarding.end())
        continue;
      for (const Function *next : it->second.calls)
        if (std::ranges::find(reached, next) == reached.end())
          reached.push_back(next);
      for (const Function *constructor : it->second.constructors)
        if (const SourceLoc declared = locOf(*constructor))
          calls.push({call.loc, declared, 0, writtenName(*constructor), Reference::Call | Reference::Implicit});
    }
  }
  // The uses of macros get their containers here as well.
  if (u.preprocessing)
    for (const PreprocessingRecord::Use &use : u.preprocessing->uses)
      calls.push({use.loc, use.definition, 0, use.name, 0});
  std::ranges::sort(calls, {}, &Reference::loc);
  std::ranges::sort(spans, {}, &Span::first);
  OwnedVec<Span> open;
  size_t next = 0;
  auto close = [&](SourceLoc loc) {
    while (!open.empty() && open.back().last < loc)
      open.shrink(open.size() - 1);
  };
  for (Reference &r : calls) {
    for (; next != spans.size() && spans[next].first <= r.loc; ++next)
      close(spans[next].first), open.push(spans[next]);
    close(r.loc);
    uint32_t i = open.size();
    // A macro at the first token of a span, which has no roles, makes what is there and is not in it.
    while (!r.roles && i && open[i - 1].first == r.loc)
      --i;
    r.container = i ? open[i - 1].declared : 0;
    found.push(r);
  }
}

void References::declareUndefined() {
  std::unordered_set<SourceLoc> at_names;
  for (const Declaration &d : declarations)
    at_names.insert(d.loc);
  for (const ClassTree *c : undefined_classes) {
    auto loc = [&](uint32_t token) { return u.tokens[c->base + token].loc; };
    const SourceLoc at = loc(c->extent.at);
    if (at_names.contains(at))
      continue;
    const Declaration::Kind kind = c->key == Tok::Union   ? Declaration::Union
                                   : c->key == Tok::Class ? Declaration::Class
                                                          : Declaration::Struct;
    const Declaration line = {at,
                              loc(c->extent.first),
                              loc(c->extent.last),
                              at,
                              parentOf(c->symbol ? c->symbol->scope : c->scope),
                              0,
                              c->name,
                              kind,
                              false};
    identify(line, *c);
    declarations.push(line);
  }
}

void References::send() {
  uint32_t base = 0;
  auto loc = [&](const Extent &e) { return u.tokens[base + e.at].loc; };
  NameWalker walker;
  walker.with_declarations = true;
  // Names whose place says where to look for them, with the masks of what is in front of them.
  std::unordered_map<const NameTree *, std::pair<const Symbol *, DepthMask>> members;
  // What the expression or declaration around a name says about it.
  std::unordered_map<const NameTree *, uint8_t> roles;
  // By the name of its callee, a dependent call and whether a const member function has it.
  std::unordered_map<const NameTree *, std::pair<const ExprTree *, bool>> calls;
  // The last token of the const member function that the walk came to last.
  uint32_t const_end = 0;
  auto mark = [&](const ExprTree *e, uint8_t role) {
    while (e->kind == ExprKind::Paren || e->kind == ExprKind::Cast || e->kind == ExprKind::NamedCast)
      e = e->a();
    if (e->kind == ExprKind::Name || e->kind == ExprKind::Member)
      roles[e->name] |= role;
  };
  container = &walker.container;
  std::ranges::sort(reads);
  walker.name = [&](const NameTree &n) {
    num_steps = max_steps;
    const auto it = members.find(&n);
    const auto [s, mask] = it != members.end() ? it->second : std::pair(symbolOf(n), n.mask);
    const auto role = roles.find(&n);
    const auto call = calls.find(&n);
    if (n.id)
      addName(loc(n.extent), n, s, s && call != calls.end() ? calledBy(s, *call->second.first, call->second.second) : s,
              mask, role != roles.end() ? role->second : 0);
  };
  walker.expression = [&](const ExprTree &e) {
    num_steps = max_steps;
    notePlaces(e, base);
    if (e.kind == ExprKind::Designated && !e.b()) {
      const Token &first = u.tokens[base + e.extent.at];
      if (const Choice *const c = chosenAt(first.loc, e.word))
        add((&first)[first.is(Tok::Dot)].loc, e.word, c->declared);
    } else if (e.kind == ExprKind::Member && !e.name->symbol && !e.name->scope()) {
      members[e.name] = {memberOf(e), e.mask};
    }
    if (e.kind == ExprKind::Call && e.mask & ~UsesFrame &&
        (e.a()->kind == ExprKind::Name || e.a()->kind == ExprKind::Member))
      calls[e.a()->name] = {&e, base + e.extent.at < const_end};
    // An object that has an operator() is not itself called.
    if (!addOperator(e, base) && e.kind == ExprKind::Call)
      mark(e.a(), Reference::Call);
    else if (e.kind == ExprKind::Binary && Overloading::isAssignment(e.op))
      mark(e.a(), e.op == Tok::Equal ? Reference::Write : Reference::Read | Reference::Write);
    else if ((e.kind == ExprKind::Unary || e.kind == ExprKind::Postfix) &&
             (e.op == Tok::PlusPlus || e.op == Tok::MinusMinus))
      mark(e.a(), Reference::Read | Reference::Write);
    else if (e.kind == ExprKind::Unary && e.op == Tok::Amp)
      mark(e.a(), Reference::Address);
    return true;
  };
  OwnedVec<Span> spans;
  // A class that is defined in the type of a member is in the tree twice, and the walk would double with each level.
  std::unordered_set<const DeclTree *> walked;
  walker.declaration = [&](const DeclTree &d) {
    if ((d.kind == DeclTreeKind::Class || d.kind == DeclTreeKind::TemplateParam) && !walked.insert(&d).second)
      return false;
    if (const auto *t = d.kind == DeclTreeKind::Template ? as<TemplateTree>(&d) : nullptr;
        t && t->pattern && (t->is_specialization || t->is_member_specialization))
      specializations.insert(t->pattern);
    addDeclaration(d);
    declare(d, walker.isLambdaCall());
    if (const DeclTree *const f = d.kind == DeclTreeKind::Template ? as<TemplateTree>(&d)->pattern : &d;
        f && f->kind == DeclTreeKind::Function && as<FunctionTree>(f)->type->function->quals & QualType::Const)
      const_end = d.base + d.extent.last;
    if (d.kind == DeclTreeKind::Function && as<FunctionTree>(&d)->function_kind == FunctionKind::Constructor)
      constructors.insert(u.tokens[d.base + d.extent.at].loc);
    const DeclTree *const of = d.kind == DeclTreeKind::Template ? as<TemplateTree>(&d)->pattern : &d;
    if (!walker.isLambdaCall() && of && (of->kind == DeclTreeKind::Class || of->kind == DeclTreeKind::Function) &&
        d.symbol)
      spans.push({u.tokens[d.base + d.extent.first].loc, u.tokens[d.base + d.extent.last].loc, declaredBy(d)});
    if (d.kind == DeclTreeKind::Class)
      for (const BaseTree &b : as<ClassTree>(&d)->bases)
        if (b.type && b.type->kind == TypeTreeKind::Name)
          roles[b.type->name] |= Reference::Base;
    const Scope *const s = d.symbol ? d.symbol->scope : nullptr;
    if (d.kind == DeclTreeKind::Function && s && s->kind == Scope::Class)
      for (const MemberInitTree &m : as<FunctionTree>(&d)->inits)
        // A member of an anonymous union is a using-declaration in the class.
        if (const Symbol *const field =
                targetOf(m.name->isQualified() || m.name->has_args ? nullptr : s->findKnown(m.name->id));
            field && field->kind == SymbolKind::Field)
          members[m.name] = {field, 0}, roles[m.name] |= Reference::Write;
    return true;
  };
  for (const auto &[first, n] : names)
    base = first, walker.walk(n);
  for (const DeclTree *t : trees)
    base = t->base, walker.walk(t);
  // Last, so that a parameter that is in a tree is walked there.
  for (const DeclTree *p : listed_params)
    base = p->base, walker.walk(p);
  addUnspelled(spans);
  addBodyNames();
  auto key = [](const Reference &r) { return std::tuple(r.loc, r.declared, r.name); };
  // A type in front of several declarators is in the first function.
  std::ranges::stable_sort(found, {}, key);
  uint32_t n = 0;
  for (const Reference &r : found)
    if (n && key(found[n - 1]) == key(r))
      found[n - 1].roles |= r.roles;
    else
      found[n++] = r;
  found.shrink(n);
  declareUndefined();
  addPreprocessing();
  // An enumeration that is defined in the type of a member is walked twice.
  auto place = [](const Declaration &d) { return std::tuple(d.loc, d.kind, d.name); };
  std::ranges::stable_sort(declarations, {}, place);
  declarations.shrink(std::ranges::unique(declarations, {}, place).begin() - declarations.begin());
  for (Declaration &d : declarations)
    if (const auto it = ids.find(d.declared); it != ids.end())
      d.id = it->second;
  size_t next = 0;
  auto declareUpTo = [&](SourceLoc last) {
    for (; next != declarations.size() && declarations[next].loc <= last; ++next)
      u.client.declare(declarations[next]);
  };
  for (const Reference &r : found)
    declareUpTo(r.loc), u.client.refer(r);
  declareUpTo(~SourceLoc(0));
}
} // namespace lamvil::front
