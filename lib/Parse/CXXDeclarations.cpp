//===- CXXDeclarations.cpp - Namespaces, functions and variables of C++ ---===//
#include "HIR/Mangle.h"
#include "HIR/Operands.h"
#include "HIR/VTable.h"
#include "Parse/Parser.h"

using namespace lamvil;
using namespace lamvil::hir;

//===----------------------------------------------------------------------===//
// Contexts
//===----------------------------------------------------------------------===//

Parser::ContextGuard::ContextGuard(Parser &p, const Token *at, DeclScope *names, bool is_nested)
    : p(p), outer(std::move(static_cast<ParseContext &>(p))) {
  ParseContext &c = p;
  c = ParseContext();
  c.t = at;
  if (p.spare_bodies.empty()) {
    c.function_body = std::make_unique<Body>();
  } else {
    c.function_body = std::move(p.spare_bodies.back());
    p.spare_bodies.pop_back();
  }
  c.body = c.function_body.get();
  c.names = names;
  c.names_depth = p.depth();
  c.hidden_depth = is_nested ? outer.hidden_depth : p.depth();
  if (is_nested)
    c.block_directives = outer.block_directives, c.pack_index = outer.pack_index;
}

Parser::ContextGuard::~ContextGuard() {
  if (std::unique_ptr<Body> &body = p.function_body) {
    body->clear();
    p.spare_bodies.push_back(std::move(body));
  }
  static_cast<ParseContext &>(p) = std::move(outer);
  p.known_name = {};
  if (p.failed())
    p.t = p.tokens.end() - 1;
}

Parser::Trial::Trial(Parser &p)
    : p(p), start(p.t), half(p.is_half_read), outer_unevaluated(p.is_unevaluated), outer_temporaries(p.num_temporaries),
      num_nodes(p.body->nodes.size()), num_lists(p.body->lists.size()), num_initializers(p.num_initializers),
      names(p.names), names_depth(p.names_depth), access(p.access) {
  ++p.trial_depth;
}

// What follows an error goes on from the start; the scope of a qualified declarator can still be open.
void Parser::Trial::undo() {
  p.is_unevaluated = outer_unevaluated;
  p.num_temporaries = outer_temporaries;
  if (p.is_fatal)
    return;
  p.diags.has_failed = false;
  p.t = start, p.is_half_read = half;
  p.names = names, p.names_depth = names_depth, p.access = access;
  if (num_initializers == p.num_initializers)
    p.body->nodes.shrink(num_nodes), p.body->lists.shrink(num_lists);
}

bool Parser::Trial::succeed() {
  is_over = true;
  --p.trial_depth;
  if (!p.failed())
    return true;
  undo();
  return false;
}

Parser::Trial::~Trial() {
  if (is_over)
    return;
  --p.trial_depth;
  undo();
}

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

void Parser::nominate(DeclScope &scope, DeclScope &other, uint32_t order) {
  if (&scope == &other ||
      std::ranges::find(scope.nominated, &other, &DeclScope::Nominated::scope) != scope.nominated.end())
    return;
  std::vector<DeclScope::Nominated> all(scope.nominated.begin(), scope.nominated.end());
  all.push_back({&other, order});
  scope.nominated = arena.copy(std::span<const DeclScope::Nominated>(all));
}

NamespaceDecl *Parser::openNamespace(Identifier *name, bool is_inline, SourceLoc loc) {
  NamespaceDecl *ns = nullptr;
  if (name) {
    for (Decl *d = find(*names, name); d; d = d->next) {
      if (targetOf(d)->kind == DeclKind::Namespace) {
        ns = static_cast<NamespaceDecl *>(targetOf(d));
        break;
      }
      if (d->kind != DeclKind::Using) {
        fail(loc, "redefinition of '" + std::string(name->name) + "' as different kind of symbol");
        return nullptr;
      }
    }
  } else {
    for (auto [s, order] : names->nominated)
      if (s->parent == names && s->owner && !s->owner->name)
        ns = static_cast<NamespaceDecl *>(s->owner);
  }
  if (is_inline && name && name->name == "std" && !names->parent &&
      !complain(loc, "cannot declare the namespace 'std' to be inline"))
    return nullptr;
  if (ns && is_inline && !ns->is_inline && !complain(loc, "non-inline namespace cannot be reopened as inline"))
    return nullptr;
  if (!ns) {
    ns = create<NamespaceDecl>(DeclKind::Namespace, loc, name, {});
    ns->members.parent = names;
    ns->members.owner = ns;
    ns->is_inline = is_inline;
    ns->is_internal = !name;
    declare(ns, *names);
    if (is_inline || !name)
      nominate(*names, ns->members);
  }
  return ns;
}

void Parser::parseNamespace() {
  const SourceLoc loc = t->loc;
  bool is_inline = accept(Tok::Inline);
  next();
  Attributes attrs;
  const Token *const list = atAttribute() ? t : nullptr;
  parseAttributes(attrs, AttributePlaces::OnNamespace);
  if (list && at(Tok::Identifier) && (peek().is(Tok::Equal) || peek().is(Tok::ColonColon)) &&
      !complain(list->loc, std::string("attributes cannot be specified on ") +
                               (peek().is(Tok::Equal) ? "namespace alias" : "a nested namespace definition")))
    return;
  if (at(Tok::Identifier) && peek().is(Tok::Equal)) {
    Identifier *name = t->ident;
    next(), next();
    QualifiedName q;
    is_namespace_wanted = true;
    const bool is_name = parseName(q);
    is_namespace_wanted = false;
    if (!is_name)
      return;
    Decl *target = targetOf(q.decl);
    while (target && target->kind != DeclKind::Namespace)
      target = target->next;
    if (!target)
      return fail(q.loc, "expected namespace name");
    Decl *known = isBlockScope() ? lookupInScope(name) : find(*names, name);
    if (known && targetOf(known) != target)
      return fail(loc, "redefinition of '" + std::string(name->name) +
                           (targetOf(known)->kind != DeclKind::Namespace ? "' as different kind of symbol"
                            : known->kind == DeclKind::Using             ? "' as an alias for a different namespace"
                                                                         : "'"));
    if (!known) {
      auto *u = create<UsingDecl>(DeclKind::Using, loc, name, {});
      u->target = target;
      declareHere(u);
    }
    return expect(Tok::Semi);
  }
  if (isBlockScope())
    return fail(loc, "a namespace is defined in a function");
  NamesGuard guard(*this);
  do {
    if (accept(Tok::Inline))
      is_inline = true;
    Identifier *name = nullptr;
    if (at(Tok::Identifier)) {
      name = t->ident;
      next();
    }
    while (at(Tok::Attribute))
      parseGNUAttribute(attrs, AttributePlaces::OnNamespace);
    if (atAttribute())
      return fail(t->loc, "an attribute list cannot appear here");
    NamespaceDecl *ns = openNamespace(name, is_inline, loc);
    if (!ns)
      return;
    if (attrs.is_abi_tag && name)
      ns->abi_tags = arena.copy(std::span<const std::string_view>(&name->name, 1));
    else if (!attrs.abi_tags.empty() && ns->abi_tags.empty())
      ns->abi_tags = attrs.abi_tags;
    names = &ns->members;
    is_inline = false;
  } while (accept(Tok::ColonColon));
  const uint32_t outer_visibility = visibility;
  if (attrs.visibility)
    visibility = attrs.visibility;
  parseDeclarationsInBraces();
  visibility = outer_visibility;
}

void Parser::parseDeclarationsInBraces() {
  expect(Tok::LBrace);
  while (!failed() && !at(Tok::RBrace)) {
    if (at(Tok::Eof))
      return fail(t->loc, "expected '}'");
    Recovery recovery(*this);
    parseTopLevel();
    if (failed() && !recovery.recover())
      return;
  }
  expect(Tok::RBrace);
}

// One name of a using-declaration.
void Parser::parseUsingName() {
  const SourceLoc loc = t->loc;
  accept(Tok::Typename);
  QualifiedName q;
  if (!parseScope(q))
    return;
  // Base::Base, or Base<T>::Base, names the constructors; Base can be an alias.
  const bool is_class = q.scope && q.scope->kind == DeclScope::Class;
  if (is_class && at(Tok::Identifier) && names->kind == DeclScope::Class) {
    const Token *last = t - 2;
    int depth = 0;
    do {
      depth += last->is(Tok::Greater) + 2 * last->is(Tok::GreaterGreater) - last->is(Tok::Less);
      last -= depth > 0 || last->is(Tok::Less);
    } while (depth > 0);
    const Record *base = static_cast<Record *>(q.scope->owner);
    Decl *d = lookupInScopeOf(*q.scope, t->ident);
    const bool is_injected = d && d->is_injected && targetOf(d) == base;
    if (is_injected || t->ident == last->ident) {
      next();
      return inheritConstructors(*static_cast<Record *>(names->owner), *const_cast<Record *>(base), loc);
    }
  }
  if (!parseName(q))
    return;
  if (q.scope_type && !q.scope)
    return unsupported(loc, "using-declaration of a dependent name");
  if (!q.decl)
    return fail(loc, "no member named '" + std::string(q.name->name) + "'" + (q.scope ? " in " + print(*q.scope) : ""));
  if (!q.is_qualified)
    return fail(loc, "using declaration requires a qualified name");
  // A field may have the name of a class without constructors.
  if (!checkUsing(q, loc) || (targetOf(q.decl)->kind != DeclKind::Field && !checkNameOfClass(q.name, loc)))
    return;
  bool has_other = false, has_type = false;
  Decl *type = nullptr;
  for (Decl *d = q.decl; d; d = d->next)
    if (typeOfDecl(d))
      has_type = true, type = d;
    else
      has_other = true;
  const bool is_single = q.function_kind == FunctionKind::Conversion;
  auto add = [&](Decl *target) {
    // Of overloaded functions the first one stands for all of them that are declared here.
    const bool is_set = !is_single && target->next && isFunctionLike(target);
    auto names_all = [&](const Decl *d) {
      if (d->kind != DeclKind::Using || static_cast<const UsingDecl *>(d)->target != target)
        return false;
      for (const Decl *o = target; o; o = o->next)
        if (o->order > d->order)
          return false;
      return true;
    };
    if (!isBlockScope())
      for (Decl *d = find(*names, q.name); d; d = d->next)
        if (targetOf(d) == targetOf(target) &&
            (names->kind != DeclScope::Class || targetOf(d)->kind != DeclKind::Function) && (!is_set || names_all(d)))
          return;
    if (!checkConflicts(isBlockScope() ? lookupInScope(q.name) : find(*names, q.name), target, loc))
      return;
    auto *u = create<UsingDecl>(DeclKind::Using, loc, q.name, {});
    u->target = target, u->is_single = is_single;
    if (isBlockScope() && at(Tok::Semi)) {
      // Functions of several scopes are one set.
      if (Decl *previous = lookupInScope(q.name); previous && targetOf(previous)->kind == DeclKind::Function)
        u->next = previous;
    }
    declareHere(u);
  };
  if (is_single) {
    bool is_found = false;
    for (Decl *d = q.decl; d; d = d->next)
      if (targetOf(d)->kind == DeclKind::Function && isSame(targetOf(d)->type.element(), q.type))
        add(d), is_found = true;
    if (is_found || failed())
      return;
    return fail(loc, "no such conversion function");
  }
  if (has_other)
    add(q.decl);
  if (has_type)
    add(type);
}

void Parser::parseUsing() {
  const SourceLoc loc = t->loc;
  next();
  if (accept(Tok::Namespace)) {
    Attributes ignored;
    parseAttributes(ignored);
    QualifiedName q;
    is_namespace_wanted = true;
    const bool is_name = parseName(q);
    is_namespace_wanted = false;
    if (!is_name)
      return;
    parseAttributes(ignored);
    Decl *d = targetOf(q.decl);
    if (!d || d->kind != DeclKind::Namespace)
      return fail(q.loc, "expected namespace name");
    DeclScope &scope = static_cast<NamespaceDecl *>(d)->members;
    if (isBlockScope())
      block_directives.push_back({&scope, depth()});
    else
      nominate(*names, scope, position());
    return expect(Tok::Semi);
  }
  if (accept(Tok::Enum)) {
    QualType type = parseTypeOfName(false);
    if (failed())
      return;
    if (!type || !type->isEnum())
      return fail(loc, "using enum requires an enumeration");
    for (const EnumConstant *c : type->enumeration->constants) {
      auto *u = create<UsingDecl>(DeclKind::Using, loc, c->name, {});
      u->target = const_cast<EnumConstant *>(c);
      declareHere(u);
    }
    return expect(Tok::Semi);
  }
  if (at(Tok::Identifier) && (peek().is(Tok::Equal) || peek().is(Tok::Attribute) || peek().is(Tok::Alignas) ||
                              (peek().is(Tok::LBracket) && peek(2).is(Tok::LBracket)))) {
    Declarator d;
    d.name = t->ident;
    d.loc = t->loc;
    next();
    parseAttributes(d.attrs, AttributePlaces::OnTypedef);
    expect(Tok::Equal);
    DeclSpec spec;
    spec.defines_type = at(Tok::Struct) || at(Tok::Class) || at(Tok::Union) || at(Tok::Enum);
    spec.type = d.type = parseTypeName(/*place=*/nullptr);
    parseAttributes(d.attrs, AttributePlaces::OnType);
    if (failed())
      return;
    declareTypedef(spec, d);
    return expect(Tok::Semi);
  }
  do {
    if (!num_packs || !forEachExpansion(t, [&] { parseUsingName(); }))
      parseUsingName();
  } while (!failed() && accept(Tok::Comma));
  expect(Tok::Semi);
}

//===----------------------------------------------------------------------===//
// Declarations of headers, which wait until a lookup finds their name
//===----------------------------------------------------------------------===//

// Whether "A b(c);" is no variable. Looks up as few names as possible, because that reads their declarations.
bool Parser::isFunction(const OutlineEntry &e) {
  const Token *const open = &tokens[e.params], *const p = open + 1;
  if (e.is_template || e.has_body || !open[-1].is(Tok::Identifier) || open[-2].is(Tok::Void))
    return true;
  if (p[1].is(Tok::LParen) || p[1].is(Tok::LBrace))
    return isParameterClause(open);
  if (p->is(Tok::RParen) || p->is(Tok::Ellipsis) ||
      (!p->is(Tok::Identifier) && !p->is(Tok::ColonColon) && isTypeStart(*p)))
    return true;
  const Token *const after = p->is(Tok::Identifier) ? Outliner(tokens, identifiers).afterTypeName(p) : nullptr;
  if (after && after->is(Tok::Identifier))
    return true;
  if (after == p + 1)
    for (const DeclScope *s = names; s; s = s->parent) {
      if (const Decl *d = s->findKnown(p->ident)) {
        if (isTypeLikeDecl(d))
          return true;
        break;
      }
      if (const uint32_t link = s->pending ? s->pending->outline->find(p->ident) : 0) {
        const OutlineEntry &o = s->pending->outline->entries[s->pending->outline->links[link - 1].entry];
        if (o.name == p->ident && !o.is_template &&
            (o.shape == OutlineEntry::Class || o.shape == OutlineEntry::Typedef || o.shape == OutlineEntry::Alias))
          return true;
        break;
      }
    }
  return isParameterClause(open);
}

// Notes the declaration at the parser instead of reading it, if that is possible.
bool Parser::waitForName() {
  const Outliner outliner(tokens, identifiers);
  OutlineEntry e = outliner.read(t, nullptr);
  if (!outliner.mayWait(e) || (e.shape == OutlineEntry::Function && !isFunction(e)))
    return false;
  e.pack = pack, e.visibility = visibility, e.is_extern_c = is_extern_c, e.is_single_linkage = is_single_linkage;
  if (!names->pending) {
    names->pending = arena.create<PendingMembers>();
    names->pending->outline = &namespace_outlines.emplace_back();
    if (options.reads_all)
      outlined_scopes.push_back(names);
  }
  std::vector<Identifier *> others, mentioned;
  outliner.findNames(e, others, mentioned);
  Outline &o = *names->pending->outline;
  std::erase_if(mentioned, [&](const Identifier *id) {
    for (const DeclScope *s = names; s; s = s->parent)
      if (s->findKnown(id) || (s->pending && s->pending->outline->find(id)))
        return true;
    return false;
  });
  o.entries.push_back(e);
  o.wait(e.name);
  for (const std::vector<Identifier *> &list : {others, mentioned})
    for (const Identifier *id : list)
      o.wait(id);
  names->pending->num_passed = o.entries.size();
  t = &tokens[e.end];
  return true;
}

void Parser::readDeclaration(const DeclScope &scope, uint32_t number) {
  const OutlineEntry e = scope.pending->outline->entries[number];
  const uint32_t outer_limit = std::exchange(read_limit, std::min(read_limit, e.token));
  const uint32_t outer_visibility = std::exchange(visibility, e.visibility);
  // The entries come before each other: this ends.
  const unsigned outer_depth = std::exchange(instantiation_depth, 0);
  {
    InstantiationGuard guard(*this, e.token, const_cast<DeclScope *>(&scope), /*is_immediate=*/false);
    pack = e.pack, is_extern_c = e.is_extern_c, is_single_linkage = e.is_single_linkage;
    // Behind "template <>", if that is there.
    const uint32_t key = e.token + (at(Tok::Template) ? 3 : 0);
    const WaitingClass outer_class = std::exchange(
        waiting_class, e.shape == OutlineEntry::Class ? WaitingClass{&scope, number, key, 0} : WaitingClass{});
    parseTopLevelNow();
    waiting_class = outer_class;
    endEntry(e);
    if (!failed() && indexOf(t) != e.end)
      unsupported(tokens[e.token].loc, "declaration of this form in a header");
    // Nodes of initializers stay.
    ++num_initializers;
  }
  instantiation_depth = outer_depth, visibility = outer_visibility, read_limit = outer_limit;
}

// Reads the definition of a class that was only declared, if there is one.
bool Parser::defineWaiting(Record &r) {
  const auto it = waiting_classes.find(&r);
  if (it == waiting_classes.end())
    return false;
  const WaitingClass w = it->second;
  const OutlineEntry e = w.scope->pending->outline->entries[w.number];
  if (e.token >= read_limit)
    return false;
  waiting_classes.erase(it);
  r.members.pending = nullptr;
  const uint32_t outer_limit = std::exchange(read_limit, e.token);
  const uint32_t outer_visibility = std::exchange(visibility, e.visibility);
  const unsigned outer_depth = std::exchange(instantiation_depth, 0);
  const WaitingClass outer_class = std::exchange(waiting_class, {});
  {
    InstantiationGuard guard(*this, w.key, const_cast<DeclScope *>(w.scope), /*is_immediate=*/false);
    pack = e.pack;
    readClassHere(r, w.body, /*is_instance=*/false);
    ++num_initializers;
  }
  waiting_class = outer_class;
  instantiation_depth = outer_depth, visibility = outer_visibility, read_limit = outer_limit;
  return true;
}

// What defines a member of the class or namespace, or of one around it, may wait for that name.
void Parser::readDefinitionsOf(const DeclScope *scope, const Identifier *name) {
  // The definition may name any of them first, if a directive makes that possible.
  std::array<const Identifier *, 16> path;
  size_t num = 0;
  for (; scope; scope = scope->parent) {
    if (name && num != path.size())
      path[num++] = name;
    if (scope->kind == DeclScope::Namespace && scope->pending)
      for (size_t i = num; i--;)
        readPending(*scope, path[i]);
    name = scope->owner ? scope->owner->name : nullptr;
  }
}

void Parser::readInstantiations() {
  while (!limited_templates.empty() && !failed()) {
    const Template &tmpl = *limited_templates.back();
    limited_templates.pop_back();
    readPending(*tmpl.scope, tmpl.name);
  }
}

void Parser::parseTopLevel() {
  switch (t->kind) {
  case Tok::Semi:
  case Tok::Extension:
  case Tok::StaticAssert:
  case Tok::PragmaBegin:
  case Tok::Asm:
  case Tok::Namespace:
    break;
  case Tok::Inline:
    if (peek().is(Tok::Namespace))
      break;
    [[fallthrough]];
  default:
    if (!client.isInHeader(t->loc))
      readInstantiations();
    else if (names->kind == DeclScope::Namespace && !isBlockScope() && waitForName())
      return;
  }
  parseTopLevelNow();
}

void Parser::parseTopLevelNow() {
  switch (t->kind) {
  case Tok::Semi:
  case Tok::Extension:
    return next();
  case Tok::StaticAssert:
    parseStaticAssert();
    return;
  case Tok::PragmaBegin:
    return parsePragma();
  case Tok::Asm:
    next();
    unit.assembler.push_back(attributeString());
    return expect(Tok::Semi);
  case Tok::Namespace:
    return parseNamespace();
  case Tok::Inline:
    if (peek().is(Tok::Namespace))
      return parseNamespace();
    break;
  case Tok::Using: {
    const AccessGuard guard(*this);
    return parseUsing();
  }
  case Tok::Template:
    return parseTemplate(nullptr);
  case Tok::Extern:
    if (peek().is(Tok::Template))
      return parseTemplate(nullptr);
    if (peek().is(Tok::String)) {
      next();
      const std::string_view language = parseStringText();
      if (failed())
        return;
      if (language != "C" && language != "C++")
        return fail(t->loc, "unknown linkage language");
      const bool outer = std::exchange(is_extern_c, language == "C");
      if (at(Tok::LBrace)) {
        parseDeclarationsInBraces();
      } else {
        is_single_linkage = true;
        parseTopLevel();
        is_single_linkage = false;
      }
      is_extern_c = outer;
      return;
    }
    break;
  case Tok::Export:
  case Tok::CoAwait:
    return unsupported(t->loc, std::string("'") + spelling(t->kind) + "'");
  default:
    break;
  }
  body = function_body.get();
  if (!function)
    body->clear();
  parseSimpleDeclaration(nullptr);
}

//===----------------------------------------------------------------------===//
// Declarations
//===----------------------------------------------------------------------===//

// Whether the parenthesis after the name of a variable begins the parameters of a function.
bool Parser::isParameterClause(const Token *open) {
  const Token *p = open + 1;
  if (p->is(Tok::RParen) || p->is(Tok::Ellipsis))
    return true;
  if (p->is(Tok::This))
    return isTypeName(p[1]);
  if (p->isQualifier() || p->is(Tok::Register) || p->is(Tok::Alignas))
    return true;
  if (p->is(Tok::Identifier) && !p[1].is(Tok::ColonColon) && num_packs)
    if (const Decl *d = findUnqualified(p->ident); d && d->kind == DeclKind::Pack) {
      const auto &pack = static_cast<const PackDecl &>(*d);
      return !pack.is_variable && (pack.elements.empty() || isTypeLikeDecl(pack.elements[0]));
    }
  if (const Token *after; conceptAt(p, after))
    return after->is(Tok::Auto);
  if (failed())
    return false;
  // "X<T> &...x" and "typename X<T>::type..." are types, "X<T>(x)..." is not.
  const Token *const dots = num_packs ? dotsOfParameter(p) : nullptr;
  if (dots && (dots[1].is(Tok::Identifier) || dots[-1].is(Tok::RParen) || dots[-1].is(Tok::RBrace)))
    return dots[1].is(Tok::Identifier);
  if (dots) {
    // Any element says what the pattern is.
    std::vector<const PackDecl *> packs;
    findPacks(p, dots, packs);
    const bool has_element = !packs.empty() && !packs[0]->elements.empty();
    const PackIndexGuard guard(*this, has_element ? 0 : pack_index);
    if (!packs.empty() && !has_element && p->is(Tok::Identifier) && p[1].is(Tok::Less)) {
      const Decl *d = findUnqualified(p->ident);
      const Decl *target = d ? targetOf(const_cast<Decl *>(d)) : nullptr;
      return target && target->kind == DeclKind::Template &&
             static_cast<const Template *>(target)->template_kind != Template::Variable &&
             static_cast<const Template *>(target)->template_kind != Template::Function;
    }
    return isTypeName(*p) && !failed();
  }
  if (!isTypeName(*p) && !(p->is(Tok::LBracket) && p[1].is(Tok::LBracket))) {
    // T::type x
    const Token *const here = std::exchange(t, p);
    const bool is_parameter =
        is_signature && !isBlockScope() && p[1].is(Tok::ColonColon) && parseImpliedTypename() &&
        (at(Tok::Identifier) || outerDeclScope(names)->kind == DeclScope::Class || afterBracket(open)->is(Tok::LBrace));
    t = failed() ? t : here;
    return is_parameter;
  }
  if (failed())
    return false;
  // "T(x)" or "T{}" could be a value, "T x" cannot.
  Trial trial(*this);
  t = p;
  ScopeGuard guard(*this);
  const NamesGuard names_guard(*this);
  DeclSpec spec;
  parseSpecifiers(spec);
  // "typename T::x" without such a type is reported as one.
  if (failed())
    return p->is(Tok::Typename);
  if (spec.is_implicit_int)
    return false;
  Declarator d;
  d.loc = t->loc;
  parseDeclarator(spec.type, d, /*is_abstract_allowed=*/true);
  if (failed() || (d.id && d.id->is_qualified))
    return false;
  // "int a b" is an error, but one in parameters.
  const bool is_sure = d.name && std::none_of(p, t, [](const Token &x) { return x.is(Tok::LParen); });
  if (!at(Tok::Comma))
    return at(Tok::RParen) || at(Tok::Equal) || at(Tok::Ellipsis) || is_sure;
  // "T(x)": the next one decides.
  return std::none_of(p, t, [](const Token &x) { return x.is(Tok::LParen); }) || isParameterClause(t);
}

// What a declaration outside of the scope of its name belongs to.
DeclScope &Parser::enclosingNamespace() {
  DeclScope *s = names;
  while (s->kind != DeclScope::Namespace)
    s = s->parent;
  return *s;
}

// The symbol of the variable has the name of the first member. `out`: as in defineStatic.
void Parser::declareAnonymousUnion(DeclSpec &spec, std::vector<NodeId> *out) {
  auto first_name = [](auto &self, const Record &r) -> Identifier * {
    for (const Field *f : r.fields)
      if (Identifier *name = f->is_anonymous ? self(self, *f->type->record) : f->name)
        return name;
    return nullptr;
  };
  if (!out && spec.storage != Storage::Static && !isInternalScope(names))
    return fail(spec.loc, "anonymous unions at namespace or global scope must be declared 'static'");
  Declarator d;
  d.loc = spec.loc;
  // One that is const needs no value.
  d.type = types.unqualified(spec.type);
  d.name = first_name(first_name, *spec.type->record);
  if (!d.name)
    return;
  Variable *v;
  if (out) {
    v = createInBlock(spec, d.type, d.name, d.loc);
  } else {
    v = create<Variable>(DeclKind::Variable, d.loc, d.name, d.type);
    v->scope = names;
    v->linkage = Linkage::Internal;
  }
  parseVariableInitializer(spec, d, *v, out);
  if (failed())
    return;
  v->type = spec.type;
  Body *const outer = std::exchange(body, out ? body : &unit.globals);
  declareAnonymousMembers(*spec.type->record, reference(v, spec.loc), nullptr);
  body = outer;
}

// The members of unions without a name at namespace or block scope, or in a class.
void Parser::declareAnonymousMembers(const Record &r, NodeId object, DeclScope *scope) {
  auto visit = [&](auto &self, const Record &inner) -> void {
    for (Field *f : inner.fields) {
      if (f->is_anonymous) {
        self(self, *f->type->record);
        continue;
      }
      if (!f->name)
        continue;
      const Decl *other = scope ? find(*scope, f->name) : lookupInScope(f->name);
      while (scope && other && isTypeLikeDecl(other))
        other = other->next;
      if (other && !isTypeLikeDecl(other) &&
          !complain(f->loc, std::string("member of anonymous ") + (inner.is_union ? "union" : "struct") +
                                " redeclares '" + std::string(f->name->name) + "'"))
        return;
      if (other)
        continue;
      if (scope) {
        auto *u = create<UsingDecl>(DeclKind::Using, f->loc, f->name, {});
        u->target = f;
        declare(u, *scope);
        continue;
      }
      Variable *v = create<Variable>(DeclKind::Variable, f->loc, f->name, f->type);
      v->is_local = isBlockScope();
      v->function = function;
      v->alias = member(object, f->name, false, f->loc);
      v->body = body;
      declareHere(v);
    }
  };
  visit(visit, r);
}

// Only constructors, destructors and conversions have no type in front of the name.
bool Parser::checkResult(const Declarator &d) {
  if (!d.has_no_type ||
      (d.id && (d.id->function_kind == FunctionKind::Constructor || d.id->function_kind == FunctionKind::Destructor ||
                d.id->function_kind == FunctionKind::Conversion)))
    return true;
  failWithoutType(d);
  return false;
}

void Parser::parseSimpleDeclaration(std::vector<NodeId> *out) {
  if (!out && isGuide())
    return parseGuideHere();
  // In a block it is that of the function.
  const AccessGuard access_guard(*this, /*is_known=*/out);
  const bool is_specialized = is_specialization;
  DeclSpec spec;
  const Token *start = t;
  parseSpecifiers(spec);
  if (failed())
    return;
  if (is_specialized && named_types)
    named_types->clear();
  const std::vector<NamedType> types_of_all = named_types ? *named_types : std::vector<NamedType>();
  if (at(Tok::Semi)) {
    if (!checkEmptyDeclaration(spec))
      return;
    if (out)
      flushSizes(*out);
    if (spec.type->isRecord() && !spec.type->record->name && spec.type->record->is_union && spec.defines_type &&
        spec.storage != Storage::Typedef)
      declareAnonymousUnion(spec, out);
    return failed() ? void() : next();
  }
  // auto [a, b] = x;
  if (spec.type->isAuto()) {
    const Token *p = t;
    while (p->is(Tok::Amp) || p->is(Tok::AmpAmp))
      ++p;
    if (p->is(Tok::LBracket) && !p[1].is(Tok::LBracket))
      return parseStructuredBinding(spec, out);
  }
  bool is_first = true;
  do {
    Declarator d;
    d.loc = t->loc;
    if (!is_first)
      parseAttributes(d.attrs);
    // Behind the name of a member its class is where names are looked up.
    NamesGuard names_guard(*this);
    d.has_no_type = spec.is_implicit_int;
    const bool outer_access = std::exchange(ignores_access, ignores_access || is_specialized);
    parseDeclarator(spec.type, d);
    ignores_access = outer_access;
    if (failed() || !checkResult(d))
      return;
    if (is_specialized && named_types)
      named_types->clear();
    if (spec.storage == Storage::Typedef) {
      if (out)
        flushSizes(*out);
      declareTypedef(spec, d);
      checkNamedTypes(nullptr);
      is_first = false;
      continue;
    }
    if (isAbbreviated(d)) {
      if (!is_first || out)
        return unsupported(d.loc, "'auto' in the parameters of this declaration");
      names = names_guard.outerNames();
      return parseAbbreviated(nullptr, start);
    }
    if (d.type->isFunction()) {
      if (out)
        pending_sizes.clear();
      if (parseFunctionDeclaration(spec, d, is_first))
        return;
      is_first = false;
      continue;
    }
    if (!checkSpecifiers(spec, d))
      return;
    Variable *v = declareVariableCXX(spec, d);
    checkNamedTypes(nullptr);
    if (v)
      parseVariableInitializer(spec, d, *v, out);
    checkNamedTypes(nullptr);
    is_first = false;
  } while (!failed() && accept(Tok::Comma) && (!named_types || (*named_types = types_of_all, true)));
  expect(Tok::Semi);
}

//===----------------------------------------------------------------------===//
// Functions
//===----------------------------------------------------------------------===//

// The same function by name and parameters, among those of the scope.
Function *Parser::findFunction(Decl *first, QualType type, FunctionKind kind, uint32_t requires_token,
                               uint32_t enable_if_hash) {
  for (Decl *d = first; d; d = d->next) {
    if (d->kind != DeclKind::Function)
      continue;
    auto *f = static_cast<Function *>(d);
    if (f->type->params.size() != type->params.size() || f->type->is_variadic != type->is_variadic ||
        (f->parent && (f->type->method_quals != type->method_quals || f->type->ref_qualifier != type->ref_qualifier)))
      continue;
    if (!std::equal(f->type->params.begin(), f->type->params.end(), type->params.begin(),
                    [](QualType a, QualType b) { return a->canonical == b->canonical; }))
      continue;
    if (kind == FunctionKind::Conversion && !isSame(f->type.element(), type.element()))
      continue;
    if (!isSameConstraint(f->requires_token, requires_token) || f->attrs.rare->enable_if_hash != enable_if_hash)
      continue;
    return f;
  }
  return nullptr;
}

// Copy and move constructors and assignments, and the default constructor.
SpecialMember Parser::specialMember(const Function &f) {
  if (!f.parent || f.is_static_member || (f.instance && f.instance->from))
    return SpecialMember::None;
  if (f.function_kind == FunctionKind::Destructor)
    return SpecialMember::Destructor;
  const std::span<const QualType> params = f.type->params;
  auto refers_to_own = [&](QualType p) {
    return p->isReference() && p.element()->isRecord() && p.element()->record == f.parent;
  };
  if (f.function_kind == FunctionKind::Constructor) {
    if (!f.num_required && (params.empty() || !refers_to_own(params[0])))
      return f.type->is_variadic && params.empty() ? SpecialMember::DefaultConstructor
             : params.empty() || !f.num_required   ? SpecialMember::DefaultConstructor
                                                   : SpecialMember::None;
    if (!params.empty() && f.num_required <= 1 && refers_to_own(params[0]))
      return params[0]->isLValueReference() ? SpecialMember::CopyConstructor : SpecialMember::MoveConstructor;
    return SpecialMember::None;
  }
  if (f.function_kind == FunctionKind::Operator && f.op == Tok::Equal && params.size() == 1) {
    if (refers_to_own(params[0]))
      return params[0]->isLValueReference() ? SpecialMember::CopyAssignment : SpecialMember::MoveAssignment;
    if (params[0]->isRecord() && params[0]->record == f.parent)
      return SpecialMember::CopyAssignment;
  }
  return SpecialMember::None;
}

// Default arguments come from all declarations.
void Parser::mergeParameters(Function &f, Declarator &d, bool is_definition) {
  if (d.params.empty() && !f.type->params.empty()) {
    // Its type is a typedef.
    if (f.params.empty())
      f.num_required = f.type->params.size();
    return;
  }
  // The names of a definition count; otherwise those of the first declaration, except for packs that it did not have.
  const bool takes_new = is_definition || f.params.size() != d.params.size() || (f.packs.empty() && !d.packs.empty());
  if (f.params.size() == d.params.size())
    for (size_t i = 0; i != d.params.size(); ++i) {
      Variable &old = *f.params[i], &p = *d.params[i];
      if (takes_new ? !p.default_token && old.default_token : p.default_token && !old.default_token) {
        Variable &to = takes_new ? p : old, &from = takes_new ? old : p;
        to.default_token = from.default_token;
        to.init_scope = from.init_scope;
        if (const auto it = default_names.find(&from); it != default_names.end())
          default_names[&to] = it->second;
      }
    }
  if (takes_new)
    f.params = arena.copy(std::span<Variable *const>(d.params)),
    f.packs = arena.copy(std::span<PackDecl *const>(d.packs));
  const DeclScope *outer = names;
  while (outer && outer->kind != DeclScope::Template)
    outer = outer->parent;
  // Only an instance of a generic lambda knows the names in its condition.
  const bool is_generic = f.scope->kind == DeclScope::Class && static_cast<const Record *>(f.scope->owner)->is_lambda;
  const bool has_condition = f.noexcept_token && !outer && !is_signature && !invented && !is_generic;
  if (options.reads_all && (has_condition || std::any_of(d.params.begin(), d.params.end(),
                                                         [](const Variable *p) { return p->default_token; })))
    functions_with_defaults.push_back({&f, has_condition});
  f.num_required = 0;
  while (f.num_required != f.params.size() && !f.params[f.num_required]->default_token &&
         f.params[f.num_required]->type->kind != TypeKind::PackExpansion)
    ++f.num_required;
}

Function *Parser::createFunction(DeclSpec &spec, Declarator &d, DeclScope &scope) {
  Function *f = create<Function>(DeclKind::Function, d.loc, d.name, d.type);
  f->scope = &scope;
  f->first_loc = d.loc;
  f->has_inline_keyword = spec.is_inline;
  if (d.id) {
    f->function_kind = d.id->function_kind;
    f->op = d.id->op;
    f->is_array_operator = d.id->is_array_operator;
  }
  f->declarator_token = d.token;
  f->noexcept_token = d.noexcept_token;
  f->is_exception_known = d.may_throw;
  f->requires_token = d.requires_token;
  DeclScope *s = &scope;
  while (s->kind == DeclScope::Template)
    s = s->parent;
  if (s->kind == DeclScope::Class) {
    f->parent = static_cast<Record *>(s->owner);
    f->linkage = f->parent->linkage;
    f->attrs.visibility = f->parent->visibility;
    f->is_static_member = spec.storage == Storage::Static || (!d.params.empty() && d.params[0]->is_object) ||
                          (f->function_kind == FunctionKind::Operator && (f->op == Tok::New || f->op == Tok::Delete));
  } else {
    const bool is_internal = spec.storage == Storage::Static || (isInternalScope(s) && !is_extern_c);
    f->linkage = is_internal ? Linkage::Internal : Linkage::External;
    f->attrs.visibility = f->linkage == Linkage::External ? visibility : 0;
    f->is_extern_c = is_extern_c && f->linkage == Linkage::External;
  }
  f->has_deduced_result = containsAuto(d.type.element());
  mergeParameters(*f, d, false);
  f->special = specialMember(*f);
  return f;
}

bool Parser::isInternalScope(const DeclScope *s) {
  for (; s; s = s->parent)
    if (s->kind == DeclScope::Namespace && s->owner && static_cast<const NamespaceDecl *>(s->owner)->is_internal)
      return true;
  return false;
}

// `d` was read in the scope of its class if it has one.
Function *Parser::declareFunctionCXX(DeclSpec &spec, Declarator &d) {
  if (failed() || !checkFunction(spec, d, nullptr))
    return nullptr;
  if (is_specialization)
    return declareFunctionSpecialization(spec, d);
  const bool is_qualified = d.id && d.id->is_qualified;
  const bool is_block = !is_qualified && isBlockScope();
  DeclScope *scope = is_qualified ? d.id->scope : is_block || spec.is_friend ? &enclosingNamespace() : names;
  if (!scope) {
    fail(d.loc, "invalid scope of '" + std::string(d.name->name) + "'");
    return nullptr;
  }
  if (d.id && d.id->has_args) {
    // friend void f<>(T);
    if (spec.is_friend && d.id->tmpl)
      return deduceFromType(*d.id->tmpl, d.id->args, d.type);
    fail(d.loc, "template specialization requires 'template<>'");
    return nullptr;
  }
  const FunctionKind kind = d.id ? d.id->function_kind : FunctionKind::Plain;
  if (spec.attrs.is_noreturn || d.attrs.is_noreturn)
    d.attrs.is_noreturn = true;
  if (spec.attrs.enable_if_token && !d.attrs.enable_if_token)
    d.attrs.enable_if_token = spec.attrs.enable_if_token, d.attrs.enable_if_hash = spec.attrs.enable_if_hash;
  Decl *const first = findPrevious(*scope, d, spec.is_friend);
  Function *f = findFunction(first, d.type, kind, d.requires_token, d.attrs.enable_if_hash);
  // One with an explicit object is not the static one with the same type.
  if (f && f->is_static_member && !f->hasExplicitObject() && !d.params.empty() && d.params[0]->is_object)
    f = nullptr;
  if (!f && is_qualified && scope->kind == DeclScope::Namespace) {
    std::vector<Decl *> found;
    if (Decl *o = lookupInScopeOf(*scope, d.name))
      collectOverloads(o, found);
    for (Decl *o : found)
      if (o->kind == DeclKind::Function && !f)
        if (auto *g = static_cast<Function *>(o); isSame(g->type, d.type))
          f = g;
  }
  if (!f && is_qualified) {
    if (spec.is_friend && first)
      if (Function *g = findTemplateFriend(first, d.type))
        return g;
    fail(d.loc, (spec.is_friend ? "friend declaration of '" : "out-of-line definition of '") +
                    std::string(d.name->name) + "' does not match any declaration in " + print(*scope));
    return nullptr;
  }
  if (f && f->inherited && !is_qualified) {
    // The class has its own instead of the inherited one.
    Decl **link = &scope->slot(d.name, arena);
    while (*link != f)
      link = &(*link)->next;
    *link = std::exchange(f->next, nullptr);
    f = nullptr;
  }
  if (f) {
    f->order = std::min(f->order, position());
    if (!f->has_deduced_result && !containsAuto(d.type.element()) && !isSame(f->type.element(), d.type.element())) {
      fail(d.loc, "functions that differ only in their return type cannot be overloaded ('" + print(d.type) +
                      "' and '" + print(f->type) + "')");
      return nullptr;
    }
    if (!is_qualified && scope->kind == DeclScope::Class && !spec.is_friend &&
        f->is_static_member != (spec.storage == Storage::Static) && kind == FunctionKind::Plain) {
      fail(d.loc, "static and non-static member functions with the same parameter types cannot be overloaded");
      return nullptr;
    }
    if (!is_qualified && scope->kind == DeclScope::Class) {
      fail(d.loc,
           kind == FunctionKind::Destructor ? "destructor cannot be redeclared" : "class member cannot be redeclared");
      return nullptr;
    }
    if (spec.storage == Storage::Static && f->linkage == Linkage::External && !f->parent) {
      fail(d.loc, "static declaration of '" + std::string(d.name->name) + "' follows non-static declaration");
      return nullptr;
    }
    if (!checkExceptions(*f, d) || !checkConstexpr(*f, spec, d))
      return nullptr;
    if (d.type.isNoexcept() && !f->type.isNoexcept())
      f->type = types.method(f->type, f->type->method_quals, f->type->ref_qualifier, true);
    if (!spec.is_friend && !is_block)
      f->is_hidden = false;
    if (!is_block && f->params.size() == d.params.size())
      for (size_t i = 0; i != d.params.size(); ++i)
        if (d.params[i]->default_token && f->params[i]->default_token) {
          if (!complain(d.params[i]->loc, "redefinition of default argument"))
            return nullptr;
          d.params[i]->default_token = 0;
        }
    mergeParameters(*f, d, false);
  } else {
    const bool is_other_template = first && first->kind == DeclKind::Template &&
                                   static_cast<const Template *>(first)->template_kind != Template::Function &&
                                   !spec.is_friend;
    if (first && !isTypeLikeDecl(first) && first->kind != DeclKind::Function &&
        (first->kind != DeclKind::Template || is_other_template) && first->kind != DeclKind::Using) {
      fail(d.loc, "redefinition of '" + std::string(d.name->name) + "' as different kind of symbol");
      return nullptr;
    }
    f = createFunction(spec, d, *scope);
    if (f->function_kind == FunctionKind::Constructor && f->num_required <= 1 && !f->type->params.empty() &&
        f->type->params[0]->isRecord() && f->type->params[0]->record == f->parent) {
      fail(d.loc, "copy constructor must pass its first argument by reference");
      return nullptr;
    }
    if (scope->kind == DeclScope::Class && !checkOverload(*f, first))
      return nullptr;
    if (scope->kind == DeclScope::Namespace && !spec.is_friend && !is_block)
      for (const Decl *o = first; o; o = o->next)
        for (const Decl *g = o->kind == DeclKind::Using ? targetOf(const_cast<Decl *>(o)) : nullptr; g; g = g->next)
          if (g->kind == DeclKind::Function && !g->is_hidden && isSame(g->type, f->type) && g->order < o->order &&
              !(f->is_extern_c && static_cast<const Function *>(g)->is_extern_c) && !f->requires_token &&
              !static_cast<const Function *>(g)->requires_token &&
              !complain(d.loc, "declaration conflicts with target of using declaration already in scope"))
            return nullptr;
    f->is_hidden = spec.is_friend || is_block;
    declare(f, *scope);
    if (const uint16_t id = d.name->builtin;
        id && options.builtin && f->is_extern_c && builtinInfo(id).name == d.name->name)
      if (const char *signature = builtinInfo(id).type; *signature && isCompatibleBuiltin(d.type, id)) {
        f->builtin = id;
        f->attrs.is_noreturn |= isNoReturn(Builtin(id));
      }
  }
  if (is_block)
    for (Decl *o = lookupInScope(d.name); o; o = o->next)
      if (o->kind == DeclKind::Using && !static_cast<UsingDecl *>(o)->is_block_external)
        for (const Decl *g = targetOf(o); g; g = g->next)
          if (const auto &h = static_cast<const Function &>(*g);
              g->kind == DeclKind::Function && g->scope != scope && isSame(h.type, f->type) &&
              !(h.is_extern_c && f->is_extern_c) && !h.requires_token && !h.is_hidden)
            return fail(d.loc, "declaration conflicts with target of using declaration already in scope"), nullptr;
  if (!checkDefaultArguments(*f))
    return nullptr;
  if (spec.is_friend && names->kind == DeclScope::Class)
    friend_owners.emplace(f, static_cast<Record *>(names->owner));
  f->is_inline |= spec.is_inline || spec.is_constexpr || spec.is_consteval;
  f->is_constexpr |= spec.is_constexpr || spec.is_consteval;
  f->is_consteval |= spec.is_consteval;
  f->is_linkonce = f->is_inline && f->linkage == Linkage::External;
  f->is_explicit |= spec.is_explicit;
  if (spec.explicit_token)
    f->is_explicit = evaluateAt(spec.explicit_token, names);
  mergeAttributes(*f, spec.attrs), mergeAttributes(*f, d.attrs);
  if (is_block && !lookupInScope(d.name)) {
    auto *u = create<UsingDecl>(DeclKind::Using, d.loc, d.name, {});
    u->target = f, u->is_block_external = true;
    u->order = position();
    f->is_hidden = false, f->order = std::min(f->order, u->order);
    bind(u);
  }
  return f;
}

// The value of a constant expression at another place.
bool Parser::evaluateAt(uint32_t token, DeclScope *scope) {
  ContextGuard guard(*this, &tokens[token], scope);
  trial_depth = guard.context().trial_depth;
  return evaluateHere();
}

bool Parser::evaluateHere() {
  const UnevaluatedGuard guard(*this);
  __int128 value = 0;
  NodeId n = parseConditionalExpression();
  if (!failed())
    n = contextualBool(n);
  if (!failed() && !constantInteger(n, value))
    fail(locOf(n), "expected a constant expression");
  return value;
}

// = 0, = default, = delete after a declaration.
void Parser::parseSpecialDefinition(Function &f) {
  next();
  if (accept(Tok::Default)) {
    if (f.special == SpecialMember::None && !(f.function_kind == FunctionKind::Operator && isDefaultedComparison(f)))
      return fail(t[-1].loc, "only special member functions and comparisons may be defaulted");
    if (f.is_defined)
      return fail(t[-1].loc, "redefinition of '" + nameOf(f) + "'");
    f.is_defaulted = f.is_defined = true;
    if (f.function_kind == FunctionKind::Operator && f.op != Tok::Equal)
      checkDefaultedComparison(f);
    return;
  }
  if (accept(Tok::Delete)) {
    if (at(Tok::LParen))
      t = afterBracket(t);
    f.is_deleted = f.is_defined = f.is_inline = true;
    return;
  }
  if (at(Tok::Number) && textOf(*t) == "0") {
    if (!f.is_virtual)
      return fail(t->loc, "'" + nameOf(f) + "' is not virtual and cannot be declared pure");
    next();
    f.is_pure = true;
    return;
  }
  fail(t->loc, "initializer on function does not look like a pure-specifier");
}

// Returns whether it was the last declarator because a body followed.
bool Parser::parseFunctionDeclaration(DeclSpec &spec, Declarator &d, bool is_first) {
  Function *f = declareFunctionCXX(spec, d);
  if (!f)
    return true;
  checkNamedTypes(f);
  if (at(Tok::Equal)) {
    if (peek().is(Tok::Delete) && f->first_loc != d.loc &&
        !complain(d.loc, "deleted definition must be first declaration"))
      return true;
    parseSpecialDefinition(*f);
    if (f->is_defaulted) {
      // Outside of the class it is a definition that other files do not have.
      f->is_defined = true;
      if (!checkDefaulted(*f, /*is_first=*/false))
        return true;
      finishDefaultedLater(*f, d.loc);
      if (!f->is_inline && !f->is_deleted) {
        f->is_linkonce = false;
        emitFunction(*f);
      }
    }
    return false;
  }
  if (at(Tok::LBrace) || at(Tok::Colon) || at(Tok::Try)) {
    if (!is_first)
      fail(d.loc, "expected ';' after a declaration");
    else if (isBlockScope() && function && !(d.id && d.id->is_qualified))
      fail(d.loc, "function definition is not allowed here");
    else
      beginBody(*f, d);
    return true;
  }
  if (!f->attrs.rare->alias.empty())
    unit.definitions.push_back(f);
  return false;
}

// The token behind the body of a function, which begins at `p` with its initializers.
const Token *Parser::afterBody(const Token *p) const {
  const bool is_try = p->is(Tok::Try);
  if (is_try)
    ++p;
  if (p->is(Tok::Colon)) {
    ++p;
    for (;;) {
      while (!p->is(Tok::LParen) && !p->is(Tok::LBrace) && !p->is(Tok::Eof))
        ++p;
      if (p->is(Tok::Eof))
        return p;
      p = afterBracket(p);
      if (p->is(Tok::Ellipsis))
        ++p;
      if (p->is(Tok::LBrace))
        break;
    }
  }
  if (!p->is(Tok::LBrace))
    return p;
  p = afterBracket(p);
  if (is_try)
    while (p->is(Tok::Catch))
      p = afterBracket(afterBracket(p + 1));
  return p;
}

// The brace of the class that is defined at `q`, or null.
const Token *Parser::openOfClass(const Token *q) {
  if ((!q->is(Tok::Struct) && !q->is(Tok::Class) && !q->is(Tok::Union)) || (q != tokens.begin() && q[-1].is(Tok::Enum)))
    return nullptr;
  while (!q->is(Tok::Semi) && !q->is(Tok::Equal) && !q->is(Tok::LParen) && !q->is(Tok::RParen) && !q->is(Tok::Eof) &&
         !q->is(Tok::LBrace))
    if (q->is(Tok::Attribute) || q->is(Tok::Alignas))
      q = afterBracket(q + 1);
    else if (const Token *after = mayOpenTemplateArgs(q) ? afterTemplateArgs(q) : nullptr)
      q = after;
    else
      ++q;
  return q->is(Tok::LBrace) ? q : nullptr;
}

// Behind the declaration at `q`, in a class or namespace. `body`: that of a function, or null.
const Token *Parser::endOfMember(const Token *q, const Token *&body) {
  bool has_params = false;
  body = nullptr;
  if ((q->is(Tok::Public) || q->is(Tok::Private) || q->is(Tok::Protected)) && q[1].is(Tok::Colon))
    return q + 2;
  while (!q->is(Tok::Eof) && !q->is(Tok::RBrace)) {
    if (q->is(Tok::Semi))
      return q + 1;
    if (q->is(Tok::Requires)) {
      const Token *const outer = std::exchange(t, q + 1);
      skipConstraint();
      q = std::exchange(t, outer);
      continue;
    }
    if (const Token *open = has_params ? nullptr : openOfClass(q)) {
      q = afterBracket(open);
      continue;
    }
    if (has_params && (q->is(Tok::LBrace) || q->is(Tok::Colon) || q->is(Tok::Try))) {
      body = q;
      return afterBody(q);
    }
    // A value, or the width of a bit-field.
    if ((q->is(Tok::Equal) && !q[-1].is(Tok::Operator)) || q->is(Tok::Colon)) {
      while (!q->is(Tok::Semi) && !q->is(Tok::Eof) && !q->is(Tok::RBrace))
        q = q->is(Tok::LParen) || q->is(Tok::LBracket) || q->is(Tok::LBrace) ? afterBracket(q) : q + 1;
      continue;
    }
    has_params |= q->is(Tok::LParen) && !q[-1].is(Tok::Alignas) && !q[-1].is(Tok::Attribute) &&
                  !q[-1].is(Tok::Decltype) && !q[-1].is(Tok::Explicit);
    q = q->is(Tok::LParen) || q->is(Tok::LBracket) || q->is(Tok::LBrace) ? afterBracket(q) : q + 1;
  }
  return q;
}

// The parser is at the body of `f`. It is read when something needs it, or at once.
void Parser::beginBody(Function &f, Declarator &d) {
  if (f.is_defined && f.attrs.is_target)
    return unsupported(d.loc, "several versions of a function");
  if (f.is_defined)
    return fail(d.loc, "redefinition of '" + nameOf(f) + "'");
  mergeParameters(f, d, true);
  f.loc = d.loc;
  f.is_defined = true;
  f.body_token = indexOf(t);
  f.body_scope = names;
  f.body_loc = t->loc;
  f.is_static_storage = f.linkage == Linkage::Internal;
  if (!f.is_inline || !f.attrs.rare->asm_name.empty())
    unit.definitions.push_back(&f);
  const Token *end = afterBody(t);
  // Arm: one that turns out to be inline does not decide where the virtual table goes.
  if (options.target.isMacOS() && f.is_inline && f.parent && f.parent->key_function == &f) {
    const Function *next = nullptr;
    for (const Function *v : f.parent->virtual_functions)
      if (v->parent == f.parent && !v->is_pure && !v->is_inline && (!next || v->order < next->order))
        next = v;
    f.parent->key_function = next;
  }
  if (read_limit != ~0u && f.linkage == Linkage::Internal && !f.is_inline) {
    // It is only read because something may use it.
  } else if (!f.is_inline && !(f.attrs.is_target && f.linkage == Linkage::Internal)) {
    parseBodyOf(f);
    if (!failed() && isEmittedAtOnce(f))
      emitFunction(f);
    else
      deferred.push_back(&f);
  } else if ((f.attrs.used && !(f.parent && f.parent->instance)) || (f.parent && f.parent->key_function == &f)) {
    client.first_uses.push_back(&f);
  }
  if (options.reads_all && !f.is_emitted && !isInTemplate(f))
    unread_bodies.push_back(&f);
  if (!failed())
    t = end;
}

void Parser::createThis(Function &f) {
  if (!f.parent || f.is_static_member || f.this_param)
    return;
  Variable *v = createLocal(types.pointerTo(objectOf(f)).with(f.type->method_quals & QualType::Restrict),
                            specialName("this"), f.loc);
  v->is_parameter = true;
  v->function = &f;
  f.this_param = v;
}

// The depth of the innermost instance around it, or 0.
static uint32_t depthOf(const Function &f);
static uint32_t depthOf(const Record &r) {
  if (r.instance)
    return r.instance->depth;
  if (r.function)
    return depthOf(*r.function);
  const DeclScope *s = r.scope;
  while (s && s->kind != DeclScope::Class)
    s = s->parent;
  return s ? depthOf(*static_cast<const Record *>(s->owner)) : 0;
}
static uint32_t depthOf(const Function &f) {
  return f.instance ? f.instance->depth : f.parent ? depthOf(*f.parent) : 0;
}

// Reads the tokens of a body, or makes that of a defaulted function. f.body has it then.
void Parser::parseBodyOf(Function &f) {
  // A constraint in the class can need the function.
  if (f.parent && !f.is_body_parsed && !failed())
    completeRecord(*f.parent);
  if (f.is_body_parsed || failed())
    return;
  f.is_body_parsed = true;
  if (!f.is_defaulted && !f.inherited && !f.body_token)
    readDefinitionsOf(f.scope, f.name);
  if (!f.is_defaulted && !f.inherited && (!f.body_token || (f.instance && f.instance->from)))
    instantiateDefinition(f);
  if (f.is_defaulted || f.inherited)
    return synthesizeBody(f);
  if (!f.body_token || failed()) {
    f.is_body_parsed = false;
    return;
  }
  if (f.attrs.needs_extension)
    return unsupported(f.loc, "attribute 'target'");
  const bool is_nested = f.parent && f.parent->is_local && !f.parent->is_lambda;
  f.is_body_pending = true;
  {
    ContextGuard guard(*this, &tokens[f.body_token], f.body_scope, is_nested);
    const DepthGuard depth_guard(*this, depthOf(f));
    function = &f;
    ScopeGuard scope_guard(*this);
    createThis(f);
    for (Variable *p : f.params) {
      p->function = &f;
      if (p->type->isRecord())
        requireComplete(p->type, p->loc);
    }
    bindParameters(f);
    const QualType result = f.type.element();
    if (!failed() && !result->isVoid() && !containsAuto(result) && !result->isReference())
      requireComplete(result, f.loc);
    if (!failed())
      parseFunctionStatements(f);
    if (!failed())
      f.body = function_body.release();
  }
  f.is_body_pending = false;
  if (!failed())
    client.check(f, *f.body);
}

// The body from its initializers or brace on.
void Parser::parseFunctionStatements(Function &f) {
  std::vector<NodeId> statements;
  body->scopes.push({0, 0});
  result_pattern = containsAuto(f.type.element()) ? f.type.element() : types.voidType();
  const SourceLoc loc = t->loc;
  const bool is_try = accept(Tok::Try);
  const bool is_structor = f.function_kind == FunctionKind::Constructor || f.function_kind == FunctionKind::Destructor;
  if (f.function_kind == FunctionKind::Constructor)
    initializeMembers(f, statements);
  else if (f.function_kind == FunctionKind::Destructor)
    destroyMembers(f, statements);
  if (failed())
    return;
  if (f.is_condition) {
    // Of the attribute enable_if.
    const NodeId value = contextualBool(parseConditionalExpression());
    if (!failed())
      body->root = statement(NodeKind::Return, loc, fullExpression(value));
    return;
  }
  if (!at(Tok::LBrace))
    return fail(t->loc, "expected the body of a function");
  f.end_loc = tokens[t->match].loc;
  is_function_tried = is_try;
  NodeId root;
  if (is_try) {
    // The handlers do not see what the block declares.
    ScopeGuard guard(*this);
    root = parseBlockItems(loc, 0, nullptr);
  } else {
    root = parseBlockItems(loc, 0, nullptr);
  }
  is_function_tried = false;
  if (failed())
    return;
  if (!statements.empty()) {
    statements.push_back(root);
    root = block(statements, 0, loc);
  }
  if (is_try) {
    is_in_function_try = is_structor;
    root = parseHandlers(root, loc, is_structor, /*is_function=*/true);
    f.end_loc = t[-1].loc;
    is_in_function_try = false;
  }
  captureConstants();
  body->root = root;
  for (auto [name, label] : labels) {
    if (!label->is_defined && !complain(label->loc, "use of undeclared label '" + std::string(label->name->name) + "'"))
      return;
  }
  checkJumps();
  finishFunction(f);
}

// The type of the result if no return statement said it, and the variable that is built in its place.
void Parser::finishFunction(Function &f) {
  if (containsAuto(f.type.element()))
    setResultType(f, types.voidType());
  auto is_inside = [&](uint32_t s, uint32_t outer) {
    while (body->scopes[s].depth > body->scopes[outer].depth)
      s = body->scopes[s].parent;
    return s == outer;
  };
  // While the variable lives, nothing else is returned.
  for (const Returned &r : returned) {
    const Variable *v = r.variable;
    if (v && std::ranges::all_of(returned, [&](const Returned &other) {
          return other.variable == v || uint32_t(other.statement) < v->first_node ||
                 !is_inside(other.scope, v->local_scope);
        })) {
      const_cast<Variable *>(v)->is_result = true;
      node(r.statement).extra = 1;
    }
  }
}

void Parser::setResultType(Function &f, QualType result) {
  QualType type = types.function(result, f.type->params, true, f.type->is_variadic, f.type->is_noreturn);
  f.type = types.method(type, f.type->method_quals, f.type->ref_qualifier, f.type.isNoexcept());
}

// Finds the type of the result of a function that does not say it.
void Parser::deduceResult(Function &f) {
  if (!f.has_deduced_result || !containsAuto(f.type.element()))
    return;
  if (f.is_body_pending)
    return fail(t->loc, "function '" + nameOf(f) + "' with deduced return type cannot be used before it is defined");
  parseBodyOf(f);
  if (!failed() && containsAuto(f.type.element()))
    fail(t->loc, "function '" + nameOf(f) + "' with deduced return type cannot be used before it is defined");
}

// Gives the function to the client, with its body.
void Parser::emitFunction(Function &f) {
  if (failed() || f.is_emitted)
    return;
  // What is defaulted in the class is no part of an instantiation.
  if ((f.instance && f.instance->is_extern && !(f.is_defaulted && f.is_inline)) ||
      (f.attrs.gnu_inline && f.linkage == Linkage::External)) {
    // Another file has it, but an inline one may be inlined here.
    if (!f.is_inline || !(options.inline_definitions || f.attrs.always_inline))
      return;
    f.is_available_externally = true;
  }
  if (!f.body)
    parseBodyOf(f);
  if (failed() || !f.body)
    return;
  f.is_emitted = true;
  if (diags.num_earlier)
    noteUses(*f.body, f.body->root);
  else if (!f.is_available_externally || !callsItself(f, *f.body))
    client.define(f, *f.body);
  if (!f.is_constexpr && !f.keeps_body)
    delete std::exchange(f.body, nullptr);
}

//===----------------------------------------------------------------------===//
// Variables
//===----------------------------------------------------------------------===//

uint32_t Parser::nextLocalNumber(const Identifier *name) { return local_numbers[{function, name}]++; }

Variable *Parser::createInBlock(const DeclSpec &spec, QualType type, Identifier *name, SourceLoc loc) {
  Variable *v = createLocal(type, name, loc);
  v->function = function;
  v->storage = spec.storage;
  v->is_constexpr = spec.is_constexpr;
  if (spec.storage == Storage::Static || spec.is_thread) {
    v->is_local = false;
    v->tls = spec.is_thread ? TLSKind::GeneralDynamic : TLSKind::None;
    v->local_number = nextLocalNumber(name);
    v->is_linkonce = function && function->is_linkonce;
  }
  return v;
}

Variable *Parser::declareVariableCXX(DeclSpec &spec, Declarator &d) {
  QualType type = applyTypeAttributes(d.type, d.attrs, d.loc);
  if (spec.is_constexpr)
    type = types.qualified(type, QualType::Const);
  if (type->isVoid()) {
    fail(d.loc, "variable has incomplete type 'void'");
    return nullptr;
  }
  if (is_specialization && d.id && d.id->has_args)
    return declareVariableSpecialization(spec, d, type);
  const bool is_qualified = d.id && d.id->is_qualified;
  const bool is_block = isBlockScope() && !is_qualified;
  const bool is_static = spec.storage == Storage::Static || spec.is_thread;
  auto redefinition = [&](bool is_variable = true, const Decl *other = nullptr) {
    if (other && other->kind == DeclKind::Using && !static_cast<const UsingDecl *>(other)->is_block_external &&
        targetOf(const_cast<Decl *>(other))->kind != DeclKind::EnumConstant)
      return fail(d.loc, "declaration conflicts with target of using declaration already in scope"), nullptr;
    fail(d.loc,
         "redefinition of '" + std::string(d.name->name) + (is_variable ? "'" : "' as different kind of symbol"));
    return nullptr;
  };
  if (is_block && spec.storage != Storage::Extern) {
    if (spec.storage == Storage::Register && d.attrs.asm_name.empty() && options.lang.standard >= LangOptions::CXX17 &&
        !diags.sources.isSystem(d.loc) &&
        !complain(d.loc, "ISO C++17 does not allow 'register' storage class specifier"))
      return nullptr;
    if (!checkRegisterVariable(spec, d))
      return nullptr;
    const Decl *const other = lookupInScope(d.name);
    const bool is_repeated = other && !is_static && isPlaceholder(*other);
    if (other && !isTypeLikeDecl(other) && !is_repeated)
      return redefinition(targetOf(const_cast<Decl *>(other))->kind == DeclKind::Variable, other);
    if (!checkShadow(d.name, d.loc))
      return nullptr;
    if (is_static && isVariablyModified(type)) {
      fail(d.loc, "variably modified type of a variable with linkage or static storage");
      return nullptr;
    }
    Variable *v = createInBlock(spec, type, d.name, d.loc);
    v->is_repeated = is_repeated;
    mergeAttributes(*v, spec.attrs), mergeAttributes(*v, d.attrs);
    bind(v);
    return v;
  }

  DeclScope *scope = is_qualified ? d.id->scope : is_block ? &enclosingNamespace() : names;
  if (!scope)
    return redefinition();
  if (is_qualified && scope->kind == DeclScope::Class)
    completeRecord(*static_cast<Record *>(scope->owner));
  Variable *v = nullptr;
  for (Decl *o = find(*scope, d.name); o; o = o->next) {
    if (isTypeLikeDecl(o))
      continue;
    if (Decl *target = targetOf(o);
        target->kind == DeclKind::Variable &&
        (o->kind != DeclKind::Using || is_qualified || is_block ||
         static_cast<const UsingDecl *>(o)->is_block_external ||
         (spec.storage == Storage::Extern && is_extern_c && target->type->canonical == type->canonical)))
      v = static_cast<Variable *>(target);
    else
      return redefinition(target->kind == DeclKind::Variable, o);
  }
  if (is_qualified && !v) {
    fail(d.loc, "no member named '" + std::string(d.name->name) + "' in '" +
                    (scope->owner ? qualifiedName(*scope->owner) : "::") + "'");
    return nullptr;
  }
  const QualType before = v ? v->type : QualType();
  auto differs = [&](QualType known) {
    fail(d.loc, (spec.storage != Storage::Extern ? "redefinition of '" : "redeclaration of '") +
                    std::string(d.name->name) + "' with a different type: '" + print(type) + "' vs '" + print(known) +
                    "'");
    return nullptr;
  };
  if (v) {
    if (containsAuto(v->type) || containsAuto(type)) {
      if (!containsAuto(type))
        v->type = type;
    } else if (auto it = outside_bounds.find(v); it != outside_bounds.end() && !types.composite(it->second, type)) {
      return differs(it->second);
    } else if (QualType composite = types.composite(v->type, type);
               composite && isSame(elementOf(v->type), elementOf(type))) {
      v->type = is_block && type->isArray() && !lookupInScope(d.name) ? type : composite;
    } else {
      return differs(v->type);
    }
  } else {
    v = create<Variable>(DeclKind::Variable, d.loc, d.name, type);
    v->storage = spec.storage;
    const bool is_internal = isInternalVariable(spec, type, *scope);
    v->linkage = is_internal ? Linkage::Internal : Linkage::External;
    setThread(*v, spec);
    v->attrs.visibility = v->linkage == Linkage::External ? visibility : 0;
    v->is_extern_c = is_extern_c && v->linkage == Linkage::External;
    v->is_hidden = is_block;
    declare(v, *scope);
  }
  v->is_hidden &= is_block;
  v->is_inline |=
      spec.is_inline || (v->is_static_member && spec.is_constexpr && options.lang.standard >= LangOptions::CXX17);
  v->is_constexpr |= spec.is_constexpr;
  v->is_linkonce |= v->is_inline && v->linkage == Linkage::External;
  // Other files may use the member, as the constexpr can be missing in the class, or they are C++14.
  if (is_qualified && v->is_static_member && v->is_constexpr && v->is_linkonce && !spec.is_inline)
    v->is_used = true;
  mergeAttributes(*v, spec.attrs), mergeAttributes(*v, d.attrs);
  if (is_block) {
    noteBlockBound(*v, before);
    auto *u = create<UsingDecl>(DeclKind::Using, d.loc, d.name, {});
    u->target = v;
    bind(u);
  }
  return v;
}

// Whether a variable of a namespace that is not declared yet is only for this file.
bool Parser::isInternalVariable(const DeclSpec &spec, QualType type, const DeclScope &scope) {
  const bool is_const = !type->isReference() && isTopConst(type) && !type.isVolatile();
  return spec.storage == Storage::Static || (isInternalScope(&scope) && !is_extern_c) ||
         (is_const && spec.storage != Storage::Extern && !spec.is_inline && !is_single_linkage);
}

bool Parser::isTopConst(QualType t) {
  while (t->isArray() && !t.isConst())
    t = t.element();
  return t.isConst();
}

// What follows the declarator of a variable: = x, (x), {x} or nothing. `out`: the statements of a block, or null.
void Parser::parseVariableInitializer(DeclSpec &spec, Declarator &d, Variable &v, std::vector<NodeId> *out) {
  if (!checkAlignas(spec.attrs, d.attrs, v.type))
    return;
  const bool has_init = at(Tok::Equal) || at(Tok::LParen) || at(Tok::LBrace);
  if (out && v.is_local)
    flushSizes(*out);
  const bool is_extern = spec.storage == Storage::Extern || (is_single_linkage && spec.storage == Storage::None);
  if (has_init && out && spec.storage == Storage::Extern)
    return fail(d.loc, "declaration of block scope identifier with linkage cannot have an initializer");
  if (has_init && v.is_static_member && d.id && d.id->is_qualified && !is_specialization &&
      (v.init_token || v.init != NodeId::None))
    return fail(d.loc, "static data member '" + std::string(d.name->name) + "' already has an initializer");
  if (is_specialization && v.is_static_member && !v.instance) {
    Instance *i = createInstance(nullptr, {});
    i->is_explicit_specialization = true;
    v.instance = i;
  }
  if (!has_init && !v.is_local) {
    if (is_extern || !v.attrs.rare->alias.empty()) {
      if (containsAuto(d.type) || isDeducedClass(d.type))
        return void(complain(d.loc, "declaration of variable '" + std::string(d.name->name) + "' with deduced type '" +
                                        print(d.type) + "' requires an initializer"));
      if (!v.attrs.rare->alias.empty())
        unit.definitions.push_back(&v);
      return;
    }
    // "template <> int F<char>::n;" only declares.
    if (is_specialization && v.is_static_member && !v.is_inline)
      return;
    // The definition of a member that has its initializer in the class.
    if (v.is_static_member && (v.is_inline || v.init_token || (v.init != NodeId::None && !v.is_defined))) {
      if (!v.is_inline)
        v.is_defined = true, ensureInitializer(v), unit.definitions.push_back(&v);
      else if (v.is_used)
        client.first_uses.push_back(&v);
      return;
    }
  }
  if (v.is_defined && !v.is_local && v.linkage != Linkage::None)
    return fail(d.loc, "redefinition of '" + std::string(d.name->name) + "'");
  Body *const outer = body;
  if (!v.is_local && !(function && v.linkage == Linkage::None))
    body = &unit.globals;
  const unsigned outer_temporaries = std::exchange(num_temporaries, 0);
  const Decl *outer_context = std::exchange(initialized_variable, &v);
  QualType type = v.type;
  NodeId value = parseInitializerOf(type, d.loc, spec.is_constexpr || spec.is_constinit);
  if (!failed() && value != NodeId::None)
    value = fullExpression(value);
  initialized_variable = outer_context;
  num_temporaries = outer_temporaries;
  const Body *init_body = std::exchange(body, outer);
  if (failed())
    return;
  if ((containsAuto(v.type) && v.type->kind != TypeKind::DecltypeAuto) || v.type->kind == TypeKind::TemplateId)
    checkSameAuto(spec, v.type, type, d.name, d.loc);
  v.type = type;
  if (!checkAlignas(spec.attrs, d.attrs, type))
    return;
  if (failed() || (!isVariable(type) && !requireComplete(type, d.loc, "variable has incomplete type")))
    return;
  if (type->isRecord() && !checkConcrete(type, d.loc, "variable"))
    return;
  if (elementOf(type)->isRecord() && !v.attrs.no_destroy)
    useDestructor(*elementOf(type)->record, d.loc, type->isArray() ? "temporary of type" : "variable of type");
  if (failed())
    return;
  if (v.is_constexpr || isTopConst(type) || type->isReference() || !v.is_local) {
    v.init = value;
    v.body = init_body;
  }
  if ((v.is_constexpr || spec.is_constinit) && !checkConstant(v))
    return;
  if (v.is_local) {
    if (out)
      out->push_back(declareNode(&v, v.is_constexpr ? v.init : value, d.loc));
    return;
  }
  defineStatic(v, d.loc, out);
}

// `out`: the statements of the block that the variable is in, or null.
void Parser::defineStatic(Variable &v, SourceLoc loc, std::vector<NodeId> *out) {
  v.is_defined = true;
  v.definition = position();
  // How functions reach it depends on that.
  if (v.tls != TLSKind::None)
    v.has_dynamic_init = needsDynamicInitialization(v);
  if (v.linkage == Linkage::None) {
    if (!out)
      return;
    v.has_dynamic_init = needsDynamicInitialization(v);
    if (needsInitializer(v)) {
      NodeId n = add(NodeKind::GuardedInit, types.voidType(), loc, v.has_dynamic_init ? v.init : NodeId::None);
      node(n).decl = &v;
      out->push_back(n);
    } else {
      out->push_back(declareNode(&v, NodeId::None, loc));
    }
    return;
  }
  unit.definitions.push_back(&v);
}

// The value of an object of the type from the tokens after its declarator, or None if it stays uninitialized.
NodeId Parser::parseInitializerOf(QualType &type, SourceLoc loc, bool is_constant) {
  if (accept(Tok::Equal)) {
    NodeId e = parseInitializerClause();
    if (failed())
      return e;
    if (type->isAuto() || containsAuto(type) || type->kind == TypeKind::TemplateId)
      deduceInitialized(type, {&e, 1}, node(e).is(NodeKind::BracedList), InitKind::Copy, loc);
    return failed() ? e : initialize(type, e, InitKind::Copy, loc);
  }
  if (at(Tok::LBrace)) {
    NodeId e = parseBracedList();
    if (failed())
      return e;
    if (containsAuto(type) || type->kind == TypeKind::TemplateId)
      deduceInitialized(type, {&e, 1}, true, InitKind::Direct, loc);
    return failed() ? e : initialize(type, e, InitKind::Direct, loc);
  }
  if (accept(Tok::LParen)) {
    std::vector<NodeId> args;
    parseArguments(args);
    if (failed())
      return errorNode(loc);
    if (containsAuto(type) || type->kind == TypeKind::TemplateId)
      deduceInitialized(type, args, false, InitKind::Direct, loc);
    if (failed())
      return errorNode(loc);
    const NodeId value = initializeDirect(type, args, loc);
    if (type->isArray() && type->is_unbounded && !failed())
      type = types.qualified(typeOf(value), type.quals());
    return value;
  }
  if (type->kind == TypeKind::TemplateId)
    deduceInitialized(type, {}, false, InitKind::Direct, loc);
  const auto *v = initialized_variable && initialized_variable->kind == DeclKind::Variable
                      ? static_cast<const Variable *>(initialized_variable)
                      : nullptr;
  const std::string name = v && v->name ? "'" + std::string(v->name->name) + "' " : "";
  if (containsAuto(type))
    fail(loc, "declaration of variable " + name + "with deduced type '" + print(type) + "' requires an initializer");
  if (failed())
    return errorNode(loc);
  if (type->isReference()) {
    fail(loc, "declaration of reference variable " + name + "requires an initializer");
    return errorNode(loc);
  }
  NodeId value = initializeDefault(type, loc);
  const bool is_constexpr = is_constant && v && v->is_constexpr;
  if (!failed() && (is_constexpr || isTopConst(type)) && !hasDefaultValue(type)) {
    fail(loc,
         is_constexpr && v->name && !type->isRecord()
             ? "constexpr variable '" + std::string(v->name->name) + "' must be initialized by a constant expression"
             : "default initialization of an object of const type '" + print(type) + "'" +
                   (type->isRecord() ? " without a user-provided default constructor" : ""));
    return errorNode(loc);
  }
  return value;
}

// Reads the initializer in the class of a static member, or that of a variable of a template.
void Parser::ensureInitializer(Variable &v) {
  if (!v.init_token || failed())
    return;
  const uint32_t token = std::exchange(v.init_token, 0);
  ContextGuard guard(*this, &tokens[token], v.init_scope);
  const DepthGuard depth_guard(*this, instantiation_depth + 1);
  function = const_cast<Function *>(v.function);
  is_in_order = v.is_static_member;
  body = &unit.globals;
  const Decl *outer_context = std::exchange(initialized_variable, &v);
  QualType type = v.type;
  NodeId value = parseInitializerOf(type, v.loc, v.is_constexpr);
  if (!failed() && value != NodeId::None)
    value = fullExpression(value);
  initialized_variable = outer_context;
  if (failed())
    return;
  v.type = type;
  v.init = value;
  v.body = body;
  ++num_initializers;
  if (v.is_constexpr)
    checkConstant(v);
}

//===----------------------------------------------------------------------===//
// The end of the file
//===----------------------------------------------------------------------===//

void Parser::finishUnitCXX() {
  size_t num_examined = 0;
  std::vector<const Entity *> undefined;
  for (bool has_changed = true; has_changed && !failed() && !diags.num_earlier;) {
    findDynamicInitializers(num_examined);
    has_changed = client.defineVariables(unit);
    // What was used may use more.
    while (!client.first_uses.empty() && !failed()) {
      const Entity *e = client.first_uses.back();
      client.first_uses.pop_back();
      has_changed = true;
      readInstantiations();
      Recovery recovery(*this);
      if (e->kind == DeclKind::Function) {
        auto &f = const_cast<Function &>(static_cast<const Function &>(*e));
        if (f.is_deleted)
          fail(f.loc, "attempt to use a deleted function");
        emitFunction(f);
      } else if (e->kind == DeclKind::Variable) {
        auto &v = const_cast<Variable &>(static_cast<const Variable &>(*e));
        const bool is_definition = instantiateVariable(v);
        if (!failed() && is_definition && !v.is_defined && v.linkage != Linkage::None) {
          ensureInitializer(v);
          v.is_defined = true;
          unit.definitions.push_back(&v);
        }
      }
      if (!e->is_defined && !e->is_extern_c)
        undefined.push_back(e);
      if (failed())
        recovery.recover(/*stays=*/true);
    }
    if (failed() || has_changed)
      continue;
    has_changed = emitInitializers();
  }
  if (client.hasRefused())
    return;
  for (auto [f, loc] : explicit_instantiations)
    if (!f->is_defined && !f->is_deleted && !f->is_defaulted && !failed() &&
        !complain(loc,
                  "explicit instantiation of undefined " +
                      (f->parent ? "member function '" + nameOf(*f) + "' of class template '" + print(f->parent->type)
                                 : "function template '" + nameOf(*f)) +
                      "'"))
      return;
  // Set after errors: nothing is lowered, which would find them.
  for (size_t i = 0; i != client.first_uses.size() && diags.num_earlier && !failed(); ++i)
    noteUse(client.first_uses[i]);
  // The list grows.
  for (size_t i = 0; i != outlined_scopes.size() && !failed(); ++i)
    readAllPending(*outlined_scopes[i], /*only_user=*/true);
  checkTemplateBodies();
  checkUnexpandedPacks();
  checkUnreadBodies();
  if (!diags.num_earlier)
    checkUndefined(undefined);
}

// Whether other files cannot name the type. Arguments of templates do not count.
static bool hasNoLinkage(QualType t) {
  if (t->isRecord() || t->isEnum()) {
    const Decl &d = t->isRecord() ? static_cast<const Decl &>(*t->record) : *t->enumeration;
    for (const DeclScope *s = d.scope; s; s = s->parent)
      if (s->kind == DeclScope::Class && static_cast<const Record *>(s->owner)->instance)
        return false;
    return !(t->isRecord() && (t->record->instance || t->record->is_lambda_of_class)) && !hasExternalName(d);
  }
  return std::ranges::any_of(t->params, hasNoLinkage) || (t.element() && hasNoLinkage(t.element()));
}

// [basic.link]/8: what is used has to be defined in this file if no other one can do it.
void Parser::checkUndefined(std::span<const Entity *const> used) {
  for (const Entity *e : used) {
    const auto *v = e->kind == DeclKind::Variable ? static_cast<const Variable *>(e) : nullptr;
    if (e->is_defined || failed() || !e->loc || diags.sources.isSystem(e->loc))
      continue;
    const std::string name = v ? std::string(v->name->name) : nameOf(static_cast<const Function &>(*e));
    // Others know these functions without a definition.
    if (!v && e->scope && e->scope->kind == DeclScope::Namespace &&
        std::ranges::count(
            std::array{"move", "forward", "forward_like", "move_if_noexcept", "as_const", "addressof", "__addressof"},
            name))
      continue;
    const auto *const r =
        e->scope && e->scope->kind == DeclScope::Class ? static_cast<const Record *>(e->scope->owner) : nullptr;
    if (hasNoLinkage(e->type) && !(e->scope && isInternalScope(e->scope)) &&
        (e->linkage == Linkage::External || e->instance || (r && r->instance)))
      complain(e->loc, std::string(v ? "variable '" : "function '") + name +
                           "' is used but not defined in this translation unit, and cannot be defined in any other "
                           "translation unit because its type does not have linkage");
    else if (v && v->is_inline && !e->instance)
      complain(e->loc, "inline variable '" + name + "' is not defined");
  }
}

bool Parser::isOfTemplate(const Variable &v) {
  if (v.instance)
    return !v.instance->is_explicit_specialization;
  return v.scope && v.scope->kind == DeclScope::Class && isInTemplate(*static_cast<const Record *>(v.scope->owner));
}

// Those that an expression names.
void Parser::variablesOfTemplates(const Body &b, NodeId id, std::vector<Variable *> &list) {
  const Node &n = b[id];
  if (n.is(NodeKind::DeclRef) && n.decl->kind == DeclKind::Variable)
    if (auto &v = const_cast<Variable &>(static_cast<const Variable &>(*n.decl)); isOfTemplate(v))
      list.push_back(&v);
  forEachOperand(b, n, [&](NodeId operand) { variablesOfTemplates(b, operand, list); });
}

void Parser::findDynamicInitializers(size_t &num_done) {
  for (; num_done != unit.definitions.size() && !failed(); ++num_done)
    if (Entity *e = unit.definitions[num_done]; e->kind == DeclKind::Variable) {
      Variable &v = static_cast<Variable &>(*e);
      v.has_dynamic_init = needsDynamicInitialization(v);
      if (!v.has_dynamic_init || v.init == NodeId::None)
        continue;
      // They are defined now: the lowering of the initializer uses them too late for the order.
      std::vector<Variable *> named;
      variablesOfTemplates(*v.body, v.init, named);
      for (Variable *w : named)
        if (findInitializer(*w); !failed() && !w->is_defined && (!w->type.isConst() || needsDynamicInitialization(*w)))
          w->is_used = true, client.first_uses.push_back(w);
    }
}

// Whether code must run for a static variable: its initialization, or what registers its destructor.
bool Parser::needsInitializer(const Variable &v) {
  return v.has_dynamic_init || (needsDestructor(v.type) && !v.attrs.no_destroy);
}

// The functions that run before main, one for each priority. Returns whether there were new variables.
bool Parser::emitInitializers() {
  std::map<uint32_t, std::vector<NodeId>> statements;
  // Variables of templates have no order with others, but those may use them.
  std::vector<NodeId> unordered, inline_variables, of_threads, of_templates;
  body = &unit.globals;
  if (body->scopes.empty())
    body->scopes.push({0, 0});
  // An initializer is needed for what it does even if nothing uses the variable, except in templates.
  for (size_t i = 0; i != unit.definitions.size(); ++i) {
    Entity *e = unit.definitions[i];
    if (e->kind != DeclKind::Variable)
      continue;
    auto &v = static_cast<Variable &>(*e);
    const bool is_in_template = isOfTemplate(v);
    if (v.is_init_emitted || (is_in_template && !v.is_used) || !needsInitializer(v))
      continue;
    if (failed())
      return false;
    v.is_init_emitted = true;
    if (v.tls != TLSKind::None && !v.thread_wrapper && v.has_dynamic_init && !is_in_template && !v.is_static_member &&
        !complain(v.loc, "initializer for thread-local variable must be a constant expression"))
      return false;
    // What is known already only needs its destructor at the end.
    NodeId n = add(NodeKind::GuardedInit, types.voidType(), v.loc, v.has_dynamic_init ? v.init : NodeId::None);
    node(n).decl = &v;
    (is_in_template           ? v.tls == TLSKind::None ? unordered : of_templates
     : v.is_inline            ? inline_variables
     : v.tls != TLSKind::None ? of_threads
                              : statements[v.attrs.rare->init_priority])
        .push_back(n);
  }
  if (failed())
    return false;
  // They were found by their first use, but run in the order of the source.
  auto position_of = [&](NodeId n) {
    const auto &v = *static_cast<const Variable *>(node(n).decl);
    return v.definition ? v.definition : v.order;
  };
  auto comes_before = [&](NodeId a, NodeId b) { return position_of(a) < position_of(b); };
  std::stable_sort(inline_variables.begin(), inline_variables.end(), comes_before);
  for (NodeId n : inline_variables) {
    const auto &v = *static_cast<const Variable *>(node(n).decl);
    std::vector<NodeId> &list = v.tls != TLSKind::None ? of_threads : statements[v.attrs.rare->init_priority];
    list.insert(std::find_if(list.begin(), list.end(), [&](NodeId x) { return comes_before(n, x); }), n);
  }
  for (const auto &[priority, nodes] : statements)
    defineInitializer(nodes, priority);
  if (!unordered.empty()) {
    // Clang and g++ initialize first what the initializer of another one names.
    std::unordered_map<const Decl *, NodeId> waiting;
    for (NodeId n : unordered)
      waiting.emplace(node(n).decl, n);
    std::vector<NodeId> sorted;
    auto visit = [&](auto &self, const Decl *d) -> void {
      const auto it = waiting.find(d);
      if (it == waiting.end())
        return;
      const NodeId n = it->second;
      waiting.erase(it);
      std::vector<Variable *> named;
      variablesOfTemplates(*body, n, named);
      for (const Variable *v : named)
        self(self, v);
      sorted.push_back(n);
    };
    for (NodeId n : unordered)
      visit(visit, node(n).decl);
    defineInitializer(sorted, 65535);
  }
  if (!of_threads.empty())
    defineThreadInitializer(of_threads);
  // A thread initializes each of these when it uses it; it has a guard of its own.
  for (NodeId n : of_templates)
    defineThreadInitializer({n}, false);
  return !statements.empty() || !unordered.empty() || !of_threads.empty() || !of_templates.empty();
}

// Behind the linkage. With the keyword of C++, every use may be the one that has to initialize the variable.
void Parser::setThread(Variable &v, const DeclSpec &spec) {
  if (!spec.is_thread)
    return;
  v.tls = TLSKind::GeneralDynamic;
  if (!spec.may_run_code)
    return;
  Function *f = create<Function>(DeclKind::Function, v.loc, v.name,
                                 types.function(types.pointerTo(types.voidType()), {}, true, false));
  // Those of other compilers for references return something else.
  f->linkage = v.type->isReference() ? Linkage::Internal : v.linkage;
  if (options.target.isMacOS()) {
    f->is_linkonce = v.is_linkonce;
    f->attrs.visibility = v.attrs.visibility;
  } else {
    f->is_linkonce = f->linkage == Linkage::External;
    f->attrs.visibility = f->is_linkonce ? 3 : 0; // hidden
  }
  f->is_defined = f->is_emitted = f->is_inline = true;
  v.thread_wrapper = f;
}

// What a thread does before it uses the variables that need code for their value.
void Parser::defineThreadInitializer(const std::vector<NodeId> &variables, bool has_guard) {
  const std::string suffix = num_thread_initializers ? "." + std::to_string(num_thread_initializers) : "";
  ++num_thread_initializers;
  std::vector<NodeId> statements;
  if (has_guard) {
    // static __thread char guard; if (guard) return; guard = 1;
    const QualType flag = types.charType();
    Variable *guard = create<Variable>(DeclKind::Variable, 0, &identifiers.get("__tls_guard" + suffix), flag);
    guard->attrs.ownRare(arena).asm_name = guard->name->name;
    guard->linkage = Linkage::Internal;
    guard->tls = TLSKind::GeneralDynamic;
    guard->is_defined = guard->is_used = true;
    unit.definitions.push_back(guard);
    guard->body = body;
    const NodeId is_done = contextualBool(reference(guard, 0));
    statements = {statement(NodeKind::If, 0, is_done, statement(NodeKind::Return, 0)),
                  toVoid(assignCXX(reference(guard, 0), constant(1, flag, 0), 0))};
  }
  statements.insert(statements.end(), variables.begin(), variables.end());
  Function *f = create<Function>(DeclKind::Function, 0, &identifiers.get("__tls_init" + suffix),
                                 types.function(types.voidType(), {}, true, false));
  f->linkage = Linkage::Internal;
  f->is_extern_c = f->is_defined = f->is_used = f->is_emitted = true;
  f->attrs.ownRare(arena).asm_name = f->name->name;
  body->root = block(statements, 0, 0);
  client.define(*f, *body);
}

void Parser::defineInitializer(const std::vector<NodeId> &statements, uint32_t priority) {
  std::string file = unit.name.substr(unit.name.rfind('/') + 1);
  for (char &c : file)
    if (!isalnum(c) && c != '_' && c != '.')
      c = '_';
  std::string name = "_GLOBAL__sub_I_" + file + (num_init_functions ? "." + std::to_string(num_init_functions) : "");
  if (priority != 65535) {
    const std::string digits = std::to_string(priority);
    name = "_GLOBAL__I_" + std::string(6 - digits.size(), '0') + digits;
  }
  ++num_init_functions;
  Function *f = create<Function>(DeclKind::Function, 0, &identifiers.get(name),
                                 types.function(types.voidType(), {}, true, false));
  f->linkage = Linkage::Internal;
  f->is_extern_c = f->is_defined = f->is_used = f->is_emitted = true;
  f->attrs.ownRare(arena).asm_name = f->name->name;
  f->attrs.is_constructor = true;
  f->attrs.ownRare(arena).constructor_priority = priority;
  f->is_initializer = true;
  body->root = block(statements, 0, 0);
  client.define(*f, *body);
}
