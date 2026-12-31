//===- References.cpp - What each name in the source means ----------------===//
#include "Front/References.h"
#include "Front/Initialization.h"
#include "Front/Parser.h"
#include <tuple>

namespace lamvil::front {
using hir::Reference;

constexpr unsigned max_steps = 64;

static const TypeTree *withoutReference(const TypeTree *t) {
  while (t && (t->kind == TypeTreeKind::LValueReference || t->kind == TypeTreeKind::RValueReference ||
               t->kind == TypeTreeKind::Qualified))
    t = t->element;
  return t;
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
  if (const Symbol *const s = c->inner->findKnown(id))
    return s;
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

const ClassTree *References::classOf(const Symbol *s) {
  s = targetOf(const_cast<Symbol *>(s));
  const DeclTree *const t = s ? patternOf(*s) : nullptr;
  if (t && t->kind == DeclTreeKind::TemplateParam)
    return classOf(as<TemplateParamTree>(t)->default_arg.type);
  if (!t || (t->kind != DeclTreeKind::Class && t->kind != DeclTreeKind::Typedef))
    return nullptr;
  return t->kind == DeclTreeKind::Class ? as<ClassTree>(t)->definition : classOf(as<TypedefTree>(t)->type);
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

// Of a variable, or the result of a function.
const TypeTree *References::typeOf(const Symbol *s) {
  s = targetOf(const_cast<Symbol *>(s));
  const DeclTree *const t = s ? patternOf(*s) : nullptr;
  if (!t || !num_steps)
    return nullptr;
  --num_steps;
  if (t->kind == DeclTreeKind::Function)
    return as<FunctionTree>(t)->type->element;
  if (!ValueTree::isKind(t->kind))
    return nullptr;
  const auto &v = *as<ValueTree>(t);
  const TypeTree *const type = withoutReference(v.type);
  return type && type->kind == TypeTreeKind::Auto && v.init.size() == 1 ? typeOf(*v.init[0]) : type;
}

const TypeTree *References::typeOf(const ExprTree &e) {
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
    return e.op == Tok::Star ? elementOf(typeOf(*e.a())) : nullptr;
  case ExprKind::Subscript:
    return elementOf(typeOf(*e.a()));
  case ExprKind::Cast:
  case ExprKind::NamedCast:
  case ExprKind::Construct:
    return e.type;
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
  return u.tokens[t->base + t->extent.at].loc;
}

SourceLoc References::locOf(const Decl &d) const {
  const DeclTree *const t = treeOf(d);
  return t ? locOf(*t) : d.loc;
}

SourceLoc References::declarationOf(const Symbol &symbol) const {
  const Symbol *s = &symbol;
  for (;;) {
    const TemplateTree *const own = s->is_injected ? as<ClassTree>(s->tree)->tmpl : nullptr;
    if (s->kind == SymbolKind::Set)
      s = s->set()[0];
    else if (s->target())
      s = s->target();
    else if (own && own->primary)
      s = own->primary;
    else if (s->kind == SymbolKind::Typedef && s->prev && s->prev->kind == SymbolKind::Typedef)
      s = s->prev;
    else
      break;
  }
  if (s->kind == SymbolKind::Namespace)
    return s->members()->entity() ? s->members()->entity()->loc : 0;
  if (const auto *b = s->tree && s->tree->kind == DeclTreeKind::Binding ? as<BindingTree>(s->tree) : nullptr)
    for (size_t i = 0; i != b->names.size(); ++i)
      if (b->names[i] == s)
        return u.tokens[b->base + b->places[i]].loc;
  return s->tree ? locOf(*s->tree) : s->entity ? s->entity->loc : 0;
}

void References::choose(const Cx &cx, SourceLoc loc, const Decl &d, bool is_guess) {
  if (!loc || !d.name)
    return;
  // What a default argument or member initializer calls where it is used is where it is written.
  loc = cx.errors->written(loc);
  Choice &c = choices[{loc, d.name}];
  // The variables of parameters are those of the first declaration of the function.
  is_guess |=
      d.kind == DeclKind::Variable ? !as<Variable>(d).is_static_member : isFunctionLike(&d) && cx.errors->isQuiet();
  if (!c.declared || (c.is_guess && !is_guess)) {
    const auto *f = d.kind == DeclKind::Function ? &static_cast<const Function &>(d) : nullptr;
    const Identifier *unspelled = nullptr;
    if (f && !f->is_implicit && f->function_kind == FunctionKind::Constructor)
      unspelled = f->parent->name;
    else if (f && f->function_kind == FunctionKind::Conversion)
      // All conversion functions have one name in the class.
      unspelled = &u.identifiers.get("operator " + u.print(f->type->element));
    c = {locOf(d), is_guess, isFunctionLike(&d), f && f->is_virtual, unspelled};
  }
}

void References::add(SourceLoc loc, const Identifier *name, SourceLoc declared, uint8_t roles) {
  if (!declared || declared == loc)
    return;
  const DeclTree *const c = container ? *container : nullptr;
  found.push({loc, declared, c ? declarationOf(*c->symbol) : 0, name, roles});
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

void References::addName(SourceLoc loc, const NameTree &n, const Symbol *s, DepthMask mask, uint8_t roles) {
  const auto it = choices.find({loc, n.id});
  // An instance knows which function a name means, but its class can be a specialization that has other members.
  const bool is_overloaded = !s || (s->prev && declaresFunction(*s)) || s->kind == SymbolKind::Set;
  const bool is_open = !is_overloaded && !n.symbol && mask & ~UsesFrame;
  const bool is_chosen = it != choices.end() && !is_open && (!it->second.is_guess || !n.symbol);
  // What names a class in another way is not the base, except a member of an unknown class.
  if (s &&
      ((s->kind == SymbolKind::Typedef && !(n.isQualified() && mask & ~UsesFrame)) || s->kind == SymbolKind::TypeParam))
    roles &= ~Reference::Base;
  // A call that returns a reference is read at the name of the function, which is not.
  const bool is_value =
      is_chosen ? !it->second.is_function : !s || s->kind == SymbolKind::Variable || s->kind == SymbolKind::Field;
  if (is_value && std::ranges::binary_search(reads, loc))
    roles |= Reference::Read;
  // As to clang, also if the class of the object is known.
  if (roles & Reference::Call && !n.isQualified() && (is_chosen ? it->second.is_virtual : s && isVirtualFunction(*s)))
    roles |= Reference::Dynamic;
  add(loc, n.id, is_chosen ? it->second.declared : s ? declarationOf(*s) : 0, roles);
}

// The function that an operator calls, unless that depends on the types of an instance.
bool References::addOperator(const ExprTree &e, uint32_t base) {
  uint32_t at = e.extent.at;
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
    break;
  case ExprKind::Member:
    wanted = u.lookup.special("operator->"), at = e.a()->extent.last + 1;
    break;
  default:
    return false;
  }
  if (e.mask & ~UsesFrame)
    return false;
  const SourceLoc loc = u.tokens[base + e.extent.at].loc;
  bool is_found = false;
  for (auto it = choices.lower_bound({loc, nullptr}); it != choices.end() && it->first.first == loc; ++it)
    // No conversion function and no operator new.
    if (const Identifier *id = it->first.second;
        wanted ? id == wanted : id->name.starts_with("operator") && id->name[8] != ' ')
      add(u.tokens[base + at].loc, id, it->second.declared, Reference::Call), is_found = true;
  return is_found;
}

// Others than the first one name that, and constructors and destructors their class.
void References::addDeclaration(const DeclTree &d) {
  if (!d.name || !d.symbol)
    return;
  const SourceLoc loc = u.tokens[d.base + d.extent.at].loc;
  add(loc, d.name, declarationOf(*d.symbol));
  if (d.kind != DeclTreeKind::Function)
    return;
  const auto &f = *as<FunctionTree>(&d);
  const bool is_destructor = f.function_kind == FunctionKind::Destructor;
  const Scope *const s = d.symbol->scope;
  if ((is_destructor || f.function_kind == FunctionKind::Constructor) && s && s->kind == Scope::Class)
    add(u.tokens[d.base + d.extent.at + is_destructor].loc, s->owner->name, locOf(*s->owner));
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

// The constructors and conversions that were chosen, each in the innermost span around it.
void References::addUnspelled(OwnedVec<Span> &spans) {
  OwnedVec<hir::Reference> calls;
  for (const auto &[key, c] : choices) {
    SourceLoc loc = key.first;
    if (!c.unspelled || !c.declared || constructors.contains(loc))
      continue;
    if (const auto it = places.find(loc); it != places.end())
      loc = it->second;
    if (c.declared != loc)
      calls.push({loc, c.declared, 0, c.unspelled, Reference::Call | Reference::Implicit});
  }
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
    r.container = open.empty() ? 0 : open.back().declared;
    found.push(r);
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
    if (n.id)
      addName(loc(n.extent), n, s, mask, role != roles.end() ? role->second : 0);
  };
  walker.expression = [&](const ExprTree &e) {
    num_steps = max_steps;
    notePlaces(e, base);
    if (e.kind == ExprKind::Designated && !e.b()) {
      const Token &first = u.tokens[base + e.extent.at];
      if (const auto it = choices.find({first.loc, e.word}); it != choices.end())
        add((&first)[first.is(Tok::Dot)].loc, e.word, it->second.declared);
    } else if (e.kind == ExprKind::Member && !e.name->symbol && !e.name->scope()) {
      members[e.name] = {memberOf(e), e.mask};
    }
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
  walker.declaration = [&](const DeclTree &d) {
    addDeclaration(d);
    if (d.kind == DeclTreeKind::Function && as<FunctionTree>(&d)->function_kind == FunctionKind::Constructor)
      constructors.insert(u.tokens[d.base + d.extent.at].loc);
    const DeclTree *const of = d.kind == DeclTreeKind::Template ? as<TemplateTree>(&d)->pattern : &d;
    if (!walker.isLambdaCall() && of && (of->kind == DeclTreeKind::Class || of->kind == DeclTreeKind::Function) &&
        d.symbol)
      spans.push(
          {u.tokens[d.base + d.extent.first].loc, u.tokens[d.base + d.extent.last].loc, declarationOf(*d.symbol)});
    if (d.kind == DeclTreeKind::Class)
      for (const BaseTree &b : as<ClassTree>(&d)->bases)
        if (b.type && b.type->kind == TypeTreeKind::Name)
          roles[b.type->name] |= Reference::Base;
    const Scope *const s = d.symbol ? d.symbol->scope : nullptr;
    if (d.kind == DeclTreeKind::Function && s && s->kind == Scope::Class)
      for (const MemberInitTree &m : as<FunctionTree>(&d)->inits)
        if (const Symbol *const field = m.name->isQualified() || m.name->has_args ? nullptr : s->findKnown(m.name->id);
            field && field->kind == SymbolKind::Field)
          members[m.name] = {field, 0}, roles[m.name] |= Reference::Write;
  };
  for (const auto &[first, n] : names)
    base = first, walker.walk(n);
  for (const DeclTree *t : trees)
    base = t->base, walker.walk(t);
  addUnspelled(spans);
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
  for (const Reference &r : found)
    u.client.refer(r);
}
} // namespace lamvil::front
