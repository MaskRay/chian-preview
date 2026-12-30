//===- Names.cpp - Scopes and names of C++ --------------------------------===//
#include "Parse/Parser.h"

using namespace lamvil;
using namespace lamvil::hir;

//===----------------------------------------------------------------------===//
// Scopes
//===----------------------------------------------------------------------===//

Decl *&DeclScope::slot(const Identifier *name, Arena &arena) {
  if (2 * (count + 1) > table.size()) {
    std::span<Decl *> old = table;
    std::vector<Decl *> empty(old.empty() ? 8 : 2 * old.size(), nullptr);
    table = arena.copy(std::span<Decl *const>(empty));
    for (Decl *d : old)
      if (d) {
        uint32_t i = slotOf(d->name);
        while (table[i])
          i = (i + 1) & (table.size() - 1);
        table[i] = d;
      }
  }
  uint32_t i = slotOf(name);
  while (table[i] && table[i]->name != name)
    i = (i + 1) & (table.size() - 1);
  return table[i];
}

void Parser::declareHere(Decl *d) {
  if (!isBlockScope())
    return declare(d, *names);
  bind(d);
  if (d->kind == DeclKind::Record || d->kind == DeclKind::Enum)
    bind(d, /*is_tag=*/true);
}

void Parser::declare(Decl *d, DeclScope &scope) {
  d->scope = &scope;
  d->access = scope.kind == DeclScope::Class ? access : Access::Public;
  if (!d->order)
    d->order = position();
  if (!d->name)
    return;
  Decl *&slot = scope.slot(d->name, arena);
  if (!slot) {
    slot = d;
    ++scope.count;
    return;
  }
  if (isTypeLikeDecl(d)) {
    // Another declaration hides the type.
    Decl *last = slot;
    while (last->next)
      last = last->next;
    last->next = d;
  } else if (isTypeLikeDecl(slot)) {
    d->next = slot;
    slot = d;
  } else {
    // Behind the other functions, and before a type.
    Decl *last = slot;
    while (last->next && !isTypeLikeDecl(last->next))
      last = last->next;
    d->next = last->next;
    last->next = d;
  }
}

// What can be in front of "::", or behind "struct".
static bool isScopeDecl(const Decl *d) {
  return isTypeLikeDecl(d) || targetOf(const_cast<Decl *>(d))->kind == DeclKind::Namespace;
}

Decl *Parser::findIn(const DeclScope &scope, const Identifier *id) {
  Decl *d = find(scope, id);
  if (scope.kind != DeclScope::Namespace) {
    while (d && is_scope_wanted && !isScopeDecl(d))
      d = d->next;
    return d;
  }
  const uint32_t here = position();
  while (d && (d->is_hidden || d->order >= here || (is_namespace_wanted && targetOf(d)->kind != DeclKind::Namespace) ||
               (is_scope_wanted && !isScopeDecl(d))))
    d = d->next;
  return d;
}

// One chain for the declarations of several scopes.
Decl *Parser::joinResults(std::span<Decl *const> found, const Identifier *id) {
  if (found.empty())
    return nullptr;
  // Behind the same function each scope can have others.
  bool is_same = true;
  for (Decl *d : found)
    is_same &= d == found[0] || (targetOf(d) == targetOf(found[0]) && !isFunctionLike(d));
  if (is_same)
    return found[0];
  // Only in its own scope a function or variable hides a type.
  auto is_other = [&](Decl *d) {
    const Decl *const x = targetOf(d), *const y = targetOf(found[0]);
    if (x == y || (isFunctionLike(d) && isFunctionLike(found[0])))
      return false;
    return !isTypeLikeDecl(x) || !isTypeLikeDecl(y) || !x->type || !y->type || !isSame(x->type, y->type);
  };
  if (!is_probing_names && std::ranges::any_of(found, is_other)) {
    // In front of "::" only scopes count.
    const Token *const name = t->is(Tok::Identifier) && t->ident == id ? t : t - 1;
    std::vector<Decl *> scopes;
    if (name[1].is(Tok::ColonColon))
      std::ranges::copy_if(found, std::back_inserter(scopes), isScopeDecl);
    if (!scopes.empty() && scopes.size() != found.size())
      return joinResults(scopes, id);
    fail(t->loc, "reference to '" + std::string(id->name) + "' is ambiguous");
    return nullptr;
  }
  Decl *first = nullptr, **last = &first;
  for (Decl *d : found) {
    if (!isFunctionLike(d)) {
      if (isTypeLikeDecl(d) && found.size() > 1)
        for (Decl *o : found)
          if (o != d && isTypeLikeDecl(o) && targetOf(o)->type && targetOf(d)->type &&
              targetOf(o)->type->canonical == targetOf(d)->type->canonical)
            return d;
      if (!first && d == found.back())
        return d;
      continue;
    }
    auto *u = arena.create<UsingDecl>();
    u->kind = DeclKind::Using, u->name = d->name, u->loc = d->loc, u->target = d, u->order = ~0u;
    *last = u;
    last = &u->next;
  }
  return first ? first : found[0];
}

void Parser::findInNamespace(DeclScope &scope, const Identifier *id, SmallVectorImpl<Decl *> &found,
                             SmallVectorImpl<const DeclScope *> &visited, bool with_directives) {
  if (std::find(visited.begin(), visited.end(), &scope) != visited.end())
    return;
  visited.push_back(&scope);
  const size_t before = found.size();
  if (Decl *d = findIn(scope, id))
    found.push_back(d);
  auto is_inline = [](const DeclScope *s) {
    return s->owner && static_cast<const NamespaceDecl *>(s->owner)->is_inline;
  };
  for (auto [s, order] : scope.nominated)
    if (is_inline(s) && s->parent == &scope)
      findInNamespace(*s, id, found, visited, with_directives);
  if (found.size() != before || !with_directives)
    return;
  for (auto [s, order] : scope.nominated)
    if (order < position() && (!is_inline(s) || s->parent != &scope))
      findInNamespace(*s, id, found, visited, true);
}

Decl *Parser::lookupInScopeOf(DeclScope &scope, const Identifier *id) {
  if (scope.kind == DeclScope::Class)
    return lookupMember(*static_cast<Record *>(scope.owner), id);
  if (scope.kind != DeclScope::Namespace || scope.nominated.empty())
    return findIn(scope, id);
  SmallVector<Decl *, 8> found;
  SmallVector<const DeclScope *, 16> visited;
  findInNamespace(scope, id, found, visited, true);
  return joinResults(found, id);
}

// Calls `fn` with what the class or, without that, each of its bases declares. A false result ends it.
// Members of the class itself count that are declared before the token `limit`.
template <class Fn>
bool Parser::visitMembers(Record &r, const Identifier *id, bool is_plain_name, uint32_t limit, Fn &fn) {
  Decl *own = find(r.members, id);
  while (own && own->order >= limit)
    own = own->next;
  if (own)
    return fn(own);
  for (const BaseClass &b : r.bases)
    if (!is_plain_name || !b.is_dependent)
      if (!visitMembers(*b.record, id, is_plain_name && b.record->member_of, ~0u, fn))
        return false;
  return true;
}

// Several bases have the name: a class hides those of the classes that it is derived from.
Decl *Parser::mergeMembers(Record &r, const Identifier *id, bool is_plain_name, uint32_t limit) {
  // With the last virtual base on the way to it, or null.
  std::vector<std::pair<Decl *, const Record *>> found;
  auto visit = [&](auto &self, Record &c, bool is_plain, uint32_t end, const Record *through) -> void {
    Decl *own = find(c.members, id);
    while (own && own->order >= end)
      own = own->next;
    if (own) {
      if (std::find(found.begin(), found.end(), std::pair(own, through)) == found.end())
        found.push_back({own, through});
      return;
    }
    for (const BaseClass &b : c.bases)
      if (!is_plain || !b.is_dependent)
        self(self, *b.record, is_plain && b.record->member_of, ~0u, b.is_virtual ? b.record : through);
  };
  visit(visit, r, is_plain_name, limit, nullptr);
  auto record_of = [](const Decl *x) { return static_cast<const Record *>(x->scope->owner); };
  std::vector<Decl *> visible;
  // Only what is in a virtual base is one object, which the class of another may be derived from.
  for (auto [d, through] : found)
    if (!through || std::ranges::none_of(found, [&](auto &o) { return isDerivedFrom(*record_of(o.first), *through); }))
      visible.push_back(d);
  // The names of classes from one template in themselves: together with arguments they are the template.
  auto template_of = [](const Decl *x) {
    const auto *r = x->kind == DeclKind::Record ? static_cast<const Record *>(x) : nullptr;
    return r && r->instance ? r->instance->from : nullptr;
  };
  const Decl *y = targetOf(visible[0]);
  for (Decl *d : visible)
    if (const Decl *x = targetOf(d); x != y && !(isTypeLikeDecl(x) && isTypeLikeDecl(y) && x->type == y->type) &&
                                     !(template_of(x) && template_of(x) == template_of(y)) && !is_probing_names) {
      fail(t->loc, "member '" + std::string(id->name) + "' found in multiple base classes of different types");
      return nullptr;
    }
  return visible[0];
}

// `is_plain_name`: in the class itself, where dependent bases are not looked at.
Decl *Parser::lookupMember(Record &r, const Identifier *id, bool is_plain_name, uint32_t limit) {
  if (!r.is_complete && !r.is_being_defined) {
    // The class may declare these itself.
    const std::string_view name = id->name;
    name[0] == '{' || name[0] == '~' || name == "operator=" ? completeRecord(r) : readNames(r);
  }
  Decl *found = nullptr;
  auto note = [&](Decl *d) {
    const bool is_other = found && found != d;
    found = is_other ? nullptr : d;
    return !is_other;
  };
  if (!visitMembers(r, id, is_plain_name, limit, note))
    return mergeMembers(r, id, is_plain_name, limit);
  return found;
}

// A member of the class that is no scope does not hide one of a base.
Decl *Parser::findScopeInBases(const Record &r, const Identifier *id) {
  for (const BaseClass &b : r.bases) {
    for (Decl *d = find(b.record->members, id); d; d = d->next)
      if (isScopeDecl(d))
        return d;
    if (Decl *d = findScopeInBases(*b.record, id))
      return d;
  }
  return nullptr;
}

Decl *Parser::findUnqualified(const Identifier *id) {
  auto *local = static_cast<Decl *>(id->decl);
  if (local && local->depth <= hidden_depth)
    local = nullptr;
  // Namespaces of using-directives, whose names appear in the nearest scope around both.
  SmallVector<std::pair<DeclScope *, const DeclScope *>, 8> directives;
  auto add_directives = [&](DeclScope *from, DeclScope *s) {
    for (const DeclScope *outer = from; outer; outer = outer->parent) {
      const DeclScope *around = s;
      while (around && around != outer)
        around = around->parent;
      if (around) {
        directives.push_back({s, around});
        return;
      }
    }
  };
  // As findIn(), without the directives behind this place.
  auto add_nominated = [&](DeclScope *from, const DeclScope &in) {
    for (auto [s, order] : in.nominated)
      if (order < position())
        add_directives(from, s);
  };
  DeclScope *s = names;
  for (auto [nominated, depth] : block_directives)
    add_directives(s, nominated);
  bool is_replaced = false;
  for (; s; s = s->parent) {
    if (s->kind == DeclScope::Template) {
      if (is_replaced)
        continue;
      is_replaced = s->replaces_parameters;
    }
    if (local && local->depth > s->depth && !(is_namespace_wanted && targetOf(local)->kind != DeclKind::Namespace) &&
        !(is_scope_wanted && !isScopeDecl(local)))
      return local;
    if (s->kind == DeclScope::Class) {
      if (is_namespace_wanted)
        continue;
      // The specialization of a member is no template: it sees all bases.
      const bool is_specialized = function && function->parent && &function->parent->members == s &&
                                  function->instance && !function->instance->from &&
                                  function->instance->is_explicit_specialization;
      Decl *d = lookupMember(*static_cast<Record *>(s->owner), id, /*is_plain_name=*/!is_specialized,
                             is_in_order ? position() : ~0u);
      while (d && is_scope_wanted && !isScopeDecl(d))
        d = d->next;
      if (!d && is_scope_wanted)
        d = findScopeInBases(*static_cast<Record *>(s->owner), id);
      if (d)
        return d;
      if (const Record &r = *static_cast<Record *>(s->owner); r.function && block_names.contains(&r))
        for (Decl *b : block_names[&r])
          if (b->name == id && (!is_scope_wanted || isScopeDecl(b)))
            return b;
      continue;
    }
    if (s->kind != DeclScope::Namespace || (s->nominated.empty() && directives.empty())) {
      if (Decl *d = findIn(*s, id)) {
        // [temp.local]/8: in a definition outside of the class its members hide the parameters.
        for (const DeclScope *c = s->replaces_parameters ? s->parent : nullptr; c && c->kind != DeclScope::Namespace;
             c = c->parent)
          if (Decl *m = c->kind == DeclScope::Class
                            ? lookupMember(*static_cast<Record *>(c->owner), id, /*is_plain_name=*/true,
                                           is_in_order ? position() : ~0u)
                            : nullptr)
            return m;
        return d;
      }
      // The directives of the blocks around a generic lambda.
      add_nominated(s, *s);
      continue;
    }
    add_nominated(s, *s);
    SmallVector<Decl *, 8> found;
    SmallVector<const DeclScope *, 16> visited;
    findInNamespace(*s, id, found, visited, false);
    for (size_t i = 0; i != directives.size(); ++i) {
      DeclScope *n = directives[i].first;
      if (directives[i].second != s || std::find(visited.begin(), visited.end(), n) != visited.end())
        continue;
      findInNamespace(*n, id, found, visited, false);
      for (auto [inner, order] : n->nominated)
        if (order < position() &&
            std::none_of(directives.begin(), directives.end(), [&](const auto &x) { return x.first == inner; }))
          add_directives(s, inner);
    }
    if (Decl *d = joinResults(found, id); d || failed())
      return d;
  }
  return local;
}

Decl *Parser::lookup(const Identifier *id) {
  if (!is_cxx)
    return static_cast<Decl *>(id->decl);
  Decl *d = lookupUnqualified(id);
  return d && d->kind == DeclKind::Using && !isFunctionLike(d) ? targetOf(d) : d;
}

// The type among the declarations of a name: "struct s" although s is a variable, too.
Decl *Parser::typeAmong(Decl *d) {
  for (; d; d = d->next)
    if (isTypeLikeDecl(d))
      return targetOf(d);
  return nullptr;
}

Decl *Parser::lookupTag(const Identifier *id) {
  const bool outer = std::exchange(is_probing_names, true);
  Decl *d = typeAmong(lookupUnqualified(id));
  is_probing_names = outer;
  return d ? d : typeAmong(lookupScopeName(id));
}

//===----------------------------------------------------------------------===//
// Lookup by the types of arguments
//===----------------------------------------------------------------------===//

namespace {
struct Associated {
  // Reads the definition of a class, which may wait.
  std::function<void(const Record &)> define;
  std::vector<DeclScope *> scopes;
  std::vector<const Record *> records;
  // Compound types and instances of templates that were examined.
  std::vector<const Type *> types;
};
} // namespace

template <class T> static bool addOnce(std::vector<T> &list, T value) {
  if (std::find(list.begin(), list.end(), value) != list.end())
    return false;
  list.push_back(value);
  return true;
}

static void addScope(Associated &a, DeclScope *s) {
  while (s && s->kind != DeclScope::Namespace)
    s = s->parent;
  if (!s)
    return;
  // An inline namespace and the one around it belong together.
  while (s->owner && static_cast<NamespaceDecl *>(s->owner)->is_inline && s->parent)
    s = s->parent;
  addOnce(a.scopes, s);
}

static void addType(Associated &a, QualType t);

static void addArgs(Associated &a, std::span<const TemplateArg> args) {
  for (const TemplateArg &arg : args) {
    if (arg.kind == TemplateArg::Type)
      addType(a, arg.type);
    else if (arg.kind == TemplateArg::Pack)
      addArgs(a, arg.elements());
    else if (arg.kind == TemplateArg::Template)
      addScope(a, arg.decl->scope);
  }
}

// A class and its bases, without the arguments of templates.
static void addRecord(Associated &a, const Record &r) {
  if (!addOnce(a.records, &r))
    return;
  if (!r.is_complete && !r.has_names && !r.instance)
    a.define(r);
  addScope(a, r.scope);
  for (const BaseClass &b : r.bases)
    addRecord(a, *b.record);
  if (r.scope && r.scope->kind == DeclScope::Class && r.scope->owner)
    a.records.push_back(static_cast<const Record *>(r.scope->owner));
}

static void addType(Associated &a, QualType t) {
  if (!t)
    return;
  if (t->isEnum()) {
    const DeclScope *s = t->enumeration->scope;
    if (s && s->kind == DeclScope::Class && s->owner)
      a.records.push_back(static_cast<const Record *>(s->owner));
    return addScope(a, t->enumeration->scope);
  }
  if (t->isRecord()) {
    if (const Instance *i = t->record->instance; i && !i->args.empty() && addOnce(a.types, t.operator->()))
      addArgs(a, i->args);
    return addRecord(a, *t->record);
  }
  if ((!t.element() && t->params.empty()) || !addOnce(a.types, t.operator->()))
    return;
  for (QualType p : t->params)
    addType(a, p);
  if (t->isPointer() || t->isReference() || t->isArray() || t->isFunction() || t->isMemberPointer())
    addType(a, t.element());
}

void Parser::lookupByArguments(const Identifier *id, std::span<const NodeId> args, std::vector<Decl *> &found) {
  Associated a;
  a.define = [this](const Record &r) { completeRecord(const_cast<Record &>(r)); };
  for (NodeId n : args) {
    const Node &e = node(n);
    if (e.type->isRecord())
      completeRecord(*e.type->record);
    if (e.is(NodeKind::OverloadSet)) {
      for (Decl *d = node(n).decl ? const_cast<Decl *>(node(n).decl) : nullptr; d; d = d->next)
        if (Decl *f = targetOf(d); f->kind == DeclKind::Function)
          addType(a, f->type);
      continue;
    }
    addType(a, e.type);
  }
  // An inline body is read late, but does not see what comes after it. Instances see all.
  const uint32_t here = std::min(function && !isInTemplate(*function) ? position() : ~0u, read_limit);
  auto add = [&](auto &self, DeclScope &s) -> void {
    for (Decl *d = find(s, id); d; d = d->next) {
      if (!isFunctionLike(d))
        continue;
      // Bodies in a class see all of its friends.
      if (targetOf(d)->order >= here && !anyFriendOwner(targetOf(d), [&](const Record &r) { return isInside(r); }))
        continue;
      if (d->is_hidden && friend_owners.contains(targetOf(d)) && !anyFriendOwner(targetOf(d), [&](const Record &r) {
            return std::find(a.records.begin(), a.records.end(), &r) != a.records.end();
          }))
        continue;
      found.push_back(d);
    }
    for (auto [n, order] : s.nominated)
      if (n->owner && static_cast<NamespaceDecl *>(n->owner)->is_inline && n->parent == &s)
        self(self, *n);
  };
  for (DeclScope *s : a.scopes)
    add(add, *s);
}

// Whether the place is in `r` or in a class around it: bodies there are read when all of them are complete.
bool Parser::isInside(const Record &r) const {
  for (const DeclScope *outer = &r.members; outer && outer->kind == DeclScope::Class; outer = outer->parent)
    for (const DeclScope *s = names; s; s = s->parent)
      if (s == outer)
        return true;
  return false;
}

//===----------------------------------------------------------------------===//
// Qualified names
//===----------------------------------------------------------------------===//

DeclScope *Parser::scopeOfType(QualType type) {
  if (type->isRecord())
    return &type->record->members;
  if (type->isEnum())
    return &type->enumeration->members;
  return nullptr;
}

// The template that a name stands for before "<", or null. Inside of a class made from a template its name is one,
// too.
// `limit`: declarations behind this token are not visible.
Template *Parser::templateAmong(Decl *d, uint32_t limit) {
  if (!d)
    return nullptr;
  Decl *target = targetOf(d);
  if (d->is_injected && target->kind == DeclKind::Record) {
    const Record *r = static_cast<Record *>(target);
    return r->instance && r->instance->from ? const_cast<Template *>(r->instance->from) : nullptr;
  }
  if (d->is_injected && target->type->kind == TypeKind::TemplateId)
    return static_cast<Template *>(const_cast<Decl *>(target->type->decl));
  for (Decl *o = d; o; o = o->next) {
    if (o->order > limit)
      continue;
    if (o->kind == DeclKind::Using && isFunctionLike(o)) {
      // It brings what was there before it: std::f and ::f can name each other.
      if (Template *tmpl = templateAmong(static_cast<UsingDecl *>(o)->target, o->order ? o->order : limit))
        return tmpl;
    } else if (Decl *x = targetOf(o); x->kind == DeclKind::Template) {
      return static_cast<Template *>(x);
    }
  }
  return nullptr;
}

// The template that says what the arguments behind a name are, or null if templates of functions disagree.
const Template *Parser::templateForArgs(Decl *d, const Template *tmpl) const {
  if (tmpl->template_kind != Template::Function)
    return tmpl;
  for (; d; d = d->next) {
    const Decl *x = targetOf(d);
    if (x->kind != DeclKind::Template)
      continue;
    const TemplateParams a = tmpl->params, b = static_cast<const Template *>(x)->params;
    for (size_t i = 0; i != std::min(a.size(), b.size()); ++i)
      if (a[i].kind != b[i].kind || (a[i].kind == TemplateParam::Value && a[i].type->canonical != b[i].type->canonical))
        return nullptr;
  }
  return tmpl;
}

QualType Parser::typeOfDecl(Decl *d) {
  d = targetOf(d);
  if (!d || !isTypeLikeDecl(d))
    return {};
  return d->type;
}

// The declaration of the name in the scope that was read, or in those around.
Decl *Parser::lookupName(QualifiedName &q) {
  if (q.scope) {
    Decl *const found = lookupInScopeOf(*q.scope, q.name);
    const Token *const own = at(Tok::Identifier) && t->ident == q.name ? t : t - 1;
    if (q.scope->kind == DeclScope::Class)
      noteNamedType(found, own->is(Tok::Identifier) ? own->loc : q.loc, static_cast<const Record *>(q.scope->owner));
    return found;
  }
  if (q.scope_type)
    return nullptr;
  Decl *const found = lookupUnqualified(q.name);
  noteNamedType(found, q.loc);
  return found;
}

bool Parser::parseScope(QualifiedName &q) {
  q.loc = t->loc;
  if (at(Tok::ColonColon)) {
    next();
    q.is_qualified = q.is_global = true;
    q.scope = &global_names;
  }
  for (;;) {
    if (failed())
      return false;
    if (at(Tok::Decltype) && !q.is_qualified) {
      const Token *after = afterBracket(t + 1);
      if (!after->is(Tok::ColonColon))
        return true;
      QualType type = parseDecltype();
      next();
      if (failed() || !enterType(q, type))
        return false;
      continue;
    }
    const bool has_template = at(Tok::Template) && q.is_qualified;
    if (has_template)
      next();
    if (!at(Tok::Identifier))
      return true;
    const Token &after = peek();
    if (after.is(Tok::ColonColon)) {
      Identifier *id = t->ident;
      // Only namespaces and types count before "::".
      q.name = id;
      Decl *d = q.scope_type && !q.scope ? nullptr : lookupName(q);
      while (d && !isTypeLikeDecl(d) && targetOf(d)->kind != DeclKind::Namespace)
        d = d->next;
      if (!d && !q.scope_type && !q.scope)
        d = lookupScopeName(id);
      if (peek(2).is(Tok::Star) && !d && !(q.scope_type && q.scope_type->is_dependent))
        return true;
      if (!d) {
        if (q.scope_type && q.scope_type->is_dependent) {
          next(), next();
          q.scope_type = types.dependentName(q.scope_type, id, {});
          continue;
        }
        fail(t->loc, "use of undeclared identifier '" + std::string(id->name) + "'");
        return false;
      }
      next(), next();
      q.is_qualified = true;
      d = targetOf(d);
      if (d->kind == DeclKind::Namespace) {
        q.scope = &static_cast<NamespaceDecl *>(d)->members;
        q.scope_type = {};
        continue;
      }
      if (!enterType(q, d->type))
        return false;
      continue;
    }
    if (!after.is(Tok::Less))
      return true;
    // A template with arguments may be a scope, or the last name.
    q.name = t->ident;
    if (q.scope_type && !q.scope) {
      // In the name of a member that is defined, "template" is not needed.
      const Token *const behind = !has_template && member_name ? afterTemplateArgs(&peek()) : nullptr;
      if (!has_template && !(behind && behind->is(Tok::ColonColon)))
        return true;
      const SourceLoc loc = t->loc;
      Identifier *id = t->ident;
      next();
      q.args_token = indexOf(t);
      std::vector<TemplateArg> args;
      if (!parseTemplateArgs(args))
        return false;
      if (!at(Tok::ColonColon)) {
        q.loc = loc, q.name = id, q.has_args = q.is_parsed = true;
        q.args = std::move(args);
        return true;
      }
      next();
      q.scope_type = types.dependentName(q.scope_type, id, args);
      continue;
    }
    Decl *d = lookupName(q);
    Template *tmpl = templateAmong(d);
    if (const Token *const behind = !d && !failed() ? afterTemplateArgs(&peek()) : nullptr;
        behind && behind->is(Tok::ColonColon))
      return failTo(t->loc, "no " + (q.scope ? "" : std::string("template ")) + (q.scope ? "member " : "") + "named '" +
                                std::string(q.name->name) + "'" + (q.scope ? " in " + print(*q.scope) : ""));
    if (!tmpl)
      return true;
    if (tmpl->template_kind == Template::Concept)
      return true;
    const SourceLoc loc = t->loc;
    next();
    q.args_token = indexOf(t);
    std::vector<TemplateArg> args;
    if (!parseTemplateArgs(args, templateForArgs(d, tmpl)))
      return false;
    const bool is_type = tmpl->template_kind == Template::Class || tmpl->template_kind == Template::Alias ||
                         tmpl->template_kind == Template::Param;
    if (at(Tok::ColonColon) && is_type) {
      QualType type = typeOfTemplateId(*tmpl, args, loc);
      next();
      q.is_qualified = true;
      if (failed() || !enterType(q, type))
        return false;
      continue;
    }
    q.loc = loc;
    q.name = tmpl->name;
    q.decl = d;
    q.tmpl = tmpl;
    q.args = std::move(args);
    q.has_args = q.is_parsed = true;
    return true;
  }
}

// A name before "::" or behind "struct" is looked for further outside if what is found first is no type.
Decl *Parser::lookupScopeName(const Identifier *id) {
  const bool outer = std::exchange(is_scope_wanted, true);
  Decl *d = findUnqualified(id);
  is_scope_wanted = outer;
  return d && isScopeDecl(d) ? d : nullptr;
}

bool Parser::enterType(QualifiedName &q, QualType type) {
  q.is_qualified = true;
  q.scope_type = type;
  q.scope = scopeOfType(type);
  if (q.scope)
    return true;
  if (type->is_dependent)
    return true;
  if (type->isBuiltinInteger() || type->isScalar()) {
    // Only a destructor call has such a scope.
    return at(Tok::Tilde) ||
           (fail(t->loc, "type '" + print(type) + "' cannot be used prior to '::' because it has no members"), false);
  }
  fail(t->loc, "type '" + print(type) + "' cannot be used prior to '::' because it has no members");
  return false;
}

Identifier *Parser::specialName(std::string_view name) { return &identifiers.get(name); }

bool Parser::parseOperatorName(QualifiedName &q) {
  q.loc = t->loc;
  next();
  q.function_kind = FunctionKind::Operator;
  q.op = t->kind;
  std::string name = "operator";
  switch (t->kind) {
  case Tok::New:
  case Tok::Delete:
    name += at(Tok::New) ? " new" : " delete";
    next();
    if (at(Tok::LBracket)) {
      next();
      expect(Tok::RBracket);
      name += "[]";
      q.is_array_operator = true;
    }
    q.name = specialName(name);
    return !failed();
  case Tok::LParen:
  case Tok::LBracket: {
    const bool is_call = at(Tok::LParen);
    next();
    expect(is_call ? Tok::RParen : Tok::RBracket);
    q.name = specialName(is_call ? "operator()" : "operator[]");
    return !failed();
  }
  case Tok::String: {
    // operator""_x, or with a space.
    std::string_view text = textOf(*t);
    q.function_kind = FunctionKind::Literal;
    next();
    std::string suffix(text.substr(text.rfind('"') + 1));
    if (suffix.empty()) {
      if (!at(Tok::Identifier) && !isKeyword(t->kind)) {
        fail(t->loc, "expected the suffix of a literal operator");
        return false;
      }
      suffix = at(Tok::Identifier) ? t->ident->name : std::string_view(spelling(t->kind));
      next();
    }
    q.name = specialName("operator\"\"" + suffix);
    return true;
  }
  default:
    break;
  }
  if (isPunctuator(t->kind) && !at(Tok::RParen) && !at(Tok::ColonColon) && !at(Tok::Semi)) {
    q.name = specialName(name + spelling(t->kind));
    next();
    return true;
  }
  if (at(Tok::CoAwait)) {
    unsupported(t->loc, "coroutine");
    return false;
  }
  // The type that it converts to.
  q.function_kind = FunctionKind::Conversion;
  q.name = specialName("operator type");
  DeclSpec spec;
  DeclScope *outer = names;
  const Token *first = t;
  while (first->is(Tok::Const) || first->is(Tok::Volatile))
    ++first;
  if (q.scope && first->is(Tok::Identifier)) {
    if (const Decl *type = lookupInScopeOf(*q.scope, first->ident))
      names = type->scope && type->scope->kind == DeclScope::Class ? type->scope : q.scope;
  } else if (q.scope && !at(Tok::ColonColon)) {
    names = q.scope;
  }
  spec.place = "a type specifier";
  parseSpecifiers(spec, /*is_type_only=*/true);
  if (spec.is_implicit_int && !failed())
    fail(t->loc, at(Tok::Identifier) ? "unknown type name '" + std::string(t->ident->name) + "'" : "expected a type");
  Declarator d;
  if (!failed())
    q.type = parsePointers(spec.type, d);
  // using T::operator T *...;
  if (d.is_pack)
    --t;
  names = outer;
  return !failed();
}

bool Parser::parseName(QualifiedName &q) {
  if (!q.is_parsed && !parseScope(q))
    return false;
  if (q.is_parsed)
    return !failed();
  q.loc = t->loc;
  if (at(Tok::Template))
    next();
  switch (t->kind) {
  case Tok::Identifier:
    q.name = t->ident;
    next();
    if (!(q.scope_type && !q.scope))
      q.decl = lookupName(q);
    // parseScope() stops before the arguments of a concept.
    if (at(Tok::Less))
      if (Template *tmpl = templateAmong(q.decl); tmpl && tmpl->template_kind == Template::Concept) {
        q.tmpl = tmpl;
        q.has_args = parseTemplateArgs(q.args, tmpl);
      }
    return !failed();
  case Tok::Operator: {
    if (!parseOperatorName(q))
      return false;
    if (!(q.scope_type && !q.scope) && !(q.is_declared && !at(Tok::Less))) {
      // Conversion functions to several types can be of several bases.
      const bool outer =
          std::exchange(is_probing_names, is_probing_names || q.function_kind == FunctionKind::Conversion);
      q.decl = lookupName(q);
      is_probing_names = outer;
    }
    if (at(Tok::Less) && q.function_kind == FunctionKind::Operator && templateAmong(q.decl)) {
      q.tmpl = templateAmong(q.decl);
      q.has_args = parseTemplateArgs(q.args, q.tmpl);
    }
    return !failed();
  }
  case Tok::Tilde:
    next();
    q.function_kind = FunctionKind::Destructor;
    q.name = specialName("~");
    if (at(Tok::Decltype)) {
      q.type = parseDecltype();
    } else if (at(Tok::Identifier)) {
      // The name of the class, looked up where the expression is and in the class.
      Identifier *id = t->ident;
      Decl *d = nullptr;
      if (q.scope && q.scope->kind == DeclScope::Class) {
        d = typeAmong(lookupInScopeOf(*q.scope, id));
        if (!d && q.scope->parent && q.scope->parent->kind != DeclScope::Template)
          d = typeAmong(lookupInScopeOf(*q.scope->parent, id));
        const Record *r = static_cast<Record *>(q.scope->owner);
        // A member with the name of another type does not count.
        if (r->name == id || (d && targetOf(d)->type->isRecord() && targetOf(d)->type->record != r))
          d = r->name == id ? const_cast<Record *>(r) : nullptr;
      }
      if (!d)
        d = typeAmong(lookupUnqualified(id));
      next();
      q.destroyed_name = id;
      if (at(Tok::Less) && !(d && targetOf(d)->kind == DeclKind::Record &&
                             !static_cast<Record *>(targetOf(d))->instance && !templateAmong(lookupUnqualified(id)))) {
        std::vector<TemplateArg> args;
        if (!parseTemplateArgs(args))
          return false;
        if (Template *tmpl = templateAmong(lookupUnqualified(id));
            tmpl && (!d || targetOf(d)->kind != DeclKind::Record))
          q.type = typeOfTemplateId(*tmpl, args, q.loc);
      }
      if (!q.type && d)
        q.type = typeOfDecl(d);
    }
    return !failed();
  default:
    fail(t->loc, "expected an identifier");
    return false;
  }
}

// Reads a name if it is that of a type; returns null and stays otherwise.
QualType Parser::parseTypeOfName(bool is_typename) {
  const Token *start = t;
  const bool half = is_half_read;
  if (known_name.first == start && known_name.names == names && known_name.num_bindings == bindings.size() &&
      known_name.is_typename == is_typename) {
    if (known_name.type)
      t = known_name.end, is_half_read = known_name.is_half_read;
    return known_name.type;
  }
  auto finish = [&](QualType type) {
    if (!type)
      t = start, is_half_read = half;
    if (!failed())
      known_name = {start, t, type, names, bindings.size(), is_typename, is_half_read};
    return type;
  };
  if (isTypeTransform(t))
    return finish(parseTypeTransform());
  if (at(Tok::Decltype) && !afterBracket(t + 1)->is(Tok::ColonColon))
    return finish(parseDecltype());
  // The most common case: one name.
  if (at(Tok::Identifier) && !peek().is(Tok::ColonColon) && !peek().is(Tok::Less)) {
    Decl *d = lookupUnqualified(t->ident);
    if (!d)
      return finish({});
    if (Decl *x = is_typename ? typeAmong(d) : nullptr)
      d = x;
    if (QualType type = typeOfDecl(d)) {
      noteNamedType(d, t->loc);
      next();
      return finish(type);
    }
    if (Decl *x = targetOf(d); x->kind == DeclKind::Template)
      if (auto *tmpl = static_cast<Template *>(x); tmpl->template_kind != Template::Function &&
                                                   tmpl->template_kind != Template::Variable &&
                                                   tmpl->template_kind != Template::Concept) {
        // The arguments are deduced from an initializer.
        next();
        return finish(types.templateId(tmpl, {}));
      }
    return finish({});
  }
  QualifiedName q;
  if (!parseScope(q))
    return {};
  if (!q.is_parsed) {
    if (at(Tok::Template))
      next();
    if (!at(Tok::Identifier)) {
      if (is_typename)
        fail(t->loc, "expected the name of a type");
      return finish({});
    }
    q.name = t->ident;
    next();
    if (q.scope_type && !q.scope) {
      // Without typename it is a type only where nothing else can be.
      if (is_typename)
        return finish(types.dependentName(q.scope_type, q.name, {}));
      return finish({});
    }
    q.decl = lookupName(q);
  } else if (q.scope_type && !q.scope) {
    return finish(is_typename ? types.dependentName(q.scope_type, q.name, q.args) : QualType());
  }
  if (failed())
    return {};
  // The name of the class after itself is its constructor.
  const bool is_constructor = !is_typename && q.scope && q.scope->kind == DeclScope::Class && q.decl &&
                              q.decl->is_injected && targetOf(q.decl) == q.scope->owner;
  if (is_constructor && at(Tok::Identifier))
    return fail(t[-1].loc, "qualified reference to '" + std::string(q.name->name) +
                               "' is a constructor name rather than " + (q.has_args ? "a template name" : "a type") +
                               " in this context"),
           QualType();
  if (q.has_args) {
    if (q.tmpl->template_kind == Template::Function || q.tmpl->template_kind == Template::Variable ||
        q.tmpl->template_kind == Template::Concept)
      return finish({});
    return finish(typeOfTemplateId(*q.tmpl, q.args, q.loc));
  }
  if (!q.decl) {
    if (is_typename)
      fail(q.loc, "no type named '" + std::string(q.name->name) + "' in '" +
                      (q.scope_type ? print(q.scope_type) : std::string("the scope")) + "'");
    return finish({});
  }
  Decl *d = is_typename ? typeAmong(q.decl) : targetOf(q.decl);
  if (!d && is_typename)
    d = templateAmong(q.decl);
  if (is_constructor)
    return finish({});
  if (d && isTypeLikeDecl(d))
    return finish(d->type);
  if (d && d->kind == DeclKind::Template)
    if (auto *tmpl = static_cast<Template *>(d);
        tmpl->template_kind == Template::Class || tmpl->template_kind == Template::Alias)
      return finish(types.templateId(tmpl, {}));
  if (is_typename)
    fail(q.loc, "'" + std::string(q.name->name) + "' is no type");
  return finish({});
}

// Whether a type begins at `p`. Reads the name there, which is remembered for the parser.
bool Parser::isTypeNameAt(const Token *p) {
  const Token *here = std::exchange(t, p);
  const bool half = is_half_read;
  QualType type = parseTypeOfName(false);
  if (!failed())
    t = here, is_half_read = half;
  return bool(type);
}
