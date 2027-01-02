//===- ParseDeclarations.cpp - Declarations and classes -------------------===//
#include "Front/Parser.h"
#include "Front/References.h"

namespace lamvil::front {
// `at`: the name. The declaration is not in a scope yet.
template <class T> T *Parser::declTree(const Token *first, const Token *at, Identifier *name) {
  T *d = arena.create<T>();
  d->extent = extent(first, at);
  d->name = name, d->base = base, d->depth = depth, d->is_templated = depth;
  d->scope = scope, d->access = access, d->setPack(pack, arena), d->visibility = visibility;
  u.num_lasting += d->kind == DeclTreeKind::Class || d->kind == DeclTreeKind::Enum;
  return d;
}
template VariableTree *Parser::declTree<VariableTree>(const Token *, const Token *, Identifier *);
template ClassTree *Parser::declTree<ClassTree>(const Token *, const Token *, Identifier *);
template TemplateParamTree *Parser::declTree<TemplateParamTree>(const Token *, const Token *, Identifier *);

void Parser::run() {
  while (!at(Tok::Eof) && !is_failed && !u.has_completed) {
    const Token *const start = t;
    Recovery recovery(*this);
    parseTopLevel();
    if (t == start)
      expected("a declaration");
    if (!recovery.goOn())
      return;
  }
  for (const AttributeGroup &g : attribute_groups)
    note(g.at, "unterminated '#pragma clang attribute push' at end of file");
}

void Parser::finishDecl(DeclTree *d, std::vector<DeclTree *> *out) {
  if (is_failed || trial_depth || u.has_completed)
    return;
  if (!out) {
    if (u.references)
      u.references->trees.push(d);
    u.decls.declare(*d);
    return u.completeInstances();
  }
  out->push_back(d);
  if (auto *tt = d->kind == DeclTreeKind::Template ? as<TemplateTree>(d) : nullptr;
      tt && tt->is_specialization && tt->params.empty() && cls)
    cls->specializations.push_back(tt, arena);
}

void Parser::parseTopLevel() {
  if (wait())
    return;
  base = uint32_t(t - tokens.begin());
  const Token *const first = t;
  switch (t->kind) {
  case Tok::Semi:
    next();
    return;
  case Tok::PragmaBegin:
    return parsePragma(PragmaPlace::File);
  case Tok::Namespace:
    return parseNamespace();
  case Tok::Inline:
  case Tok::Static:
  case Tok::Export:
    if (at(Tok::Inline) && peek().is(Tok::Namespace))
      return parseNamespace();
    if (!peek().is(Tok::Template))
      break;
    // Like clang, without any effect.
    if (at(Tok::Export) && u.since(LangOptions::CXX20) &&
        !note(t, "export declaration can only be used within a module interface"))
      return;
    next();
    return parseTopLevel();
  case Tok::Extension:
    next();
    return parseTopLevel();
  case Tok::Extern:
    if (peek().is(Tok::String) && lang.isCXX())
      return parseLinkage();
    if (peek().is(Tok::Template)) {
      next(), next();
      return parseInstantiation(/*is_extern=*/true, first);
    }
    break;
  case Tok::Template:
    if (!peek().is(Tok::Less)) {
      next();
      return parseInstantiation(/*is_extern=*/false, first);
    }
    return parseTemplate(nullptr);
  case Tok::LBracket:
  case Tok::Attribute:
  case Tok::Alignas:
    refuseInFront();
    if (at(Tok::Using))
      return parseUsing(nullptr, /*has_attributes=*/true);
    if (t != first)
      return parseTopLevel();
    if (const Token *const linkage = afterAttributes(t);
        lang.isCXX() && linkage->is(Tok::Extern) && linkage[1].is(Tok::String))
      return parseLinkageWithAttributes(first);
    break;
  case Tok::Using:
    return parseUsing(nullptr);
  case Tok::StaticAssert:
    if (DeclTree *d = parseStaticAssert())
      finishDecl(d, nullptr);
    return;
  case Tok::Asm: {
    next();
    while (at(Tok::Volatile) || at(Tok::Inline))
      next();
    if (!expect(Tok::LParen))
      return;
    auto *d = declTree<AsmTree>(first, first, nullptr);
    d->text = parseText(/*is_asm=*/true);
    if (!is_failed && expect(Tok::RParen) && expectSemicolon(Ending::Stays))
      finishDecl(d, nullptr);
    return;
  }
  case Tok::RBrace:
    if (note(t, "extraneous closing brace ('}')"))
      next();
    return;
  default:
    break;
  }
  parseSimple(nullptr, {}, first);
}

//===----------------------------------------------------------------------===//
// Namespaces
//===----------------------------------------------------------------------===//

NameTree *Parser::parseNamespaceName() {
  // An error before has declared the name.
  const Symbol *const s = at(Tok::Identifier) ? lookup(t->ident, Want::Any).symbol : nullptr;
  if (s && s->kind == SymbolKind::Invalid)
    return expected("namespace name");
  NameTree *const n = parseName(NameUse::Namespace);
  if (n && u.references && !trial_depth)
    u.references->names.push_back({base, n});
  return n;
}

void Parser::parseNamespace() {
  const Token *const first = t;
  // extern "C" in front of it is not directly around its members.
  is_single_linkage = false;
  const bool is_inline = accept(Tok::Inline);
  next();
  std::vector<AttributeTree> attributes;
  const Token *attribute = atAttribute() ? t : nullptr;
  parseAttributes(attributes, AttributePlaces::OnNamespace);
  auto parse_behind = [&](const char *what) {
    refuseLists();
    attribute = !attribute && at(Tok::Attribute) ? t : attribute;
    parseAttributes(attributes, AttributePlaces::OnNamespace, /*takes_lists=*/false);
    if (attribute && what)
      complain(attribute, std::string("attributes cannot be specified on ") + what);
  };
  const uint32_t outer_visibility = open_visibility;
  bool has_visibility = false;
  // Behind the names.
  const Token *behind = t + at(Tok::Identifier), *colons = nullptr;
  for (; at(Tok::Identifier) && behind->is(Tok::ColonColon); behind += behind[1].is(Tok::Inline) ? 3 : 2) {
    if (!behind[1].is(Tok::Identifier) && !(behind[1].is(Tok::Inline) && behind[2].is(Tok::Identifier)))
      break;
    colons = colons ? colons : behind;
  }
  const bool is_alias = at(Tok::Identifier) && afterAttributes(behind)->is(Tok::Equal);
  if (is_alias && colons)
    return void(reject(colons, "namespace alias must be a single identifier"));
  if (is_inline && (is_alias || colons))
    complain(first, is_alias ? "namespace alias cannot be inline" : "nested namespace definition cannot be 'inline'");
  const Restore<Scope *> outer(scope, scope);
  if (is_alias) {
    // namespace A = B::C;
    const Token *const word = t;
    next();
    parse_behind("namespace alias");
    next();
    NameTree *n = parseNamespaceName();
    if (!n)
      return;
    const Symbol *s = targetOf(n->symbol);
    if (!s || s->kind != SymbolKind::Namespace)
      return void(expected("namespace name"));
    const std::string error = aliasError(declarationScope()->find(word->ident), *s->members(), word);
    if (!error.empty() && !complain(word, error))
      return;
    if (!trial_depth && error.empty()) {
      Symbol *alias = arena.create<Symbol>();
      alias->kind = SymbolKind::Namespace, alias->name = word->ident, alias->order = ++u.num_orders;
      alias->setMembers(s->members());
      declarationScope()->add(*alias, arena);
    }
    if (u.references && !trial_depth)
      u.references->declareNamespace(word->loc, first->loc, t[-1].loc, *declarationScope(), word->ident, word->loc,
                                     hir::Declaration::NamespaceAlias);
    expectSemicolon(Ending::Skips);
    return;
  }
  bool is_last_inline = is_inline;
  if (isLocalScope()) {
    if (!note(t, "namespaces can only be defined in global or namespace scope"))
      return;
    while (!at(Tok::LBrace) && !at(Tok::Semi) && !at(Tok::Eof))
      next();
    t = after(t);
    return;
  }
  // The names, with what they are in the source.
  SmallVector<std::pair<const Token *, const Scope *>> written;
  do {
    if (accept(Tok::Inline))
      is_last_inline = true;
    Identifier *name = nullptr;
    const Token *const word = t;
    if (at(Tok::Identifier)) {
      name = t->ident;
      next();
    } else if (!at(Tok::LBrace)) {
      return void(expected("identifier or '{'"));
    }
    if (t == behind)
      parse_behind(colons ? "a nested namespace definition" : nullptr);
    Identifier *const key = name ? name : &u.identifiers.get("(anonymous namespace)");
    Symbol *s = visible(scope->find(key), Want::Namespace);
    if (SmallVector<Symbol *> found; !s && name) {
      // One of an inline namespace in this one is meant.
      SmallVector<Scope *> visited;
      findInNamespace(*scope, key, Want::Namespace, found, visited, Within::Inline);
      s = found.size() == 1 ? found[0] : nullptr;
    }
    // A using-declaration that names a namespace has no members.
    s = s && s->members() ? s : nullptr;
    if (is_last_inline && s && !s->members()->is_inline &&
        !complain(word, "non-inline namespace cannot be reopened as inline"))
      return;
    if (is_last_inline && !s && scope == &u.global && key->name == "std" &&
        !complain(word, "cannot declare the namespace 'std' to be inline"))
      return;
    // One with an alias in front of it is another one.
    s = s && s->members()->symbol() == s ? s : nullptr;
    const Symbol *const other = s ? nullptr : scope->find(key);
    const bool is_refused = other && other->kind != SymbolKind::Invalid &&
                            (other->kind != SymbolKind::Template || !declaresFunction(*other));
    if (is_refused)
      complain(word, "redefinition of " + quoted(name) + " as different kind of symbol");
    if (!s) {
      Scope *members = arena.create<Scope>();
      members->kind = Scope::Namespace, members->parent = scope, members->is_inline = is_last_inline;
      s = arena.create<Symbol>();
      s->kind = SymbolKind::Namespace, s->name = key, s->order = ++u.num_orders, s->setMembers(members);
      Scope::Rare &rare = members->ownRare(arena);
      rare.symbol = s;
      if (!is_refused)
        scope->add(*s, arena);
      auto *d = arena.create<Space>();
      d->names = members;
      d->kind = DeclKind::Namespace, d->loc = word->loc, d->name = name, d->is_inline = is_last_inline;
      d->members.kind = DeclScope::Namespace, d->members.owner = d;
      const Scope *around = scope;
      d->members.parent = around->entity() ? &around->entity()->members : &u.global_names;
      d->scope = d->members.parent;
      d->is_internal = !name || (around->entity() && around->entity()->is_internal);
      rare.entity = d;
      if (is_last_inline || !name)
        scope->ownRare(arena).nominated.push_back({members, 0}, arena);
    }
    // The compiler has declared std.
    if (NamespaceDecl &d = *s->members()->entity(); !d.loc)
      d.loc = word->loc;
    if (u.references)
      u.references->add(word->loc, key, s->members()->entity()->loc);
    if (!attributes.empty()) {
      Attributes a;
      Errors errors(u);
      Cx cx;
      cx.errors = &errors, cx.base = &tokens[base];
      u.type_trees.attributesOf(cx, save(attributes), a);
      if (a.is_abi_tag && a.abi_tags.empty() && name)
        s->members()->entity()->abi_tags = save(std::vector<std::string_view>{name->name});
      else if (!a.abi_tags.empty())
        s->members()->entity()->abi_tags = a.abi_tags;
      // The pragma counts for types, too.
      if (a.visibility || (a.type_visibility && !visibilities[open_visibility].pragma))
        pushVisibility(a.visibilitiesIn(visibility), nullptr), has_visibility = true;
    }
    scope = s->members();
    is_last_inline = false;
    written.push_back({word, scope});
  } while (accept(Tok::ColonColon));
  if (!expect(Tok::LBrace))
    return;
  while (!at(Tok::RBrace) && !is_failed) {
    if (at(Tok::Eof))
      return void(expected("'}'"));
    Recovery recovery(*this);
    parseTopLevel();
    if (!recovery.goOn())
      return;
  }
  if (has_visibility) {
    if (const Token *const push = visibilities[open_visibility].pragma)
      complain(push, "#pragma visibility push with no matching #pragma visibility pop");
    open_visibility = outer_visibility, visibility = visibilities[open_visibility].visibility;
  }
  if (u.references && !trial_depth && at(Tok::RBrace))
    for (const auto &[word, members] : written)
      u.references->declareNamespace(word->loc, first->loc, t->loc, *members->parent,
                                     word->is(Tok::Identifier) ? word->ident : nullptr, members->entity()->loc,
                                     hir::Declaration::Namespace);
  expect(Tok::RBrace);
}

void Parser::parseLinkage() {
  const Token *const first = t;
  next();
  const Restore<bool> language(is_extern_c, parseText() == "C");
  if (afterAttributes(t)->is(Tok::LBrace))
    refuseLists();
  // extern "C" int x; is only a declaration.
  const Restore<bool> single(is_single_linkage, !at(Tok::LBrace));
  if (accept(Tok::LBrace)) {
    while (!at(Tok::RBrace) && !is_failed) {
      if (at(Tok::Eof))
        return void(expected("'}'"));
      Recovery recovery(*this);
      parseTopLevel();
      if (!recovery.goOn())
        return;
    }
    expect(Tok::RBrace);
    return;
  }
  (void)first;
  parseTopLevel();
}

// As in clang, attributes in front of extern "C" are about one simple declaration behind it, and about nothing else.
void Parser::parseLinkageWithAttributes(const Token *first) {
  t = afterAttributes(t);
  const Token *p = t;
  while (p->is(Tok::Extern) && p[1].is(Tok::String))
    p += 2;
  if (p->is(Tok::LBrace) || p->is(Tok::Template) || p->is(Tok::Namespace) || p->is(Tok::Using) ||
      p->is(Tok::StaticAssert) || p->is(Tok::Asm) || p->is(Tok::Semi) ||
      (p->is(Tok::Extern) && p[1].is(Tok::Template)) || (p->is(Tok::Inline) && p[1].is(Tok::Namespace)))
    return parseLinkage();
  const Token *const linkage = std::exchange(t, first);
  std::vector<AttributeTree> attributes;
  parseAttributes(attributes);
  t = linkage;
  const Restore<bool> language(is_extern_c, is_extern_c), single(is_single_linkage, true);
  while (at(Tok::Extern) && peek().is(Tok::String)) {
    next();
    is_extern_c = parseText() == "C";
  }
  parseSimple(nullptr, {}, first, /*is_condition=*/false, std::move(attributes));
}

//===----------------------------------------------------------------------===//
// using, static_assert
//===----------------------------------------------------------------------===//

void Parser::parseUsing(std::vector<DeclTree *> *out, bool has_attributes, bool is_alias_only) {
  const Token *const first = t;
  next();
  if (!is_alias_only && accept(Tok::Namespace)) {
    NameTree *n = parseNamespaceName();
    if (!n)
      return;
    if (declarationScope()->kind == Scope::Class)
      return void(fail(first, "'using namespace' is not allowed in classes"));
    const Symbol *s = targetOf(n->symbol);
    // Like clang, although nothing declares std.
    if (!s && !n->isQualified() && n->id && n->id->name == "std" && accept(Tok::Semi))
      return;
    if (!s || s->kind != SymbolKind::Namespace)
      return void(expected("namespace name"));
    if (!trial_depth) {
      declarationScope()->ownRare(arena).nominated.push_back({s->members(), ++u.num_orders}, arena);
      if (u.unit.written && declarationScope()->kind == Scope::Namespace)
        u.unit.written->using_directives.emplace_back(declarationScope()->entity(), s->members()->entity());
    }
    has_local_operators |= declarationScope()->kind == Scope::Block;
    std::vector<AttributeTree> ignored;
    if (at(Tok::Attribute))
      parseAttributes(ignored);
    expectSemicolon(Ending::Skips);
    return;
  }
  if (!is_alias_only && at(Tok::Enum)) {
    next();
    TypeTree *type = parseTypeOfName(false);
    if (!type)
      return;
    if (u.references)
      u.references->names.push_back({base, type->name});
    const ScopeRef r = scopeOf(*type, base);
    if (r.kind != ScopeRef::Enum) {
      if (r.kind == ScopeRef::Dependent)
        fail(first, "using-enum cannot name a dependent type");
      else
        fail(first, "expected an enumeration");
      return;
    }
    EnumTree *e = r.enumeration->definition ? r.enumeration->definition : r.enumeration;
    // The class of A<int>::E, which is not that of the tree.
    const QualType known = e->is_templated ? knownType(*type) : QualType();
    Class *const in =
        known && known->isEnum() && !known->is_dependent ? Templates::classAround(known->enumeration->scope) : nullptr;
    for (EnumeratorTree *c : e->enumerators) {
      Symbol *s = declare(SymbolKind::Using, c->name, nullptr);
      Symbol *const target = e->inner->find(c->name);
      Symbol::Rare &rare = s->ownRare(arena);
      rare.target = target, rare.target_class = in;
      s->is_templated = target->is_templated && !in;
    }
    expectSemicolon(Ending::Skips);
    return;
  }
  if (is_alias_only || (at(Tok::Identifier) && (peek().is(Tok::Equal) || peek().is(Tok::Attribute) ||
                                                peek().is(Tok::LBracket) || peek().is(Tok::Alignas)))) {
    // using X = T;
    const Token *const word = t;
    if (!at(Tok::Identifier))
      return void(expected("'='"));
    next();
    std::vector<AttributeTree> attributes;
    parseAttributes(attributes, AttributePlaces::OnTypedef);
    if (has_attributes && at(Tok::Equal))
      complain(t, "misplaced attributes; expected attributes here");
    if (!expect(Tok::Equal))
      return;
    auto *d = declTree<TypedefTree>(first, word, word->ident);
    Specifiers s;
    if (!parseSpecifiers(s, /*is_type_only=*/true))
      return;
    Declarator declarator;
    declarator.is_type_only = true;
    if (!parseDeclarator(s.type, declarator, /*is_abstract_allowed=*/true) ||
        (declarator.function && !checkNoDefaultArguments(*declarator.function)) ||
        (declarator.id && !complain(declarator.at, "type-id cannot have a name")))
      return;
    d->type = declarator.type;
    refuseAuto(d->type, "type alias");
    checkPacks(d->type, word, "declaration type");
    attributes.insert(attributes.end(), s.attributes.begin(), s.attributes.end());
    attributes.insert(attributes.end(), declarator.attributes.begin(), declarator.attributes.end());
    d->setAttributes(save(attributes), arena);
    checkAlignas(d->attributes(), nullptr);
    if (s.type->kind == TypeTreeKind::Tag) {
      finishDecl(s.type->decl, out);
      if (s.type == d->type && !s.type->decl->name) {
        d->unnamed = s.type->decl;
        if (u.references)
          u.references->nameForLinkage(*s.type->decl, *word->ident);
      }
    }
    declare(SymbolKind::Typedef, word->ident, d);
    if (expectSemicolon(Ending::Skips)) {
      d->extent = extent(first, word);
      finishDecl(d, out);
    }
    return;
  }
  do {
    Part name(*this);
    // The names behind one with an error are declared.
    if (!parseUsingName(first, out) && !name.skip(Tok::Semi))
      return;
  } while (accept(Tok::Comma));
  expectSemicolon(Ending::Skips);
}

bool Parser::parseUsingName(const Token *first, std::vector<DeclTree *> *out) {
  const Token *const start = t;
  const bool is_typename = accept(Tok::Typename);
  NameTree *n = parseName(NameUse::Declarator);
  if (!n)
    return false;
  if (afterAttributes(t)->is(Tok::Equal))
    return fail(start, "name defined in alias declaration must be an identifier"), false;
  // using A::A;
  if (n->function_kind == FunctionKind::Plain && n->scope() && n->scope()->id == n->id &&
      (!n->scope()->symbol || targetOf(n->scope()->symbol)->kind != SymbolKind::Namespace)) {
    n->function_kind = FunctionKind::Constructor;
    n->id = id_ctor, n->symbol = nullptr;
  }
  const Token *const word = &tokens[base + n->extent.at];
  if (is_typename && (n->function_kind != FunctionKind::Plain || n->has_args) &&
      !complain(word, "typename is allowed for identifiers only"))
    return false;
  if (n->function_kind == FunctionKind::Destructor)
    return fail(word, "using declaration cannot refer to a destructor"), false;
  // parseName() ignores it, as the name of a declarator only has to match a declaration.
  if (n->symbol && n->scope() && n->function_kind == FunctionKind::Plain)
    if (const Found found = lookupIn(scopeOf(*n->scope()), n->id, Want::Any); found.is_ambiguous)
      return complain(word, ambiguity(*n->id, found));
  auto *d = declTree<UsingTree>(first, word, n->id);
  d->target = n, d->is_typename = is_typename, d->is_expansion = expands(n->mask);
  std::vector<AttributeTree> attributes;
  parseAttributes(attributes);
  checkPacks(n, &tokens[base + (n->scope() && n->scope()->mask & HasPack ? n->extent.first : n->extent.at)],
             "using declaration");
  d->extent.first = rel(start);
  d->may_be_missing = std::ranges::any_of(
      attributes, [](const AttributeTree &a) { return a.rule && a.rule->name == "using_if_exists"; });
  // Only the analysis knows the instances for local classes.
  if (!n->symbol && !n->mask && n->function_kind == FunctionKind::Plain) {
    if (d->may_be_missing)
      return true;
    return fail(word, missingName(*n)), false;
  }
  if (!checkUsing(*n, start, word, is_typename))
    return false;
  if (n->function_kind == FunctionKind::Plain)
    checkShadow(n->id, word);
  Symbol *s = declare(SymbolKind::Using, n->id, d);
  if (s->scope->kind == Scope::Class && s->access != Access::Public)
    as<ClassTree>(s->scope->owner)->has_hidden_using = true;
  has_local_operators |= n->function_kind == FunctionKind::Operator && declarationScope()->kind == Scope::Block;
  if (n->symbol) {
    // Other functions can be in front of a using-declaration.
    Symbol *const target = targetOf(n->symbol);
    if (s->scope->kind == Scope::Class && s->access != Access::Public && target->scope->kind == Scope::Class)
      as<ClassTree>(target->scope->owner)->has_hidden_member = true;
    const bool is_type = target->kind == SymbolKind::Class || target->kind == SymbolKind::Enum || namesType(target);
    Symbol::Rare &rare = s->ownRare(arena);
    if (is_type || !n->symbol->prev)
      rare.target = target, rare.target_class = classOfTarget(n->symbol, n->in());
    else
      rare.target = n->symbol, rare.target_class = n->in();
    s->is_templated = n->mask & ~UsesFrame;
    if (!trial_depth && target && !checkConflicts(*s, word))
      return !is_failed;
  } else {
    s->is_templated &= (n->mask & ~UsesFrame) != 0;
    if (!trial_depth && s->prev && s->scope->kind == Scope::Class && !checkConflicts(*s, word))
      return !is_failed;
  }
  finishDecl(d, out);
  return !is_failed;
}

DeclTree *Parser::parseStaticAssert() {
  const Token *const first = t;
  next();
  if (!expect(Tok::LParen))
    return nullptr;
  auto *d = declTree<StaticAssertTree>(first, first, nullptr);
  {
    const InBrackets brackets(*this);
    if (!(d->condition = parseConstant()) || (accept(Tok::Comma) && !(d->message = parseConstant())))
      return nullptr;
  }
  if (!expect(Tok::RParen) || !expectSemicolon(Ending::Stays))
    return nullptr;
  checkPacks(d->condition, "static assertion");
  d->extent = extent(first);
  return d;
}

//===----------------------------------------------------------------------===//
// Declarators with a scope
//===----------------------------------------------------------------------===//

// "void A::f(": what is behind the name sees A.
void Parser::enterDeclaratorScope(NameTree &n) {
  const Restore<bool> own(is_own_name, true);
  const ScopeRef r = n.scope() ? scopeOf(*n.scope()) : ScopeRef{ScopeRef::Namespace, &u.global};
  std::vector<Scope *> path;
  if (r.kind == ScopeRef::Namespace) {
    // An inline namespace in it may have declared the name.
    Scope *const own = n.symbol && n.symbol->scope ? n.symbol->scope : r.space;
    const Scope *outer = own;
    while (outer != r.space && outer->is_inline)
      outer = outer->parent;
    path.push_back(outer == r.space ? own : r.space);
  } else if (ClassTree *c = classTreeOf(r))
    path.push_back(c->inner);
  else
    return;
  // Those between it and the namespace around the declaration.
  const Scope *here = namespaceAround(scope);
  if (here->real())
    here = here->real();
  for (Scope *s = path[0] ? path[0]->parent : nullptr; s && s != here; s = s->parent)
    if (s->kind == Scope::Class || s->kind == Scope::Namespace)
      path.push_back(s->real() ? s->real() : s);
  if (path.back() == &u.global)
    path.pop_back();
  for (size_t i = path.size(); i--;) {
    if (!path[i])
      continue;
    Scope *s = enter(path[i]->kind, path[i]->owner);
    Scope::Rare &rare = s->ownRare(arena);
    rare.real = path[i], rare.entity = path[i]->entity();
    if (r.kind == ScopeRef::Instance && s->kind == Scope::Class) {
      rare.instance = r.cls;
      for (size_t k = i; k--;)
        rare.instance = rare.instance ? Templates::classAround(rare.instance->scope) : nullptr;
    }
  }
  if (r.kind != ScopeRef::Namespace)
    cls = classTreeOf(r);
}

bool Parser::isMemberSpecialization(const std::vector<TemplateList> &lists, const NameTree *name) {
  return lists.size() > 1 && lists[lists.size() - 2].params.empty() && !lists.back().params.empty() && name &&
         name->isQualified();
}

bool Parser::isParenthesizedName(const Token *p) const {
  if (p->is(Tok::Operator))
    return true;
  const Scope *s = scope;
  while (s->kind == Scope::TemplateParams)
    s = s->parent;
  return p->is(Tok::Identifier) && s->kind == Scope::Class && s->owner->name == p->ident &&
         (p[1].is(Tok::RParen) || p[1].is(Tok::Less));
}

// Whether a declarator without a type follows: A(, A::A(, A::~A(, A::operator T(.
// The name in "C(f)(int)" is not that of a constructor.
bool Parser::isConstructorAhead() {
  const Token *p = t;
  if (p->is(Tok::Identifier) && p[1].is(Tok::LParen)) {
    const Scope *s = scope;
    while (s->kind == Scope::TemplateParams)
      s = s->parent;
    // A deduction guide.
    if (s->kind == Scope::Namespace || (s->kind == Scope::Class && s->owner->name != p->ident))
      return after(p + 1)->is(Tok::Arrow);
    return s->kind == Scope::Class && s->owner->name == p->ident && !p[2].is(Tok::Star) && !p[2].is(Tok::Amp) &&
           !p[2].is(Tok::AmpAmp) && !after(p + 1)->is(Tok::LParen);
  }
  if (isLocalScope())
    return false;
  if (p->is(Tok::ColonColon))
    ++p;
  const Identifier *last = nullptr;
  while (p->is(Tok::Identifier)) {
    const Identifier *const name = p->ident;
    ++p;
    if (p->is(Tok::Less)) {
      const Token *const end = afterArgs(p);
      if (!end)
        return false;
      if (last == name && end->is(Tok::LParen))
        return true;
      p = end;
    }
    if (p->is(Tok::LParen)) {
      if (last == name || (scope->kind == Scope::Class && scope->owner->name == name && !last && p[-1].is(Tok::Greater) &&
                           !after(p)->is(Tok::LParen)))
        return true;
      if (!last || !p[-1].is(Tok::Identifier))
        return false;
      // "L::A(", where L is a typedef of A.
      Trial trial(*this);
      const NameTree *const n = parseName(NameUse::Declarator);
      return n && n->function_kind == FunctionKind::Constructor;
    }
    if (!p->is(Tok::ColonColon))
      return false;
    ++p;
    last = name;
    if (p->is(Tok::Tilde) || p->is(Tok::Operator))
      return true;
    if (p->is(Tok::Template))
      ++p;
  }
  return false;
}

//===----------------------------------------------------------------------===//
// Simple declarations
//===----------------------------------------------------------------------===//

bool Parser::parseInitializer(InitStyle &style, ShortSpan<ExprTree *const> &init, const TypeTree *type) {
  const InBrackets brackets(*this);
  const Restore<const std::vector<TemplateList> *> no_lists(pending_lists, nullptr);
  if (accept(Tok::Equal)) {
    const bool is_list = at(Tok::LBrace);
    ExprTree *e = parseClause(/*is_initializer=*/true, offer({type, base}));
    if (!e)
      return false;
    style = is_list ? InitStyle::CopyList : InitStyle::Copy;
    init = save(std::vector<ExprTree *>{e});
  } else if (atBracedList()) {
    ExprTree *e = parseBracedList({type, base});
    if (!e)
      return false;
    style = InitStyle::List;
    init = save(std::vector<ExprTree *>{e});
  } else if (accept(Tok::LParen)) {
    SmallVector<ExprTree *> args;
    if (!parseList(args, Tok::RParen, nullptr, {type, base}))
      return false;
    style = InitStyle::Direct;
    init = save(args);
  }
  return !is_failed;
}

bool Parser::parseInitializer(ValueTree &v) {
  const Token *const first = t;
  const Restore<bool> own_object(has_object, v.kind == DeclTreeKind::Field);
  if (at(Tok::LParen) && peek().is(Tok::RParen) && !complain(t, "function cannot return function type"))
    return false;
  if (!parseInitializer(v.style, v.init, v.type))
    return false;
  for (ExprTree *e : v.init)
    checkPacks(e, v.style == InitStyle::Direct ? first : &tokens[base + e->extent.first], "initializer");
  if (hasError(v.init) && v.symbol)
    v.symbol->is_broken = true;
  return true;
}

// The class or enumeration that specifiers declare, or null.
static DeclTree *tagOf(TypeTree *type) {
  while (type && type->kind == TypeTreeKind::Qualified)
    type = type->element;
  return type && type->kind == TypeTreeKind::Tag ? type->decl : nullptr;
}

// The struct or union that `type` names, also by a typedef, or null. It can be incomplete.
static ClassTree *namedClass(const TypeTree *type) {
  while (type) {
    if (type->kind == TypeTreeKind::Tag)
      return type->decl->kind == DeclTreeKind::Class ? as<ClassTree>(type->decl) : nullptr;
    if (type->kind == TypeTreeKind::Qualified) {
      type = type->element;
      continue;
    }
    const Symbol *const s = type->kind == TypeTreeKind::Name ? type->name->symbol : nullptr;
    if (s && s->tree && s->tree->kind == DeclTreeKind::Class)
      return as<ClassTree>(s->tree);
    type = s && s->tree && s->tree->kind == DeclTreeKind::Typedef ? as<TypedefTree>(s->tree)->type : nullptr;
  }
  return nullptr;
}

bool Parser::isAutoType(const TypeTree *type) {
  while (type->kind == TypeTreeKind::Qualified)
    type = type->element;
  return type->kind == TypeTreeKind::Auto;
}

// The part of `type` that has to be deduced, or null.
static const TypeTree *autoIn(const TypeTree *type) {
  while (type && type->kind != TypeTreeKind::Auto)
    type = type->element;
  return type;
}

void Parser::refuseAuto(const TypeTree *type, const char *place) {
  if (!(type = autoIn(type)))
    return;
  const Token *const at = &tokens[base + type->extent.at];
  complain(at, (at->is(Tok::Decltype)   ? "'decltype(auto)'"
                : at->is(Tok::AutoType) ? "'__auto_type'"
                                        : "'auto'") +
                   std::string(" not allowed in ") + place);
}

void Parser::refuseAuto(std::span<ParamTree *const> params, const char *place, TypeKind only) {
  for (ParamTree *p : params)
    if (const TypeTree *type = autoIn(p->type); type && (only == TypeKind::Void || type->builtin == only))
      refuseAuto(type, place), p->type = invalidType(&tokens[base + type->extent.at]);
}

// C++26: friend A, T...; `s` has the first type.
void Parser::parseFriendTypes(Specifiers &s, const Token *first, std::vector<DeclTree *> *out) {
  for (Specifiers *one = &s;;) {
    if (!checkEmptyDeclaration(*one, tagOf(one->type)))
      return;
    auto *f = declTree<FriendTree>(first, first, nullptr);
    f->type = one->type;
    f->is_expansion = expands(f->type->mask) && !(f->type->mask & HasError);
    checkPacks(f->is_expansion ? nullptr : f->type, first, "friend declaration");
    finishDecl(f, out);
    if (!at(Tok::Comma))
      return void(expectSemicolon(Ending::Declaration));
    one = arena.create<Specifiers>();
    one->is_friend = true;
    next();
    if (!parseSpecifiers(*one, /*is_type_only=*/false, /*may_lack_type=*/true))
      return;
    if (!one->type)
      return void(expected("a type"));
  }
}

// `lists`: the lists of template parameters in front of it.
void Parser::parseSimple(std::vector<DeclTree *> *out, const std::vector<TemplateList> &lists, const Token *first,
                         bool is_condition, std::vector<AttributeTree> attributes) {
  // Not of what a class in it declares.
  const bool is_linked = std::exchange(is_single_linkage, false);
  const Token *const list = atList() ? t : nullptr;
  parseAttributes(attributes);
  if (at(Tok::Semi)) {
    if (lists.empty() || complain(t, "declaration does not declare anything"))
      next();
    return;
  }
  const Restore<const std::vector<TemplateList> *> own_template(own_lists, &lists);
  if (u.references && !trial_depth)
    for (const TemplateList &list : lists)
      for (const TemplateParamTree *param : list.params)
        u.references->listed_params.push(param);
  auto *s = arena.create<Specifiers>();
  s->is_extern_c = is_extern_c;
  {
    const Restore<const std::vector<TemplateList> *> pending(pending_lists, &lists);
    if (!parseSpecifiers(*s, /*is_type_only=*/false, /*may_lack_type=*/true))
      return;
  }
  if (is_condition || (!lang.isCXX() && declarationScope()->kind == Scope::Class))
    refuseSpecifiers(*s, is_condition ? SpecifierPlace::Condition : SpecifierPlace::TypeName);
  if (is_linked && s->storage != Storage::Typedef) {
    if (s->storage != Storage::None && s->storage != Storage::Extern)
      complain(storageOf(*s), "cannot combine with previous 'extern' declaration specifier");
    s->storage = Storage::Extern;
  }
  DeclTree *const tag = tagOf(s->type);
  if (tag) {
    DeclTree *outer = tag;
    if (tag->kind == DeclTreeKind::Class && as<ClassTree>(tag)->tmpl)
      outer = as<ClassTree>(tag)->tmpl;
    if (at(Tok::Semi) && !checkEmptyDeclaration(*s, tag))
      return;
    const bool is_definition =
        tag->kind == DeclTreeKind::Class ? as<ClassTree>(tag)->is_definition : as<EnumTree>(tag)->is_definition;
    if (s->is_friend && is_definition && lists.empty() && declarationScope()->kind == Scope::Class &&
        wordOf(*s, {Tok::Friend}) < &tokens[base + tag->extent.first] &&
        !complain(&tokens[base + s->extent.first], "cannot define a type in a friend declaration"))
      return;
    const bool is_anonymous = at(Tok::Semi) && !s->is_friend && !tag->name && tag->kind == DeclTreeKind::Class;
    if (!s->is_friend)
      finishDecl(outer, out);
    if (is_anonymous) {
      next();
      if (list && !lang.isCXX())
        complain(list, "an attribute list cannot appear here");
      if (lang.isCXX() || declarationScope()->kind == Scope::Class)
        declareAnonymous(*s, *as<ClassTree>(tag), first, out);
      return;
    }
  }
  // struct A { int a; }; struct B { struct A; };
  if (lang.ms_members && at(Tok::Semi) && declarationScope()->kind == Scope::Class)
    if (ClassTree *const c = namedClass(s->type)) {
      if (!c->definition || !c->definition->is_read)
        return void(fail(first, "field has incomplete type '" + wordsOf(s->extent) + "'"));
      next();
      return declareAnonymous(*s, *c->definition, first, out);
    }
  if (s->is_friend && s->type && lists.empty() && (at(Tok::Comma) || at(Tok::Ellipsis)))
    return parseFriendTypes(*s, first, out);
  const bool is_cut = tag && t == cut_at;
  // A template of classes is all that its declaration declares.
  const bool is_missing =
      is_cut ||
      (tag && (isSemicolonMissing() || (!lists.empty() && !trial_depth && !at(Tok::Semi) &&
                                        tag->kind == DeclTreeKind::Class && as<ClassTree>(tag)->is_definition)));
  if (is_missing && !is_cut)
    noteSemicolon(spelling(tag->kind == DeclTreeKind::Class ? as<ClassTree>(tag)->key : Tok::Enum));
  if (is_missing || accept(Tok::Semi)) {
    if (s->is_friend && !tag && !checkEmptyDeclaration(*s, nullptr))
      return;
    if (s->is_friend && !s->type && declarationScope()->kind == Scope::Class)
      return void(complain(&tokens[base + s->extent.first], "a type specifier is required for all declarations"));
    if (const Tok key = s->type ? tokens[base + s->type->extent.first].kind : Tok::Eof;
        s->is_friend && !tag && !lists.empty() && key != Tok::Struct && key != Tok::Class && key != Tok::Union &&
        key != Tok::Enum && !(s->type && s->type->mask & HasError))
      return void(complain(&tokens[base + s->extent.first], "friend type templates must use an elaborated type"));
    if (!lang.isCXX() && !checkSpecifiersInC(*s, nullptr, first))
      return;
    if (const Scope::Kind in = declarationScope()->kind; list && in == Scope::Namespace && tag && lists.empty())
      complain(&tokens[base + tag->extent.first + 1], "misplaced attributes; expected attributes here");
    else if (list && (s->is_friend || in != Scope::Class || !lang.isCXX()))
      complain(list, "an attribute list cannot appear here");
    if (s->is_friend) {
      auto *f = declTree<FriendTree>(first, first, nullptr);
      if (tag && tag->kind == DeclTreeKind::Class && as<ClassTree>(tag)->tmpl)
        f->decl = as<ClassTree>(tag)->tmpl;
      else
        f->type = s->type;
      checkPacks(f->type, first, "friend declaration");
      finishDecl(f, out);
    } else if (!tag && !lists.empty() && !(s->type && s->type->mask & HasError)) {
      fail(&tokens[base + s->extent.first], "declaration does not declare anything");
    } else if (!tag) {
      checkEmptyDeclaration(*s, nullptr);
    }
    return;
  }
  const char *const alone_in_group = "structured binding declaration must be the only declaration in its group";
  if (const Token *bracket = s->type && lang.isCXX() ? bracketOfBindings(isAutoType(s->type)) : nullptr) {
    if (declarationScope()->kind == Scope::Class)
      return void(reject(bracket, s->is_friend ? "friends can only be classes or functions"
                                               : "structured binding declaration not permitted in this context"));
    if (!lists.empty())
      return void(reject(first, "structured binding declaration cannot be a template"));
    DeclTree *d = parseBindings(*s, first, attributes);
    if (d && at(Tok::Comma) && !is_condition)
      return finishDecl(d, out), void(reject(bracket, alone_in_group));
    if (d && (is_condition || expectSemicolon(Ending::Declaration)))
      finishDecl(d, out);
    return;
  }
  attributes.insert(attributes.end(), s->attributes.begin(), s->attributes.end());
  s->attributes = save(attributes);

  const ParserPlace outer = *this;
  auto leave = [&] { ParserPlace::operator=(outer); };
  const Scope &home = *declarationScope();
  const Scope::Kind place = home.kind;
  const Ending ending = place == Scope::Class ? Ending::Member : Ending::Declaration;
  bool has_more = false;
  // The first function whose declaration has auto: it is the only declarator.
  const Token *alone = nullptr;
  for (size_t num_declarators = 1;; ++num_declarators) {
    if (const Token *bracket = num_declarators > 1 && lang.isCXX() ? bracketOfBindings(false) : nullptr)
      return void(reject(bracket, alone_in_group));
    Declarator d;
    std::vector<TemplateList> own = lists;
    std::vector<TemplateParamTree *> params;
    // int : 3;
    if (at(Tok::Colon) && declarationScope()->kind == Scope::Class) {
      if ((s->storage != Storage::None && s->storage != Storage::Extern) || s->is_thread || !lists.empty())
        return void(reject(&tokens[base + s->extent.first], "declarator requires an identifier"));
      if (lang.isCXX() && s->type && s->type->quals && !s->is_constexpr)
        complain(t, "anonymous bit-field cannot have qualifiers");
      d.type = s->type, d.at = t;
    } else {
      // "auto" in the parameters makes a template, or adds to the parameters of one.
      auto has_auto_params = [&](auto &self, const Token *first) -> bool {
        for (const Token *p = first;
             !p->is(Tok::Semi) && !p->is(Tok::LBrace) && !p->is(Tok::Equal) && !p->is(Tok::Comma) && !p->is(Tok::Eof) &&
             !p->is(Tok::RParen) && !p->is(Tok::RBrace) && !p->is(Tok::Colon);
             p = after(p)) {
          // Nor does the symbol of "operator=(auto)" or "operator,(auto)".
          if (p->is(Tok::Operator) && !p[1].is(Tok::LParen)) {
            ++p;
            continue;
          }
          // The comma in A<T, U>::f(auto) ends no declarator.
          if (p->is(Tok::Less) && p != first && p[-1].is(Tok::Identifier))
            if (const Token *const behind = afterArgs(p))
              p = behind - 1;
          if (!p->is(Tok::LParen) || (p != first && (p[-1].is(Tok::Decltype) || p[-1].is(Tok::Noexcept))))
            continue;
          for (const Token *q = p + 1; !q->is(Tok::RParen) && !q->is(Tok::Eof); q = after(q))
            if (q->is(Tok::Auto))
              return true;
          // int (&f(auto))[3];
          if ((p == first || p[-1].is(Tok::Star) || p[-1].is(Tok::Amp) || p[-1].is(Tok::AmpAmp)) && self(self, p + 1))
            return true;
        }
        return false;
      };
      const bool has_auto = lang.isCXX() && !isLocalScope() && has_auto_params(has_auto_params, t);
      // The lists of a member that is defined outside of its class can all be those of classes.
      for (bool is_new = own.empty() || own.back().params.empty(), is_again = has_auto; is_again;) {
        is_again = false, params.clear();
        Trial trial(*this);
        if (is_new) {
          TemplateList list;
          list.scope = enter(Scope::TemplateParams);
          list.first = list.keyword = first;
          // template <> void A<int>::f(auto): one list deeper than each "template <>".
          for (size_t i = own.size(); i-- && own[i].params.empty();)
            ++depth;
          ++depth;
          own.push_back(list);
        } else {
          params.assign(own.back().params.begin(), own.back().params.end());
        }
        const size_t num_written = params.size();
        const Restore<decltype(invented)> autos(invented, &params);
        if (!parseDeclarator(s->type, d) || params.size() == num_written || !d.function) {
          own = lists;
          d = {};
        } else if (!is_new && d.has_scope && cls && cls->depth >= depth) {
          is_new = is_again = true;
          d = {};
        } else {
          own.back().params = save(params);
          trial.keep();
        }
      }
      if (!d.type && !parseDeclarator(s->type, d))
        return;
    }
    if (is_failed || !checkHasType(*s, d, first))
      return;
    if (at(Tok::Asm)) {
      next();
      if (!expect(Tok::LParen))
        return;
      d.asm_name = parseText(/*is_asm=*/true);
      if (is_failed || !expect(Tok::RParen))
        return;
      if (s->storage != Storage::Register)
        d.asm_name = asmName(d.asm_name);
    }
    parseAttributesBehind(d.attributes);
    if (at(Tok::Requires) && d.type && d.type->kind == TypeTreeKind::Function) {
      next();
      const Restore<ParserState> outer(*this);
      // As clang counts them, the parameters of a requirement here are inside of the function's list.
      scope = d.function->params_scope, function = d.function, ++num_param_lists;
      ExprTree *e = parseConstraint();
      if (!e)
        return;
      checkPacks(e, "requires clause");
      const_cast<FunctionTypeTree *>(d.type->function)->requires_clause = e;
    }
    if (!lang.isCXX() && d.function && d.type->kind == TypeTreeKind::Function && !d.type->function->has_prototype &&
        !d.function->params.empty() && place == Scope::Namespace && !at(Tok::Semi) && !at(Tok::Comma) &&
        !at(Tok::Equal) && !parseOldStyleParams(*d.function))
      return;
    if (d.function && d.type->kind == TypeTreeKind::Function && !trial_depth) {
      const bool is_body = at(Tok::LBrace) && place == Scope::Block;
      if (is_body || (place == Scope::Namespace && !isBehindFunction())) {
        const Token *end = t;
        while (!end->is(Tok::Semi) && !end->is(Tok::Eof) && (!end->is(Tok::RBrace) || end == t))
          end = after(end);
        fail(t,
             is_body ? "function definition is not allowed here" : "expected function body after function declarator");
        failed_at = nullptr, resume_at = is_body ? nullptr : end + end->is(Tok::Semi);
        return;
      }
    }
    // int A::n; in a function, unless A is a class of that.
    if (place == Scope::Block && d.has_scope && !trial_depth && !(scope->kind == Scope::Class && cls->function)) {
      const bool is_global = d.id->is_global && !d.id->scope();
      if (!complain(d.at, "definition or redeclaration of '" + wordsOf(*d.id) + "' " +
                              (is_global ? "cannot name the global scope" : "not allowed inside a function")))
        return;
      d.id = nullptr, d.name = nullptr, d.function = nullptr, d.type = invalidType(d.at), d.has_scope = false;
      leave();
    }
    // Without a value: a variable cannot have one of this type.
    if (!d.function && d.id && d.id->id && d.type && s->storage != Storage::Typedef && !is_condition &&
        namesFunctionType(*d.type)) {
      d.function = arena.create<FunctionTree>();
      auto *type = arena.create<FunctionTypeTree>();
      type->tree = d.function, type->named = d.type;
      TypeTree *own = typeTree(TypeTreeKind::Function, first ? first : d.at);
      own->function = type, own->mask = d.type->mask;
      d.function->scope = scope, d.function->params_scope = declarationScope();
      d.type = own;
    }
    d.has_own_list = !own.empty();
    if (d.id && d.id->isQualified() && place == Scope::Class && !s->is_friend && !(d.id->mask & (HasError | HasPack))) {
      const std::string name = "'" + wordsOf(*d.id) + "'";
      const bool is_own = d.id->scope() && classTreeOf(scopeOf(*d.id->scope())) == home.owner;
      return void(fail(d.at, is_own ? "extra qualification on member " + name
                                    : "non-friend class member " + name + " cannot have a qualified name"));
    }
    if (d.id && d.id->has_args && own.empty() && place == Scope::Class && !d.function && s->type && !s->is_friend &&
        !(d.id->mask & HasError)) {
      if (!complain(d.at, "member '" + std::string(d.name->name) + "' cannot have template arguments"))
        return;
    } else if (d.id && (d.id->scope() || d.id->has_args || own.size() > 1) && (s->type || !own.empty()) &&
               s->storage != Storage::Typedef && !trial_depth &&
               !matchLists(d, own, s->is_friend, first ? first : d.at)) {
      return;
    }
    if (d.id && !d.id->has_args && !d.function && d.has_own_list && own.back().params.empty() && !at(Tok::Less)) {
      if (!complain(own.back().keyword, "extraneous 'template<>' in declaration of variable " + quoted(d.name)))
        return;
      own.pop_back();
    }
    if (d.has_scope && !s->is_friend && !d.id->has_args && (own.empty() || !own.front().params.empty()) &&
        !checkEnclosed(*d.id, wordsOf(*d.id), home, d.at))
      return;
    if (d.type)
      checkStorage(*s, d, home);
    if (lang.isCXX() && d.type && !checkSpecifiers(*s, d, home, !own.empty() && !own.back().params.empty()))
      return;
    if (!lang.isCXX() && !checkSpecifiersInC(*s, &d, first))
      return;
    if (!lang.isCXX() && place == Scope::Class && d.function && d.type->kind == TypeTreeKind::Function)
      return void(fail(d.at, "field '" + std::string(d.name->name) + "' declared as a function"));
    if (d.id && s->is_friend && !checkMemberScope(*d.id, own, d.at))
      return;
    if (d.id)
      checkPacksInName(*d.id, s->is_friend,
                       own.empty() || own.back().params.empty() ? "explicit specialization"
                       : d.function                             ? nullptr
                                                                : "partial specialization");
    checkPacks(d.type, d.at,
               s->is_friend                                                          ? "friend declaration"
               : place == Scope::Class && !d.function && s->storage == Storage::None ? "data member type"
                                                                                     : "declaration type");
    DeclTree *result;
    if (s->storage == Storage::Typedef) {
      if (!d.type)
        return void(fail(d.at, missingType()));
      if (at(Tok::Colon) && place == Scope::Class)
        return void(
            fail(d.at, "typedef member '" + std::string(d.name ? d.name->name : "") + "' cannot be a bit-field"));
      if (!lists.empty())
        return void(fail(d.at, "a typedef cannot be a template"));
      if (d.id && (d.id->has_args || d.id->function_kind != FunctionKind::Plain) &&
          !note(d.at, "typedef name must be an identifier"))
        return;
      if (d.function && !checkNoDefaultArguments(*d.function))
        return;
      refuseAuto(d.type, "typedef");
      auto *a = declTree<TypedefTree>(first, d.at, d.name);
      a->type = d.type;
      attributes.assign(s->attributes.begin(), s->attributes.end());
      attributes.insert(attributes.end(), d.attributes.begin(), d.attributes.end());
      checkPlaces(attributes, AttributePlaces::OnTypedef);
      a->setAttributes(save(attributes), arena);
      checkAlignas(a->attributes(), nullptr);
      if (tag && !tag->name && d.type == s->type && first) {
        a->unnamed = tag;
        if (u.references)
          u.references->nameForLinkage(*tag, *d.name);
      }
      declare(SymbolKind::Typedef, d.name, a);
      a->extent = extent(first, d.at);
      result = a;
    } else if (d.function && d.type->kind == TypeTreeKind::Function &&
               !(d.id && d.id->function_kind == FunctionKind::Plain && !s->type)) {
      // int f(), g() {}
      if (num_declarators > 1 && (at(Tok::LBrace) || at(Tok::Try)))
        return void(expectSemicolon(ending));
      if (is_condition)
        return void(fail(d.at, "a function type is not allowed here"));
      result = declareFunction(*s, d, own, first);
      if (!result)
        return;
      const FunctionTree &f = *d.function;
      if (f.is_definition && !f.is_deleted && !f.is_defaulted) {
        leave();
        finishDecl(result, out);
        return;
      }
      if (list && s->is_friend && !f.is_definition)
        complain(list, "an attribute list cannot appear here");
    } else {
      if (!s->type && d.function && d.type && d.id) {
        // A constructor, or a deduction guide: A(T) -> A<T>;
        result = declareFunction(*s, d, own, first);
        if (!result)
          return;
        leave();
        finishDecl(result, out);
        if (const FunctionTree &f = *d.function; !f.is_definition || f.is_deleted || f.is_defaulted)
          expectSemicolon(ending);
        return;
      }
      // F operator+; can be a function, but only an instance may know the type.
      if (const FunctionKind kind = d.id ? d.id->function_kind : FunctionKind::Plain;
          kind != FunctionKind::Plain && !s->is_friend &&
          (!s->type || !d.type || d.type->kind != TypeTreeKind::Name || !d.type->name->isQualified())) {
        const std::string message = "'" + wordsOf(*d.id) + "' cannot be the name of a variable or data member";
        if (!own.empty())
          return void(reject(d.at, message));
        if (!note(d.at, message))
          return;
        d.id = nullptr, d.name = nullptr, d.type = invalidType(d.at), d.has_scope = false;
        leave();
      }
      if (!s->type && !(d.type && d.type->mask & HasError))
        return void(fail(d.at, missingType()));
      if (s->is_friend)
        return void(fail(d.at, "friends can only be classes or functions"));
      result = declareVariable(*s, d, own, first);
      if (!result)
        return;
      if (is_condition) {
        leave();
        finishDecl(result, out);
        return;
      }
    }
    leave();
    finishDecl(result, out);
    const bool is_auto = s->type && isAutoType(s->type) && d.function && d.type->kind == TypeTreeKind::Function;
    if (is_auto && !alone && (num_declarators > 1 || at(Tok::Comma)) &&
        !complain(alone = d.at, (d.type->function->has_trailing_result ? "declaration with trailing return type"
                                                                       : "function with deduced return type") +
                                    std::string(" must be the only declaration in its group")))
      return;
    if (d.function && (d.function->is_deleted || d.function->is_defaulted) && !alone &&
        (num_declarators > 1 || at(Tok::Comma)) &&
        !complain(alone = d.at, std::string(d.function->is_deleted ? "'= delete'" : "'= default'") +
                                    " is a function definition and must occur in a standalone declaration"))
      return;
    if (is_failed || !at(Tok::Comma))
      break;
    if (!lists.empty() && !std::exchange(has_more, true) &&
        !complain(t, (std::ranges::all_of(lists, [](const TemplateList &l) { return l.params.empty(); })
                          ? "an explicit template specialization"
                          : "a template declaration") +
                         std::string(" can only declare a single entity")))
      return;
    next();
    attributes.clear();
    parseAttributes(attributes, 0, /*takes_lists=*/false);
  }
  expectSemicolon(ending);
}

// Whether t can be behind the declarator of a function in a namespace.
bool Parser::isBehindFunction() {
  switch (t->kind) {
  case Tok::Semi:
  case Tok::Comma:
  case Tok::Equal:
  case Tok::LBrace:
  case Tok::Colon:
  case Tok::Try:
    return true;
  case Tok::Identifier:
    return t->ident == id_override || t->ident == id_final || startsDeclaration();
  default:
    return startsDeclaration();
  }
}

// struct or union { ... }; whose members the scope around it has as well.
void Parser::declareAnonymous(Specifiers &s, ClassTree &c, const Token *first, std::vector<DeclTree *> *out) {
  Scope *const place = declarationScope();
  const bool is_field = place->kind == Scope::Class;
  if (is_field && c.key == Tok::Union && s.storage != Storage::None)
    complain(storageOf(s), "anonymous union at class scope must not have a storage specifier"),
        s.storage = Storage::None;
  auto *v = arena.create<VariableTree>(is_field ? DeclTreeKind::Field : DeclTreeKind::Variable);
  v->extent = extent(first), v->base = base, v->depth = depth, v->is_templated = depth, v->scope = scope;
  v->setPack(pack, arena), v->visibility = visibility;
  v->specifiers = &s, v->type = s.type;
  declare(is_field ? SymbolKind::Field : SymbolKind::Variable, nullptr, v);
  std::vector<Symbol *> members;
  for (Symbol *inner : c.inner->table) {
    if (!inner || !(inner->kind == SymbolKind::Field || inner->through()))
      continue;
    members.push_back(inner);
  }
  std::sort(members.begin(), members.end(), [](const Symbol *a, const Symbol *b) { return a->order < b->order; });
  checkAnonymous(c);
  for (Symbol *&member : members) {
    Symbol *const inner = member;
    const Restore<Access> all(access, is_field ? access : Access::Public);
    member = declare(is_field ? SymbolKind::Using : SymbolKind::Variable, inner->name, nullptr, place);
    Symbol::Rare &rare = member->ownRare(arena);
    rare.target = inner, rare.through = &c, member->is_templated = depth;
    if (!is_field)
      member->tree = v;
    const Token *const at = &tokens[base + targetOf(inner)->tree->extent.at];
    if (member->prev && !trial_depth)
      checkRedeclared(*member, at);
    if (function && place == function->body_scope && function->params_scope->find(inner->name))
      complain(at, "member of anonymous union redeclares " + quoted(inner->name));
  }
  if (!is_field)
    v->anonymous_members = save(members);
  finishDecl(v, out);
}

bool Parser::checkHasType(const Specifiers &s, Declarator &d, const Token *first) {
  if (s.type || !d.type)
    return true;
  TypeTree *innermost = d.type;
  while (innermost->element)
    innermost = innermost->element;
  const bool is_function = d.type->kind == TypeTreeKind::Function;
  if (innermost->kind < TypeTreeKind::Pointer || innermost->kind > TypeTreeKind::Complex ||
      (is_function && innermost == d.type))
    return true;
  const FunctionKind kind = d.id ? d.id->function_kind : FunctionKind::Plain;
  // That the name is wrong for a variable says enough.
  const bool is_named_wrong = !is_function && (kind == FunctionKind::Conversion || kind == FunctionKind::Destructor);
  const NameTree *const outer = d.id ? d.id->scope() : nullptr;
  const Scope &home = *declarationScope();
  const Identifier *const name_of_class = outer ? outer->id : home.kind == Scope::Class ? home.owner->name : nullptr;
  if (is_function && (kind == FunctionKind::Plain ? d.name == name_of_class
                                                  : kind != FunctionKind::Operator && kind != FunctionKind::Literal))
    return true;
  if (!is_named_wrong && !note(d.at, missingType()))
    return false;
  innermost->element = invalidType(first ? first : d.at);
  for (TypeTree *type = d.type; type; type = type->element)
    type->mask |= HasError;
  return true;
}

const Token *Parser::bracketOfBindings(bool is_auto) const {
  const Token *p = t;
  while (p->is(Tok::Star) || p->is(Tok::Amp) || p->is(Tok::AmpAmp) || p->isQualifier())
    ++p;
  // [[ ]] belongs to the pointer or reference.
  if (!p->is(Tok::LBracket) || p[1].is(Tok::LBracket))
    return nullptr;
  const bool has_name =
      p[1].is(Tok::Identifier) && (p[2].is(Tok::Comma) || p[2].is(Tok::RBracket) || p[2].is(Tok::Alignas) ||
                                   p[2].is(Tok::Identifier) || p[2].is(Tok::LBracket));
  return is_auto || has_name || (p[1].is(Tok::RBracket) && (p[2].is(Tok::Equal) || p[2].is(Tok::LBrace))) ? p : nullptr;
}

DeclTree *Parser::parseBindings(Specifiers &s, const Token *first, std::vector<AttributeTree> &attributes) {
  auto *d = declTree<BindingTree>(first, t, nullptr);
  Declarator declarator;
  d->specifiers = &s, d->type = parsePointers(s.type, declarator);
  const Token *const bracket = t;
  const bool may_be_constant = lang.standard >= LangOptions::CXX26;
  for (const Token *p = &tokens[base + s.extent.first]; p < bracket; p = after(p))
    if (p->is(Tok::Extern) || p->is(Tok::Register) || p->is(Tok::Typedef) || p->is(Tok::Mutable) ||
        p->is(Tok::Consteval) || p->is(Tok::Inline) ||
        (!may_be_constant && (p->is(Tok::Constexpr) || p->is(Tok::Constinit))))
      if (!complain(p, "structured binding declaration cannot be declared '" + std::string(spelling(p->kind)) + "'"))
        return nullptr;
  if (s.storage == Storage::Extern || s.storage == Storage::Register)
    s.storage = Storage::None;
  const TypeTree *written = s.type;
  while (written->kind == TypeTreeKind::Qualified)
    written = written->element;
  if (written->kind == TypeTreeKind::Auto && written->name)
    complain(&tokens[base + written->name->extent.at],
             "structured binding declaration cannot be declared with constrained 'auto'");
  if (!expect(Tok::LBracket))
    return nullptr;
  std::vector<const Token *> words;
  const Token *pack = nullptr;
  std::vector<AttributeTree> ignored;
  // Behind an error whatever names them fails without a message.
  auto give_up = [&]() -> DeclTree * {
    for (const Token *word : words) {
      Symbol *const s = arena.create<Symbol>();
      s->kind = SymbolKind::Invalid, s->name = word->ident, s->order = ++u.num_orders;
      declarationScope()->add(*s, arena);
    }
    return nullptr;
  };
  while (!at(Tok::RBracket) || !words.empty()) {
    const Token *const dots = at(Tok::Ellipsis) ? t++ : nullptr;
    if (!at(Tok::Identifier))
      return expected("identifier"), give_up();
    if (dots && pack)
      return fail(t, "multiple packs in structured binding declaration"), give_up();
    pack = dots ? t : pack;
    words.push_back(t);
    next();
    if (!at(Tok::Attribute))
      parseAttributes(ignored, AttributePlaces::OnBinding);
    if (!accept(Tok::Comma))
      break;
  }
  checkAlignas(save(ignored), nullptr);
  if (!expect(Tok::RBracket))
    return give_up();
  if (pack && !depth)
    return fail(pack, "pack declaration outside of template"), give_up();
  attributes.insert(attributes.end(), s.attributes.begin(), s.attributes.end());
  parseAttributesBehind(attributes);
  d->setAttributes(save(attributes), arena);
  if (!is_failed && !at(Tok::Colon) && !at(Tok::Equal) && !at(Tok::LBrace) && !at(Tok::LParen)) {
    std::string list;
    for (const Token *word : words)
      list += (list.empty() ? "" : ", ") + std::string(word->ident->name);
    fail(t, "structured binding declaration '[" + list +
                "]' requires an initializer; expected '=' or braced initializer list");
  }
  // The names are not visible in the initializer.
  if (is_failed || (!at(Tok::Colon) && !parseInitializer(d->style, d->init)))
    return give_up();
  for (ExprTree *e : d->init)
    checkPacks(e, "initializer");
  std::vector<Symbol *> names;
  std::vector<uint32_t> places;
  for (const Token *word : words) {
    places.push_back(d->extent.at = rel(word));
    names.push_back(declare(SymbolKind::Variable, word->ident, d));
    names.back()->is_pack = word == pack;
  }
  d->names = save(names), d->places = save(places);
  d->extent = extent(first, bracket);
  return d;
}

DeclTree *Parser::declareVariable(Specifiers &s, Declarator &d, const std::vector<TemplateList> &lists,
                                  const Token *first) {
  const bool is_member = declarationScope()->kind == Scope::Class && !d.has_scope;
  const bool may_be_field = is_member && s.storage != Storage::Static && !s.is_friend;
  // An explicit specialization need not say that it is static.
  const bool is_field = may_be_field && lists.empty();
  const bool is_field_template = may_be_field && !lists.empty() && !lists.back().params.empty();
  if (is_field_template && !note(d.at, "non-static data member '" + std::string(d.name ? d.name->name : "") +
                                           "' cannot be declared as a template"))
    return nullptr;
  auto *v = arena.create<VariableTree>(is_field ? DeclTreeKind::Field : DeclTreeKind::Variable);
  v->extent = extent(first, d.at);
  v->name = d.name, v->base = base, v->depth = depth, v->is_templated = depth, v->scope = scope;
  v->setPack(pack, arena), v->visibility = visibility;
  v->specifiers = &s, v->type = d.type;
  if (!d.asm_name.empty())
    v->ownRare(arena).asm_name = d.asm_name;
  // That of a local variable only matters to asm statements, so it can not be one with a use of its own.
  if (s.storage == Storage::Register && isLocalScope() && (d.asm_name.ends_with("sp") || d.asm_name.ends_with("bp")))
    u.unsupported(tokens[d.at - tokens.begin()].loc, "variable in a register");
  if (is_member && at(Tok::Identifier))
    parseVirtSpecifiers(s, nullptr, false, false);
  refuseRequires(nullptr);
  std::vector<AttributeTree> attributes(s.attributes.begin(), s.attributes.end());
  attributes.insert(attributes.end(), d.attributes.begin(), d.attributes.end());
  if (is_member && depth && !attributes.empty()) {
    // In a template the instances would be the first to know. "F f;" can be a function.
    const TypeTree *type = d.type;
    while (type->kind == TypeTreeKind::Qualified)
      type = type->element;
    if (type->mask || type->kind < TypeTreeKind::Name || type->element)
      checkPlaces(attributes, AttributePlaces::OnFnPtr | (!is_field        ? AttributePlaces::OnGlobal
                                                          : at(Tok::Colon) ? AttributePlaces::OnBitField
                                                                           : AttributePlaces::OnField));
  }
  v->setAttributes(save(attributes), arena);
  if (s.storage == Storage::Register)
    checkAlignas(v->attributes(), "a variable with 'register' storage class");
  if (d.id && (d.id->isQualified() || d.id->has_args))
    v->ownRare(arena).qualified = d.id;
  DeclTree *outer = v;
  // Of a template: a variable template, a static member of a class template, or a specialization of one of them.
  const unsigned class_depth = d.has_scope && cls ? cls->depth : 0;
  const bool is_template =
      !lists.empty() && (!d.has_scope || !cls || depth > class_depth || !lists.back().params.size());
  if (is_template) {
    const Token *const start = lists.back().first;
    checkTemplatePlace(lists.back());
    TemplateTree *tt = wrap(v, lists.back(), lists.back().params.empty() ? depth : depth - 1, start);
    tt->is_specialization = (d.id && d.id->has_args) || lists.back().params.empty();
    tt->args = d.id ? d.id->args() : ShortSpan<const ArgTree>();
    tt->is_member_specialization = isMemberSpecialization(lists, d.id);
    tt->is_templated &= !tt->is_member_specialization;
    outer = tt;
    if (tt->is_specialization || tt->is_member_specialization) {
      tt->primary = targetOf(d.id->symbol);
      const DeclTree *const of = tt->primary ? patternOf(*tt->primary) : nullptr;
      if (!tt->primary || (of && of->kind != DeclTreeKind::Variable && of->kind != DeclTreeKind::Field))
        return reject(d.at, std::string("no variable template matches ") + (tt->params.empty() ? "" : "partial ") +
                                "specialization"),
               nullptr;
      tt->symbol = v->symbol = tt->primary;
      if (!checkPlace(*tt->primary, lists.front(), d.id,
                      tt->params.empty() ? "variable template" : "variable template partial", d.at))
        return nullptr;
      if (!tt->params.empty() && !tt->is_member_specialization)
        addPartial(*tt, d.at);
    }
  }
  Symbol *existing = nullptr;
  if (d.has_scope) {
    existing = targetOf(d.id->symbol);
    // One of a base class is none of this class.
    const Scope *const of = scope->real() ? scope->real() : scope;
    const bool is_of_base = existing && lists.empty() && of->kind == Scope::Class && existing->scope != of &&
                            existing->scope && existing->scope->kind == Scope::Class;
    if (!existing || is_of_base)
      return failInScope(*d.id, "no member named '" + std::string(d.name->name) + "'");
  } else if (d.name && !is_member && !isLocalScope()) {
    existing = visible(declarationScope()->find(d.name), Want::Any);
    // [namespace.udecl]: "using N::v;" can stand in N itself, and what follows it redeclares the same variable.
    if (existing && existing->kind == SymbolKind::Using && targetOf(existing)->scope == declarationScope())
      existing = targetOf(existing);
    const DeclTree *const pattern = existing ? patternOf(*existing) : nullptr;
    if (existing && (existing->kind != (outer == v ? SymbolKind::Variable : SymbolKind::Template) || !pattern ||
                     pattern->kind != DeclTreeKind::Variable)) {
      if ((outer != v || existing->kind == SymbolKind::Template) && existing->kind != SymbolKind::Using && !trial_depth)
        return reject(d.at, "redefinition of '" + std::string(d.name->name) + "' as different kind of symbol"), nullptr;
      existing = nullptr;
    }
  }
  if (outer->kind == DeclTreeKind::Template && !as<TemplateTree>(outer)->is_specialization) {
    const bool is_again = existing && existing->kind == SymbolKind::Template;
    if (is_again && !checkAgain(*existing, *as<TemplateTree>(outer)))
      return nullptr;
    checkParams(as<TemplateTree>(outer)->params, is_again ? as<TemplateTree>(existing->tree) : nullptr,
                class_depth ? ParamsOf::Member : ParamsOf::Other);
  }
  if (auto *tt = outer->kind == DeclTreeKind::Template ? as<TemplateTree>(outer) : nullptr;
      tt && (tt->is_specialization || tt->is_member_specialization)) {
  } else if (existing && d.has_scope && !trial_depth && declaresVariable(*existing) &&
             (outer != v) != (existing->kind == SymbolKind::Template)) {
    return reject(d.at, "redefinition of " + quoted(d.name) + " as different kind of symbol"), nullptr;
  } else if (existing) {
    outer->symbol = v->symbol = existing;
    DeclTree *const old = existing->tree;
    if (const DeclTree *of = patternOf(*existing); !of || of->kind != DeclTreeKind::Variable)
      return fail(d.at, "redefinition of '" + std::string(d.name->name) + "' as different kind of symbol");
    auto *const old_variable =
        old->kind == DeclTreeKind::Template ? as<VariableTree>(as<TemplateTree>(old)->pattern) : as<VariableTree>(old);
    v->access = old->access;
    const bool is_defined = old_variable->definition || old_variable->style != InitStyle::None ||
                            old_variable->specifiers->storage != Storage::Extern;
    if (outer != v && old->kind == DeclTreeKind::Template && !d.has_scope && !trial_depth && is_defined &&
        (s.storage != Storage::Extern || at(Tok::Equal)))
      return reject(d.at, "redefinition of " + quoted(d.name)), nullptr;
    // [class.static.data]/3: a member that is defined in its class can only be declared again if it is constexpr.
    if (d.has_scope && scope->kind == Scope::Class && !trial_depth && !old_variable->specifiers->is_constexpr &&
        (old_variable->specifiers->is_inline || (old_variable->definition && v->is_templated)))
      return reject(d.at, "redefinition of " + quoted(d.name)), nullptr;
    if (d.has_scope && scope->kind == Scope::Class && old_variable->style != InitStyle::None &&
        (at(Tok::Equal) || at(Tok::LBrace) || at(Tok::LParen)) &&
        !complain(d.at, "static data member '" + std::string(d.name->name) + "' already has an initializer"))
      return nullptr;
    if (!trial_depth) {
      VariableTree *last = old_variable;
      while (last->next_declaration())
        last = last->next_declaration();
      if (last != v)
        last->ownRare(arena).next_declaration = v;
      if (old->kind == DeclTreeKind::Template && outer->kind == DeclTreeKind::Template)
        chain(*as<TemplateTree>(old), *as<TemplateTree>(outer));
      if (d.has_scope || s.storage != Storage::Extern || at(Tok::Equal)) {
        old_variable->definition = v;
        if (old->kind == DeclTreeKind::Template)
          as<TemplateTree>(old)->definition = as<TemplateTree>(outer->kind == DeclTreeKind::Template ? outer : old);
      }
    }
  } else {
    if (is_member && !is_field && at(Tok::Colon))
      return fail(d.at, "static member '" + std::string(d.name ? d.name->name : "") + "' cannot be a bit-field");
    if (is_member && !is_field && d.name) {
      const ClassTree *unnamed = nullptr;
      for (const Scope *s = cls->inner; s && !unnamed; s = s->parent)
        if (s->kind == Scope::Class && !s->owner->name)
          unnamed = as<ClassTree>(s->owner);
        else if (s->kind != Scope::Class && s->kind != Scope::TemplateParams)
          break;
      if ((unnamed || (cls->function && lists.empty())) &&
          !complain(d.at, "static data member '" + std::string(d.name->name) + "' not allowed in " +
                              (unnamed ? std::string("anonymous ") + spelling(unnamed->key)
                                       : std::string("local ") + spelling(cls->key) + " '" +
                                             std::string(cls->name->name) + "'")))
        return nullptr;
    }
    // In front of the declaration: "int x : sizeof x" names another x. "int x : 3 = 1": the constant is no assignment.
    if (is_field && accept(Tok::Colon)) {
      if (!(v->bit_width = parseConstant()))
        return nullptr;
      checkPacks(v->bit_width, "bit-field size");
      const size_t num_before = attributes.size();
      refuseLists();
      parseAttributesBehind(attributes);
      if (attributes.size() != num_before)
        v->setAttributes(save(attributes), arena);
      checkAlignas(v->attributes(), "a bit-field");
      if (!d.name && lang.isCXX() && (at(Tok::Equal) || at(Tok::LBrace)) &&
          !complain(t, "anonymous bit-field cannot have a default member initializer"))
        return nullptr;
    }
    if (lang.isCXX() && u.options.hosted && d.name && d.name->name == "main" && scope == &u.global &&
        !complain(d.at, "main cannot be declared as a variable in the global scope"))
      return nullptr;
    Symbol *const symbol = declare(outer != v ? SymbolKind::Template
                                   : is_field ? SymbolKind::Field
                                              : SymbolKind::Variable,
                                   d.name, outer);
    v->symbol = symbol, v->access = access;
    symbol->is_broken = is_field_template;
    if (s.storage == Storage::Extern && isLocalScope())
      checkLocalExtern(*symbol, d.at);
  }
  const bool is_init = lang.isCXX() ? at(Tok::Equal) || atBracedList() || at(Tok::LParen) : at(Tok::Equal) && !is_field;
  if (is_init && is_field && lang.isCXX() && v->type->kind == TypeTreeKind::Array && !v->type->value &&
      !complain(d.at, "array bound cannot be deduced from a default member initializer"))
    return nullptr;
  if (is_init && is_member && delayed && !trial_depth && is_field) {
    v->style = at(Tok::Equal) ? peek().is(Tok::LBrace) ? InitStyle::CopyList : InitStyle::Copy : InitStyle::List;
    delayed->push({Delayed::Field, t, *this, v});
    // Finding the end reads template arguments, where a lambda can have a capture-default, too.
    const Restore<bool> own_object(has_object, true);
    // Up to the comma or semicolon behind it.
    const bool is_list = at(Tok::LBrace);
    if (is_list)
      t = after(t);
    while (!is_list && !is_failed && !at(Tok::Semi) && !at(Tok::Comma) && !at(Tok::Eof))
      skipDelayed();
  } else if (is_init) {
    if (!parseInitializer(*v))
      return nullptr;
  } else if (lang.isCXX() && s.is_constexpr && s.storage == Storage::Extern && !is_member && !d.has_scope &&
             !complain(d.at, "constexpr variable declaration must be a definition")) {
    return nullptr;
  }
  v->extent = extent(first, d.at);
  outer->extent = outer == v ? v->extent : extent(lists.back().first, d.at);
  return is_failed ? nullptr : outer;
}

// Puts a function or a template of one, `outer`, in its scope, or finds the declaration that it repeats.
void Parser::chain(TemplateTree &first, TemplateTree &later) {
  if (trial_depth)
    return;
  later.previous = first.last ? first.last : &first;
  first.last = &later;
}

// The namespace, `s` or an inline one in it, that has declared the function already.
Scope *Parser::inlineScopeOf(Scope &s, DeclTree &function) {
  if (u.decls.previous(s, function))
    return &s;
  for (const Nominated &n : s.nominated())
    if (!n.order && n.scope->is_inline)
      if (Scope *found = inlineScopeOf(*n.scope, function); u.decls.previous(*found, function))
        return found;
  return &s;
}

void Parser::addCDefinition(const FunctionTree &f, Symbol &s) {
  if (f.is_definition && f.specifiers->is_extern_c && !f.is_overloadable && !trial_depth)
    u.c_definitions.emplace(f.name, &s);
}

void Parser::addFunction(FunctionTree &f, DeclTree &outer, Scope *in, SymbolKind kind) {
  auto has = [&](std::string_view name) {
    auto is_in = [&](const AttributeTrees &list) {
      return std::ranges::any_of(
          list, [&](const AttributeTree &a) { return a.name && plainAttribute(a.name->name) == name; });
    };
    return is_in(f.attributes()) || is_in(f.specifiers->attributes) || is_in(f.type->attributes());
  };
  f.is_overloadable = has("overloadable");
  // Callers in other files would pass the sizes elsewhere.
  if (f.type->function->num_sizes && !f.is_static && !has("always_inline"))
    u.unsupported(tokens[f.base + f.extent.at].loc, "pass_object_size of a function for other files");
  Symbol *s = u.decls.previous(*in, outer);
  if (kind == SymbolKind::Template)
    checkParams(as<TemplateTree>(&outer)->params, s ? as<TemplateTree>(s->tree) : nullptr,
                f.specifiers->is_friend && !f.is_definition                     ? ParamsOf::Friend
                : f.qualified() && in->kind == Scope::Class && in->owner->depth ? ParamsOf::Member
                                                                                : ParamsOf::Function);
  if (s) {
    auto *const old = as<FunctionTree>(kind == SymbolKind::Template ? as<TemplateTree>(s->tree)->pattern : s->tree);
    outer.symbol = f.symbol = s;
    f.access = old->access;
    // Each instance of a class template declares its friends.
    if (trial_depth || (f.specifiers->is_friend && outer.is_templated) ||
        (f.is_deleted && !note(&tokens[f.base + f.extent.at], "deleted definition must be first declaration")))
      return;
    const auto has_target = [](const FunctionTree &f) {
      return std::ranges::any_of(f.attributes(),
                                 [](const AttributeTree &a) { return a.name && a.name->name == "target"; });
    };
    if (f.is_definition && old->definition && has_target(f)) {
      u.unsupported(tokens[f.base + f.extent.at].loc, "several versions of a function");
      return;
    }
    if (f.is_definition && old->definition && lang.isCXX() &&
        !note(&tokens[f.base + f.extent.at], "redefinition of '" + std::string(f.name->name) + "'"))
      return;
    FunctionTree *last = old;
    while (last->next_declaration())
      last = last->next_declaration();
    last->ownRare(arena).next_declaration = &f;
    if (f.is_definition)
      old->definition = &f;
    if (kind == SymbolKind::Template) {
      auto &first = *as<TemplateTree>(s->tree), &later = *as<TemplateTree>(&outer);
      chain(first, later);
      if (f.is_definition)
        first.definition = &later;
    }
    s->is_hidden &= f.specifiers->is_friend;
    addCDefinition(f, *s);
    return;
  }
  s = declare(kind, f.name, &outer, in);
  f.symbol = s;
  f.access = access;
  if (f.is_definition)
    f.definition = &f;
  if (kind == SymbolKind::Template)
    as<TemplateTree>(&outer)->definition = f.is_definition ? as<TemplateTree>(&outer) : nullptr;
  addCDefinition(f, *s);
}

DeclTree *Parser::declareFunction(Specifiers &s, Declarator &d, const std::vector<TemplateList> &lists,
                                  const Token *first) {
  FunctionTree &f = *d.function;
  f.extent = extent(first, d.at);
  f.specifiers = &s, f.type = d.type, f.name = d.name;
  if (!d.asm_name.empty())
    f.ownRare(arena).asm_name = d.asm_name;
  f.function_kind = d.id->function_kind, f.op = d.id->op, f.is_array_operator = d.id->is_array_operator;
  f.depth = depth, f.is_templated = depth, f.base = base, f.setPack(pack, arena), f.visibility = visibility;
  f.owner = cls;
  Scope *const place = declarationScope();
  const bool is_member = place->kind == Scope::Class && !s.is_friend;
  f.is_static = s.storage == Storage::Static;
  if (f.function_kind == FunctionKind::Conversion)
    f.ownRare(arena).converted = d.id->type();
  auto refuse_missing = [&] {
    if (!note(d.at, missingType()))
      return false;
    d.type->element = invalidType(first), d.type->mask |= HasError;
    return true;
  };
  const bool has_type = s.type || d.type->mask & HasError;
  if (!has_type && (f.function_kind == FunctionKind::Operator || f.function_kind == FunctionKind::Literal) &&
      !refuse_missing())
    return nullptr;
  // *A();
  const TypeTree *innermost = has_type ? nullptr : d.type->element;
  while (innermost && innermost->element)
    innermost = innermost->element;
  if (innermost && innermost->kind >= TypeTreeKind::Pointer && innermost->kind <= TypeTreeKind::Complex) {
    if (!note(first, f.function_kind == FunctionKind::Conversion
                         ? "cannot specify any part of a return type in the declaration of a conversion function; put "
                           "the complete type after 'operator'"
                     : f.function_kind == FunctionKind::Destructor ? "invalid destructor declaration"
                                                                   : "invalid constructor declaration"))
      return nullptr;
    d.type->element = nullptr;
  }
  // A name without a type: the constructor, or a guide.
  if (!has_type && f.function_kind == FunctionKind::Plain) {
    if (is_member && place->owner->name == d.name) {
      f.function_kind = FunctionKind::Constructor;
      f.name = id_ctor;
    } else if (s.is_friend && place->kind == Scope::Class && !d.has_scope && place->owner->name == d.name) {
      f.function_kind = FunctionKind::Constructor;
    } else {
      const Symbol *of = targetOf(lookup(d.name, Want::Type));
      f.is_guide = trial_depth || d.type->element || (of && of->kind == SymbolKind::Template);
      if (!f.is_guide && !refuse_missing())
        return nullptr;
    }
  }
  if (d.id->isQualified() || d.id->has_args)
    f.ownRare(arena).qualified = d.id;
  if (!checkFunction(f, d))
    return nullptr;
  // C++11: constexpr makes a member const.
  if (s.is_constexpr && lang.standard == LangOptions::CXX11 && d.type->kind == TypeTreeKind::Function &&
      f.function_kind != FunctionKind::Constructor && !f.isStaticMember()) {
    const Symbol *const known =
        d.has_scope && cls && cls->inner && scope->kind != Scope::Namespace ? cls->inner->find(f.name) : nullptr;
    const DeclTree *tree = known ? known->tree : nullptr;
    if (tree && tree->kind == DeclTreeKind::Template)
      tree = as<TemplateTree>(tree)->pattern;
    if ((is_member && !d.has_scope) ||
        (tree && tree->kind == DeclTreeKind::Function && !as<FunctionTree>(tree)->isStaticMember())) {
      auto *const type = arena.create<FunctionTypeTree>(*d.type->function);
      type->quals |= QualType::Const, d.type->function = type;
    }
  }
  std::vector<AttributeTree> attributes(s.attributes.begin(), s.attributes.end());
  attributes.insert(attributes.end(), d.attributes.begin(), d.attributes.end());
  if (at(Tok::Identifier))
    parseVirtSpecifiers(s, &f, d.has_scope, !lists.empty());
  refuseLists();
  if (at(Tok::Attribute))
    parseAttributes(attributes, 0, /*takes_lists=*/false);
  if (!d.has_scope)
    checkPlaces(attributes, is_member && !f.is_static && !(f.type->function->quals & QualType::Const)
                                ? AttributePlaces::OnMethod
                                : AttributePlaces::OnFn);
  saveAttributes(f, attributes);
  checkAlignas(f.attributes(), nullptr);
  if (at(Tok::Equal) && !lang.isCXX())
    return fail(d.at, "illegal initializer (only variables can be initialized)");
  if (at(Tok::Equal)) {
    if (peek().is(Tok::Default)) {
      const bool is_special =
          f.function_kind == FunctionKind::Constructor || f.function_kind == FunctionKind::Destructor ||
          (f.function_kind == FunctionKind::Operator &&
           (f.op == Tok::Equal || f.op == Tok::EqualEqual || f.op == Tok::ExclaimEqual || f.op == Tok::Less ||
            f.op == Tok::LessEqual || f.op == Tok::Greater || f.op == Tok::GreaterEqual || f.op == Tok::Spaceship));
      // A template is no copy constructor or assignment.
      const bool is_relational =
          f.op == Tok::Less || f.op == Tok::LessEqual || f.op == Tok::Greater || f.op == Tok::GreaterEqual;
      if (!is_special || (is_relational && !u.since(LangOptions::CXX20)) ||
          (is_member && depth > cls->depth && (f.op == Tok::Eof || f.op == Tok::Equal)))
        return fail(&peek(), "only special member functions and comparisons may be defaulted");
      if (f.function_kind == FunctionKind::Operator && f.op != Tok::Equal && !lists.empty() &&
          !lists.back().params.empty() && (!d.has_scope || !cls || depth > cls->depth) &&
          !(is_member && depth == cls->depth))
        return fail(d.at, "comparison operator template cannot be defaulted");
      f.is_defaulted = f.is_definition = true;
      f.order = u.num_orders;
      next(), next();
    } else if (peek().is(Tok::Delete)) {
      f.is_deleted = f.is_definition = true;
      next(), next();
      if (accept(Tok::LParen)) {
        parseText();
        if (is_failed || !expect(Tok::RParen))
          return nullptr;
      }
    } else if (peek().is(Tok::Number) && textOf(peek()) == "0") {
      f.is_pure = true;
      const bool is_own_template = !lists.empty() && !lists.back().params.empty() && (!cls || depth > cls->depth);
      if ((!is_member || d.has_scope || is_own_template) &&
          !complain(d.at, "illegal initializer (only variables can be initialized)"))
        return nullptr;
      next(), next();
    } else if (peek().is(Tok::Semi) || (peek().kind > Tok::LBrace && peek().kind <= Tok::RBrace)) {
      return fail(&peek(), "expected expression");
    } else {
      return fail(d.at, is_member ? "initializer on function does not look like a pure-specifier"
                                  : "illegal initializer (only variables can be initialized)");
    }
  }
  if (at(Tok::LBrace) && f.type->function->named)
    return fail(d.at, is_member ? "initializer on function does not look like a pure-specifier"
                                : "illegal initializer (only variables can be initialized)");
  const bool has_body = at(Tok::LBrace) || (at(Tok::Colon) && !is_failed) || at(Tok::Try);
  f.is_definition |= has_body;

  DeclTree *outer = &f;
  const unsigned class_depth = d.has_scope && cls ? cls->depth : 0;
  const bool is_template =
      !lists.empty() && (lists.back().params.empty() || !d.has_scope || !cls || depth > class_depth);
  TemplateTree *tt = nullptr;
  if (is_template) {
    if (f.function_kind == FunctionKind::Destructor && !lists.back().params.empty())
      return reject(d.at, "destructor cannot be declared as a template"), nullptr;
    if (f.function_kind == FunctionKind::Conversion && !lists.back().params.empty()) {
      auto strip = [](const TypeTree *t) {
        while (t && t->kind == TypeTreeKind::Qualified)
          t = t->element;
        return t;
      };
      const TypeTree *t = strip(d.id->type());
      if (t && (t->kind == TypeTreeKind::LValueReference || t->kind == TypeTreeKind::RValueReference))
        t = strip(t->element);
      if (t && t->kind == TypeTreeKind::Pointer)
        t = strip(t->element);
      if (t && t->kind == TypeTreeKind::Auto)
        refuseAuto(t, "declaration of conversion function template");
    }
    checkTemplatePlace(lists.back(), s.is_friend);
    tt = wrap(&f, lists.back(), lists.back().params.empty() ? depth : depth - 1, lists.back().first);
    tt->is_specialization = lists.back().params.empty();
    tt->is_member = tt->is_specialization && !d.has_own_list;
    tt->is_member_specialization = isMemberSpecialization(lists, d.id);
    tt->is_templated &= !tt->is_member_specialization;
    tt->args = d.id->args();
    outer = tt;
    if (d.id->has_args && !tt->is_specialization && f.function_kind == FunctionKind::Plain && !trial_depth)
      return reject(d.at, "function template partial specialization is not allowed"), nullptr;
  }
  if (lang.isCXX() && isLocalScope() &&
      std::ranges::any_of(f.params, [](const ParamTree *p) { return autoIn(p->type); }))
    complain(d.at, "templates can only be declared in namespace or class scope");
  if (f.type->function->requires_clause)
    checkRequires(f, d, tt, is_member || d.has_scope, first);
  if (tt && s.is_friend)
    checkFriendTemplate(f, d, *tt);
  const SymbolKind kind = tt ? SymbolKind::Template : SymbolKind::Function;
  if (f.is_guide) {
    Symbol *of = targetOf(lookup(d.name, Want::Type));
    if (!of || of->kind != SymbolKind::Template)
      return fail(d.at, "deduction guide for something that is no class template");
    outer->symbol = f.symbol = of;
    if (!trial_depth) {
      if (!checkGuide(f, d))
        return nullptr;
      if (!tt) {
        tt = wrap(&f, {{}, scope, nullptr, first}, depth, first);
        tt->symbol = of;
      }
      as<TemplateTree>(of->tree)->guides.push_back(tt, arena);
    }
    outer = tt ? static_cast<DeclTree *>(tt) : &f;
  } else if (tt && (tt->is_specialization || tt->is_member_specialization)) {
    // template<> void f<int>(int);
    Symbol *of = d.id->symbol;
    if (!of && !d.has_scope) {
      of = lookup(f.name, Want::Any);
      // Only a friend declaration has named it.
      if (!of)
        of = namespaceAround(scope)->find(f.name);
    } else if (!of) {
      // Constructors and the like.
      if (ClassTree *c = cls; c && c->inner)
        of = c->inner->find(f.name);
    }
    // Without a template of the name: template <> void A::f() {}
    const Symbol *o = d.has_own_list && tt->is_specialization && !trial_depth ? of : nullptr;
    const bool is_plain = o;
    while (o && o->kind == SymbolKind::Function)
      o = o->prev;
    of = is_plain && !o ? nullptr : of;
    // using N::f; is no declaration of f here.
    const Symbol *own = of && of->kind == SymbolKind::Using && of->scope->kind == Scope::Namespace ? of : nullptr;
    const bool is_import = own;
    while (own && (own->is_hidden || own->kind == SymbolKind::Using))
      own = own->prev;
    if (!of || (is_import && !own))
      return failFor(*d.id, "no function template matches function template specialization '" + wordsOf(*d.id) + "'");
    if (tt->is_specialization && !checkPlace(*of, lists.front(), d.id, "function template", d.at))
      return nullptr;
    tt->primary = of;
    tt->symbol = f.symbol = of;
    f.definition = f.is_definition ? &f : nullptr;
    tt->definition = f.is_definition ? tt : nullptr;
    // The declaration of a specialization that a later one defines: Templates finds it by its type.
  } else if (d.has_scope) {
    Scope *in = nullptr;
    if (cls && scope->kind != Scope::Namespace)
      in = cls->inner;
    else if (scope->real())
      in = scope->real();
    else
      in = &u.global;
    auto no_match = [&] {
      return failInScope(*d.id, std::string("out-of-line ") + (f.is_definition ? "definition" : "declaration") +
                                    " of '" + wordsOf(*d.id) + "' does not match any declaration");
    };
    if (s.is_friend) {
      if (!checkFriend(f, d, has_body, /*is_known=*/true))
        return nullptr;
      // friend void A::f(int); names what is there. Declarations finds which one a template names, if A is known.
      outer->symbol = f.symbol = in && (!tt || d.id->mask & ~UsesFrame) ? in->find(f.name) : nullptr;
    } else {
      const uint32_t before = u.num_orders;
      if (in && in->kind == Scope::Namespace)
        in = inlineScopeOf(*in, *outer);
      if (!in || !in->find(f.name))
        return no_match();
      addFunction(f, *outer, in, kind);
      if (u.num_orders != before && !trial_depth)
        return no_match();
    }
  } else if (s.is_friend) {
    bool is_known = true;
    Scope *in = namespaceAround(scope);
    if (in->real())
      in = in->real();
    // In a local class it is one of the block around, if that has it.
    if (d.id->has_args) {
      outer->symbol = f.symbol = targetOf(d.id->symbol);
    } else {
      const uint32_t before = u.num_orders;
      const Restore<Access> all(access, Access::Public);
      addFunction(f, *outer, in, kind);
      is_known = u.num_orders == before;
      if (!is_known)
        f.symbol->is_hidden = true;
    }
    if (!checkFriend(f, d, has_body, is_known))
      return nullptr;
  } else if (is_member) {
    Symbol *symbol = declare(kind, f.name, outer, place);
    f.symbol = symbol, f.access = access;
    if (f.is_definition) {
      f.definition = &f;
      if (tt)
        tt->definition = tt;
    }
  } else if (isLocalScope()) {
    Symbol *symbol = declare(kind, f.name, outer, place);
    f.symbol = symbol;
    checkLocalExtern(*symbol, d.at);
  } else {
    addFunction(f, *outer, place, kind);
  }

  const bool has_default =
      std::ranges::any_of(f.params, [](const ParamTree *p) { return p->style != InitStyle::None; });
  if (tt && tt->is_specialization && has_default &&
      !complain(d.at, "default argument not permitted on an explicit specialization of function '" +
                          std::string(d.name->name) + "'"))
    return nullptr;
  if (tt && !tt->is_specialization && !d.has_scope && f.function_kind == FunctionKind::Operator &&
      (f.op == Tok::New || f.op == Tok::Delete) && f.params.size() < 2 && (f.params.empty() || !f.params[0]->is_pack) &&
      !complain(d.at, "'" + std::string(f.name->name) + "' template must have at least two parameters"))
    return nullptr;
  if (tt && !tt->is_specialization && has_default && d.has_scope &&
      !complain(d.at, "default arguments cannot be added to a function template that has already been declared"))
    return nullptr;
  if (!tt && d.has_scope && has_default && f.is_templated && !s.is_friend &&
      !complain(d.at, "default arguments cannot be added to an out-of-line definition of a member of a class template"))
    return nullptr;
  if (!f.is_guide && !s.is_friend && has_default && !checkDefaultArguments(f))
    return nullptr;
  if (cls && (is_member || d.has_scope) && !s.is_friend)
    checkStatic(f);
  if (has_body) {
    if (f.is_templated && !function && !trial_depth)
      u.patterns.push(&f);
    if (delayed && !trial_depth) {
      delayed->push({Delayed::Body, t, {f.params_scope, &f, cls, depth}, nullptr, nullptr, &f});
      f.body_token = rel(t);
      if (!skipBody())
        return nullptr;
    } else if (!waitWithBody(f)) {
      parseFunctionBody(f);
      if (is_failed)
        return nullptr;
    }
  }
  f.extent = extent(first, d.at);
  if (outer != &f)
    outer->extent = f.extent;
  if (s.is_friend) {
    auto *friend_tree = declTree<FriendTree>(first, d.at, nullptr);
    friend_tree->decl = outer;
    if (f.is_definition && place->kind == Scope::Class)
      as<ClassTree>(place->owner)->defines_friends = true;
    return friend_tree;
  }
  return outer;
}

//===----------------------------------------------------------------------===//
// Classes
//===----------------------------------------------------------------------===//

// C: whether "struct", "union" or "enum" can name it.
static bool isTagOf(const Symbol &s, Tok key) {
  if (s.kind != SymbolKind::Class)
    return (s.kind == SymbolKind::Enum) == (key == Tok::Enum);
  return key != Tok::Enum && (as<ClassTree>(s.tree)->key == Tok::Union) == (key == Tok::Union);
}

// `at`: the name, or the key without one.
bool Parser::checkMayDefine(const Identifier *name, const char *place, const Token *at) {
  if (!place || !lang.isCXX())
    return true;
  std::string message = (name ? quoted(name) : "'(unnamed)'") + " cannot be defined in " + place;
  if (trial_depth) {
    complain(at, std::move(message));
    return true;
  }
  return complain(at, std::move(message));
}

// Whether N<int> cannot be a specialization, as `s` is something else.
static bool isNoTemplate(const Symbol &s) {
  switch (s.kind) {
  case SymbolKind::Class:
    return !s.is_injected;
  case SymbolKind::Enum:
  case SymbolKind::Enumerator:
  case SymbolKind::Field:
  case SymbolKind::Function:
  case SymbolKind::Namespace:
  case SymbolKind::Typedef:
  case SymbolKind::Variable:
    return true;
  default:
    return false;
  }
}

// What `name` in struct N<int> names if that is a template, but not of classes. Null otherwise.
const char *Parser::otherTemplate(const Identifier *name) {
  const Symbol *const s = targetOf(lookup(name, Want::Any));
  if (!s || (s->kind == SymbolKind::Function ? !u.since(LangOptions::CXX20) : s->kind != SymbolKind::Template))
    return nullptr;
  const char *const kind = declaresFunction(*s)   ? "function template"
                           : declaresVariable(*s) ? "variable template"
                           : !patternOf(*s)       ? "concept"
                                                  : nullptr;
  return kind && !lookup(name, Want::Type) ? kind : nullptr;
}

TypeTree *Parser::parseClass(Specifiers &s, bool is_type_only, const char *place_of) {
  const Token *const first = t;
  const Tok key = t->kind;
  next();
  std::vector<AttributeTree> attributes;
  parseAttributes(attributes, AttributePlaces::OnClass);
  // "class _Nullable unique_ptr" says what the objects of the class can be.
  while (at(Tok::Nullability) && t->ident->name == "_Nullable") {
    next();
    parseAttributes(attributes, AttributePlaces::OnClass);
  }
  if (is_failed)
    return nullptr;
  std::vector<TemplateList> lists;
  if (pending_lists && !is_type_only)
    lists = *pending_lists;
  const Restore<ParserState> outer(*this);
  pending_lists = nullptr, is_greater_end = false;

  Identifier *name = nullptr;
  NameTree *n = nullptr;
  const Token *word = first;
  if (at(Tok::Identifier) || at(Tok::ColonColon)) {
    word = t;
    if (at(Tok::Identifier) && (!lang.isCXX() || (!peek().is(Tok::ColonColon) && !peek().is(Tok::Less)))) {
      completeIfAtCursor(Wanted::Tags);
      name = t->ident;
      next();
    } else if (const char *other =
                   at(Tok::Identifier) && peek().is(Tok::Less) && !trial_depth ? otherTemplate(t->ident) : nullptr) {
      return reject(t + 1, "identifier followed by '<' indicates a class template specialization but " +
                               quoted(t->ident) + " refers to a " + other),
             nullptr;
    } else if (Symbol *known = nullptr; at(Tok::Identifier) && !trial_depth && peek().is(Tok::Less) &&
                                        (!(known = lookup(t->ident, Want::Any)) || isNoTemplate(*targetOf(known)))) {
      // Without its arguments it is declared.
      name = t->ident;
      if (const Token *const behind = afterArgs(t + 1); behind && behind->is(Tok::ColonColon) && !known)
        return fail(t, "no template named " + quoted(name));
      if (!note(t, std::string(first != tokens.begin() && first[-1].is(Tok::Template) ? "explicit instantiation"
                                                                                      : "explicit specialization") +
                       (known ? " of non-template " : " of undeclared template ") + spelling(key) + " " + quoted(name)))
        return nullptr;
      next();
      if (!parseTemplateArgs(*make<NameTree>(word)))
        return nullptr;
      if (!lists.empty() && lists.back().params.empty())
        lists.pop_back();
    } else {
      const Restore<bool> own(is_own_name,
                              !lists.empty() && (s.is_friend || declarationScope()->kind == Scope::Namespace));
      n = parseName(lists.empty() ? NameUse::Base : NameUse::Type);
      if (!n)
        return nullptr;
      name = n->id;
      word = &tokens[base + n->extent.at];
      // Of which class is not known.
      if (!lists.empty() && n->has_args && n->mask & HasError)
        return failSilently();
      if (at(Tok::Less) && !trial_depth && !(n->mask & ~UsesFrame) &&
          (!n->symbol || targetOf(n->symbol)->kind == SymbolKind::Class)) {
        const bool is_template = !lists.empty() && !lists.back().params.empty();
        const std::string missing =
            is_template ? "out-of-line definition of " + quoted(name) + " does not match any declaration" + placeOf(*n)
                        : missingName(*n, spelling(key));
        if ((n->symbol || note(word, missing)) &&
            note(word, std::string("explicit specialization of non-template ") + spelling(key) + " " + quoted(name)))
          failSilently();
        return nullptr;
      }
    }
  }
  // Those behind the name of a class that is only named belong to the type.
  auto is_body = [&](const Token *p) { return p->is(Tok::LBrace) || p->is(Tok::Colon); };
  auto is_final_at = [&](const Token *p) {
    const Token *behind = p;
    while (behind->is(Tok::Identifier) && behind->ident == id_final)
      ++behind;
    return behind != p && is_body(afterAttributes(behind));
  };
  if (atList() && !is_type_only)
    if (const Token *const behind = afterAttributes(t); is_body(behind) || behind->is(Tok::Semi) || is_final_at(behind))
      refuseLists();
  const bool is_final = is_final_at(t);
  if (is_final) {
    for (next(); at(Tok::Identifier); next())
      complain(t, "class already marked 'final'");
    refuseLists();
  }
  const bool is_definition = (at(Tok::LBrace) || (at(Tok::Colon) && !is_type_only)) && !(place_of && !*place_of);
  if (is_definition && !checkMayDefine(name, place_of, word))
    return nullptr;
  if (!name && is_definition && !lists.empty() && !lists.back().params.empty())
    return reject(first, "cannot declare a class template with no name"), nullptr;
  if (!name && !is_definition) {
    fail(first, std::string("declaration of anonymous ") + spelling(key) + " must be a definition");
    failed_at = nullptr;
    return nullptr;
  }
  Identifier *key_name = tagName(name);
  // struct A at the end of a line.
  const bool is_end = at(Tok::Semi) || at(Tok::RBrace) ||
                      (!is_definition && !trial_depth && !is_type_only && !s.is_friend && t->has(Token::StartOfLine) &&
                       !at(Tok::Identifier) && isBehindType());
  if (is_end && !at(Tok::Semi) && !at(Tok::RBrace)) {
    noteSemicolon(spelling(key));
    cut_at = t;
  }
  // struct B { struct A; }; with -fms-extensions
  const bool is_member = lang.ms_members && declarationScope()->kind == Scope::Class;
  const bool is_declaration = is_definition || (is_end && !is_member && (s.is_friend ? !lists.empty() : !is_type_only));
  bool has_own_list = false;
  if (is_declaration && !matchLists(n, lists, s.is_friend, word, first, has_own_list))
    return nullptr;
  if (s.is_friend && is_definition && name && declarationScope()->kind == Scope::Class) {
    if (!lists.empty())
      checkParams(lists.back().params, nullptr, depth > 1 ? ParamsOf::Function : ParamsOf::Friend);
    return reject(t, "cannot define a type in a friend declaration"), nullptr;
  }
  // Of which class is known in an instance, or it is one of all instances: Declarations::addFriend().
  if (n && n->scope() && s.is_friend && !is_definition && !lists.empty() && n->scope()->mask & ~UsesFrame &&
      !trial_depth) {
    if (!checkMemberScope(*n, lists, first))
      return nullptr;
    checkParams(lists.back().params, nullptr, ParamsOf::Member);
    TypeTree *type = typeTree(TypeTreeKind::Name, first);
    n->is_typename = true, n->symbol = nullptr, n->op = key, n->has_template_keyword |= has_own_list;
    type->name = n, type->mask = n->mask;
    return type;
  }

  if (!is_declaration) {
    // struct A x;
    Found found = findTag(n, key_name, s.is_friend);
    if (found.is_ambiguous)
      return note(word, ambiguity(*name, found)) ? invalidType(first) : nullptr;
    // `struct A` in a class whose base has the private base A names it, as for clang and g++, but `A` does not.
    if (const Symbol *const e = found.symbol; !n && e && e->is_injected && !e->is_templated)
      if (const auto *c = as<ClassTree>(e->tree); !c->tmpl)
        found = {.symbol = c->symbol};
    if (!lang.isCXX() && found && !isTagOf(*found, key))
      return fail(first, "use of " + quoted(name) + wrong_tag);
    if (found && refusesTag(*targetOf(found), key, first, word, n && n->has_args))
      return is_failed ? nullptr : invalidType(first);
    if (n || found) {
      if (!n) {
        n = nameOf(*found, word);
        n->setIn(found.in, arena);
        if (found.in)
          n->mask = 0;
      }
      if (!found && !(n->mask & ~UsesFrame))
        return fail(word, missingName(*n, spelling(key)));
      TypeTree *type = typeTree(TypeTreeKind::Name, first);
      n->is_typename = true, n->symbol = found;
      if (!found)
        n->op = key;
      type->name = n, type->mask = n->mask;
      return type;
    }
    Scope *const place = scopeOfTag(s.is_friend);
    auto type_of = [&](Symbol &symbol) {
      NameTree *of = nameOf(symbol, word);
      of->is_typename = true;
      TypeTree *type = typeTree(TypeTreeKind::Name, first);
      type->name = of, type->mask = of->mask;
      return type;
    };
    // Another friend declaration may have made it already, or a later one that did not wait.
    for (Symbol *e = place->find(key_name); e; e = e->prev)
      if (e->kind == SymbolKind::Class && (e->is_hidden || e->order > u.num_orders)) {
        e->is_hidden &= s.is_friend || trial_depth;
        return type_of(*e);
      }
    if (lang.isCXX() && !checkNamesake(place->find(key_name), key, first, word, /*is_use=*/true))
      return is_failed ? nullptr : invalidType(first);
    auto *c = declTree<ClassTree>(first, word, name);
    c->key = key, c->is_elaborated = true, c->setAttributes(save(attributes), arena);
    const Restore<Access> all(access, Access::Public);
    // In the parameters of a function or lambda, it is of the function around that.
    const Restore<FunctionTree *> own(function, function);
    for (const Scope *p = place; p; p = p->parent)
      if (p->kind == Scope::Params && p->owner) {
        function = as<FunctionTree>(p->owner);
        break;
      }
    // A class of a namespace is no member of the templates around.
    if (place->kind == Scope::Namespace)
      c->depth = 0, c->is_templated = false;
    else
      c->function = function;
    c->scope = place;
    Symbol *symbol = declare(SymbolKind::Class, key_name, c, place);
    symbol->is_hidden = s.is_friend;
    return type_of(*symbol);
  }

  auto *c = declTree<ClassTree>(first, word, name);
  c->key = key, c->is_final = is_final, c->is_definition = is_definition, c->setAttributes(save(attributes), arena);
  Scope *place = declarationScope();
  while (!lang.isCXX() && (place->kind == Scope::Class || place->kind == Scope::Enum))
    place = place->parent;
  if (place->kind == Scope::Block || place->kind == Scope::Params)
    c->function = function;
  else if (place->kind == Scope::Class)
    c->function = as<ClassTree>(place->owner)->function;
  if (n && (n->isQualified() || n->has_args))
    c->ownRare(arena).qualified = n;

  // Whether the last list is of the class itself, not of those that its name has in front.
  unsigned class_depth = 0;
  Symbol *existing = nullptr;
  if (n && n->isQualified()) {
    const bool is_special = n->in() && lists.size() > has_own_list && lists[0].params.empty();
    if (!is_definition && !s.is_friend && (lists.empty() || !n->has_args) && !is_special &&
        !complain(&tokens[base + n->extent.first],
                  std::string("forward declaration of ") + spelling(key) + " cannot have a nested name specifier"))
      return nullptr;
    const Restore<bool> own(is_own_name, true);
    const ScopeRef r = n->scope() ? scopeOf(*n->scope()) : ScopeRef{ScopeRef::Namespace, &u.global};
    if (ClassTree *around = classTreeOf(r))
      class_depth = around->depth;
    existing = targetOf(n->symbol);
    // One that only a friend declaration has declared.
    if (!existing && r.kind == ScopeRef::Namespace)
      for (existing = r.space->find(name);
           existing && existing->kind != (lists.empty() ? SymbolKind::Class : SymbolKind::Template);)
        existing = existing->prev;
    if (!existing) {
      enterDeclaratorScope(*n);
      if (!checkQualifiedTag(*place, *n, s, word, is_special))
        return nullptr;
      return failInScope(*n, std::string("no ") + spelling(key) + " named " + quoted(name), /*is_tag=*/true);
    }
    for (Symbol *o = existing->kind == SymbolKind::Typedef ? existing : nullptr; o; o = o->prev)
      if (o->kind == SymbolKind::Class)
        existing = o;
    if (existing->is_injected)
      existing = as<ClassTree>(existing->tree)->symbol;
    enterDeclaratorScope(*n);
    if (!checkQualifiedTag(*place, *n, s, word, is_special))
      return nullptr;
    if (has_own_list && !n->has_args && lists.back().params.empty() && !trial_depth) {
      if (!complain(lists.back().keyword,
                    std::string("extraneous 'template<>' in declaration of ") + spelling(key) + " " + quoted(name)) ||
          (lists.size() == 1 && !complain(word, "specialization of member '" + wordsOf(n->extent) +
                                                    "' does not specialize an instantiated member")))
        return nullptr;
      lists.pop_back();
    } else if (const DeclTree *const pattern = existing->kind == SymbolKind::Template ? patternOf(*existing) : nullptr;
               !trial_depth &&
               (has_own_list ? !lists.back().params.empty() &&
                                   (existing->kind == SymbolKind::Class ||
                                    (!n->has_args && (!pattern || pattern->kind != DeclTreeKind::Class)))
                             : is_definition && !n->has_args && existing->kind == SymbolKind::Template)) {
      return reject(word, "redefinition of " + quoted(name) + " as different kind of symbol"), nullptr;
    }
    if (existing->kind != SymbolKind::Class && lists.empty() &&
        !checkNamesake(existing, key, first, word, /*is_use=*/false))
      return failSilently();
  }
  TemplateTree *tt = nullptr;
  if (s.is_friend && n && n->has_args && !lists.empty() && !lists.back().params.empty())
    return fail(first, "partial specialization cannot be declared as a friend");
  if (!lists.empty() && (lists.back().params.empty() || depth > class_depth)) {
    const TemplateList &list = lists.back();
    checkTemplatePlace(list);
    tt = wrap(c, list, list.params.empty() ? depth : depth - 1, list.first);
    c->tmpl = tt;
    if (n && n->has_args) {
      tt->is_specialization = true, tt->args = n->args();
      checkPacks(n->args(), list.params.empty() ? "explicit specialization" : "partial specialization");
    } else if (list.params.empty()) {
      tt->is_specialization = true;
    }
    tt->is_member_specialization = isMemberSpecialization(lists, n);
    tt->is_templated &= !tt->is_member_specialization;
  }
  if (tt && tt->is_member_specialization) {
    if (existing && existing->kind == SymbolKind::Template && !tt->is_specialization && !trial_depth &&
        !checkConstrained(*as<TemplateTree>(existing->tree), *tt, word))
      return nullptr;
    // Its members know the template by a name that nothing finds.
    auto *symbol = arena.create<Symbol>();
    symbol->kind = SymbolKind::Template, symbol->name = name, symbol->tree = tt, symbol->order = ++u.num_orders;
    symbol->scope = namespaceAround(scope);
    tt->symbol = c->symbol = symbol, tt->primary = existing;
    c->definition = is_definition ? c : nullptr;
    tt->definition = is_definition ? tt : nullptr;
    c->access = existing->access;
  } else if (tt && tt->is_specialization) {
    Symbol *of = n ? targetOf(n->symbol) : nullptr;
    if (!of && name)
      of = targetOf(lookup(name, Want::Type));
    if (!of && !(n && n->has_args) && !trial_depth)
      return reject(lists.back().keyword,
                    std::string("extraneous 'template<>' in declaration of ") + spelling(key) + " " + quoted(name)),
             nullptr;
    if (!of)
      return fail(word, "no template named '" + std::string(name->name) + "'");
    if (of->is_injected)
      of = as<ClassTree>(of->tree)->symbol;
    tt->primary = of, tt->symbol = c->symbol = of;
    c->definition = is_definition ? c : nullptr;
    tt->definition = is_definition ? tt : nullptr;
    c->access = of->access;
    if (s.is_friend && !trial_depth)
      return reject(first, tt->params.empty() ? "template specialization declaration cannot be a friend"
                                              : "partial specialization cannot be declared as a friend"),
             nullptr;
    const bool is_param = of->kind == SymbolKind::TemplateParam;
    const DeclTree *const pattern = of->kind == SymbolKind::Template ? patternOf(*of) : nullptr;
    if (const bool is_function = declaresFunction(*of);
        n && n->has_args && pattern && (is_function || pattern->kind == DeclTreeKind::Variable))
      return reject(&tokens[base + n->extent.at + 1],
                    "identifier followed by '<' indicates a class template specialization but '" +
                        std::string(name->name) + "' refers to a " + (is_function ? "function" : "variable") +
                        " template"),
             nullptr;
    if (is_param || (pattern && pattern->kind == DeclTreeKind::Typedef))
      return fail(word, is_param ? "cannot specialize a template template parameter"
                                 : "cannot specialize a dependent template");
    if (!checkTag(*of, key, first) || !checkPlace(*of, lists.front(), n,
                                                  of->kind == SymbolKind::Class ? "member class"
                                                  : tt->params.empty()          ? "class template"
                                                                                : "class template partial",
                                                  word))
      return nullptr;
    if (!tt->params.empty()) {
      if (of->kind != SymbolKind::Template)
        return fail(word, "partial specialization of something that is no template");
      addPartial(*tt, word);
    }
  } else {
    if (!existing && name) {
      if (s.is_friend) {
        // A class around that declares it; otherwise that of a local class is one of the block.
        const auto declares = [&](Scope &around) {
          Symbol *e = around.kind == Scope::Class ? (around.real() ? around.real() : &around)->find(name) : nullptr;
          while (e && (e->kind != (tt ? SymbolKind::Template : SymbolKind::Class) || e->is_injected || e->is_hidden))
            e = e->prev;
          return e && (!tt || (as<TemplateTree>(e->tree)->pattern &&
                               as<TemplateTree>(e->tree)->pattern->kind == DeclTreeKind::Class));
        };
        while (place->kind != Scope::Namespace && place->kind != Scope::Block && !declares(*place))
          place = place->parent;
        if (place->real())
          place = place->real();
      }
      existing = place->find(key_name);
      if (!lang.isCXX() && existing && !isTagOf(*existing, key))
        return fail(first, "use of " + quoted(name) + wrong_tag);
      while (existing && !(existing->kind == (tt ? SymbolKind::Template : SymbolKind::Class) && !existing->is_injected))
        existing = existing->prev;
      if (const DeclTree *of = existing && tt ? as<TemplateTree>(existing->tree)->pattern : nullptr;
          existing && tt && (!of || of->kind != DeclTreeKind::Class))
        existing = nullptr;
      if (!existing && !tt && lang.isCXX() && !checkNamesake(place->find(name), key, first, word, /*is_use=*/false))
        key_name = &u.identifiers.get("struct");
      // A template that a using-declaration names is that one.
      for (Symbol *e = tt && !is_definition ? place->find(name) : nullptr; e && !existing; e = e->prev)
        if (Symbol *const target = targetOf(e); e->kind == SymbolKind::Using && target->kind == SymbolKind::Template &&
                                                patternOf(*target) && patternOf(*target)->kind == DeclTreeKind::Class) {
          if (!s.is_friend &&
              !complain(first, "declaration conflicts with target of using declaration already in scope"))
            return nullptr;
          existing = target;
        }
      if (is_failed)
        return nullptr;
    }
    // Only a friend declaration in another template has named it: it is compared when that is instantiated.
    const bool is_first = existing && tt && !s.is_friend && existing->is_hidden && !existing->entity && !trial_depth &&
                          as<TemplateTree>(existing->tree)->depth != tt->depth;
    if (existing && tt && !(s.is_friend && tt->depth) && !is_first && !checkAgain(*existing, *tt))
      return nullptr;
    if (tt)
      checkParams(tt->params, existing ? as<TemplateTree>(existing->tree) : nullptr,
                  s.is_friend   ? (tt->depth ? ParamsOf::Function : ParamsOf::Friend)
                  : class_depth ? ParamsOf::Member
                                : ParamsOf::Other);
    if (existing) {
      DeclTree *const outer = tt ? static_cast<DeclTree *>(tt) : c;
      c->symbol = outer->symbol = existing;
      ClassTree *old;
      if (existing->kind == SymbolKind::Template && patternOf(*existing) &&
          patternOf(*existing)->kind == DeclTreeKind::Class) {
        auto *old_template = as<TemplateTree>(existing->tree);
        // Only a friend declaration in another template has named it: its parameters have the wrong depth.
        if (tt && !s.is_friend && existing->is_hidden && old_template->depth != tt->depth && !trial_depth) {
          existing->tree = old_template = tt;
          if (existing->entity)
            u.templates.replaceTree(as<Tmpl>(*existing->entity), *tt);
        }
        old = as<ClassTree>(old_template->pattern);
        if (tt && old_template != tt)
          chain(*old_template, *tt);
        if (tt && is_definition)
          old_template->definition = tt, tt->definition = tt;
      } else if (existing->kind == SymbolKind::Class) {
        old = as<ClassTree>(existing->tree);
      } else {
        return fail(word, "redefinition of '" + std::string(name->name) + "' as different kind of symbol");
      }
      if (!checkTag(*existing, key, first) || !checkVisibility(*old, *c, first) ||
          (!s.is_friend && !(n && n->isQualified()) && !checkSameAccess(*old, word)))
        return nullptr;
      if (is_definition) {
        if (!old->definition || !old->definition->is_definition || trial_depth) {
          old->definition = c;
        } else if (hasRepeatedTags() && old->definition->is_read) {
          c->repeated = existing, c->symbol = nullptr;
          declare(SymbolKind::Class, &u.identifiers.get("struct"), c, place);
        } else {
          return fail(word, "redefinition of '" + std::string(name->name) + "'");
        }
        c->definition = c;
      }
      c->access = old->access;
      if (u.references && existing->is_hidden && !s.is_friend && !trial_depth && old != c)
        u.references->reveal(*old, *c);
      existing->is_hidden &= s.is_friend;
    } else {
      const Restore<Access> all(access, s.is_friend ? Access::Public : access);
      Symbol *symbol =
          declare(tt ? SymbolKind::Template : SymbolKind::Class, key_name, tt ? static_cast<DeclTree *>(tt) : c, place);
      c->symbol = symbol;
      symbol->is_hidden = s.is_friend;
      // It is no member of the templates around.
      if (s.is_friend)
        symbol->is_templated = false, symbol->depth = 0;
      if (is_definition) {
        c->definition = c;
        if (tt)
          tt->definition = tt;
      }
    }
  }
  if (is_definition)
    parseClassBody(*c);
  if (is_failed)
    return nullptr;
  if (is_definition && c->is_templated && !function && !trial_depth)
    u.class_patterns.push(c);
  if (at(Tok::Attribute))
    parseAttributes(attributes, AttributePlaces::OnClass);
  c->setAttributes(save(attributes), arena);
  c->extent = extent(first, word);
  if (tt)
    tt->extent = extent(lists.back().first, word);
  TypeTree *type = typeTree(TypeTreeKind::Tag, first);
  type->decl = c, type->mask = listsBelow(c->depth) | (c->function ? UsesFrame : 0);
  return type;
}

// Whether what follows a class or enumeration that is defined can be no part of the same declaration, as in clang.
bool Parser::isSemicolonMissing() {
  if (trial_depth)
    return false;
  if (at(Tok::RBrace))
    return true;
  return t[-1].is(Tok::RBrace) && (isBehindType() || (at(Tok::Identifier) && peek().is(Tok::Less)));
}

bool Parser::isBehindType() {
  switch (t->kind) {
  case Tok::Semi:
  case Tok::Star:
  case Tok::Amp:
  case Tok::AmpAmp:
  case Tok::LParen:
  case Tok::RParen:
  case Tok::LBrace:
  case Tok::LBracket:
  case Tok::Comma:
  case Tok::Colon:
  case Tok::Ellipsis:
  case Tok::Greater:
  case Tok::Operator:
  case Tok::Decltype:
  case Tok::Attribute:
  case Tok::Alignas:
  case Tok::Atomic:
  case Tok::Extension:
  case Tok::Asm:
  case Tok::PragmaBegin:
    return false;
  case Tok::ColonColon:
    return startsType(/*is_typename_implied=*/false);
  case Tok::Identifier:
    return t[1].is(Tok::Identifier) ||
           (t->has(Token::StartOfLine) &&
            (t[1].is(Tok::Less) || t[1].is(Tok::Star) || t[1].is(Tok::Amp) ||
             (t[1].is(Tok::ColonColon) && !t[2].is(Tok::Star) && startsType(/*is_typename_implied=*/false))));
  case Tok::Typedef:
  case Tok::Extern:
  case Tok::Static:
  case Tok::Register:
  case Tok::Thread:
  case Tok::ThreadLocal:
  case Tok::Mutable:
  case Tok::Inline:
  case Tok::Virtual:
  case Tok::Friend:
  case Tok::Constexpr:
  case Tok::Constinit:
  case Tok::Const:
  case Tok::Volatile:
  case Tok::Restrict: {
    // struct S {} const s; but not struct S {} static int i;
    const Restore<const Token *> here(t, t + 1);
    if (at(Tok::Identifier) || at(Tok::ColonColon))
      return startsType(/*is_typename_implied=*/false) &&
             (at(Tok::ColonColon) || t[1].is(Tok::Identifier) || t[1].is(Tok::Star) || t[1].is(Tok::Amp) ||
              t[1].is(Tok::AmpAmp) || t[1].is(Tok::Less) || (t[1].is(Tok::ColonColon) && !t[2].is(Tok::Star)));
    return !at(Tok::Attribute) && !t->isQualifier() && !isStorageWord(t->kind) &&
           startsType(/*is_typename_implied=*/false);
  }
  default:
    return true;
  }
}

void Parser::parseBases(ClassTree &c) {
  std::vector<BaseTree> bases;
  do {
    const Token *const first = t;
    Part part(*this);
    BaseTree b;
    b.access = c.key == Tok::Class ? Access::Private : Access::Public;
    std::vector<AttributeTree> ignored;
    parseAttributes(ignored);
    for (bool goes_on = true; goes_on;) {
      switch (t->kind) {
      case Tok::Virtual:
        if (b.is_virtual && !complain(t, "duplicate 'virtual' in base specifier"))
          return;
        b.is_virtual = true;
        break;
      case Tok::Public:
        b.access = Access::Public;
        break;
      case Tok::Protected:
        b.access = Access::Protected;
        break;
      case Tok::Private:
        b.access = Access::Private;
        break;
      default:
        goes_on = false;
        continue;
      }
      next();
    }
    refuseLists();
    if (at(Tok::Typename))
      complain(t, "'typename' is redundant; base classes are implicitly types");
    b.type = atDecltype()        ? parseDecltype()
             : at(Tok::Typename) ? (next(), parseTypeOfName(true))
                                 : parseTypeOfName(false, NameUse::Base);
    if (!b.type && !part.skip(Tok::LBrace))
      return;
    if (!b.type)
      continue;
    // A template without arguments. Nothing may be inherited from it: its injected-class-name would name the template
    // itself, whose members nobody can know.
    if (b.type->kind == TypeTreeKind::Deduced) {
      if (!complain(&tokens[base + b.type->extent.at], "expected class name"))
        return;
      continue;
    }
    b.is_expansion = expands(b.type->mask);
    checkPacks(b.type, first, "base type");
    b.extent = extent(first);
    // Its brace is still to come. For what is no template, the analysis finds it.
    if (c.is_templated) {
      const Scope *around = scope;
      bool is_in_function = false;
      for (; around && (around->kind != Scope::Class || around->real()); around = around->parent)
        is_in_function |= around->kind == Scope::Block;
      // One that is in no class can only name itself.
      const ScopeRef r = around || !c.tmpl ? scopeOf(*b.type, base) : ScopeRef();
      const NameTree *const n = b.type->kind == TypeTreeKind::Name ? b.type->name : nullptr;
      bool is_open = r.tree == &c && r.kind == ScopeRef::Tree;
      if (n && c.tmpl && n->symbol && targetOf(n->symbol) == c.tmpl->symbol && n->has_args)
        is_open = !c.tmpl->is_specialization && isOwnArgs(n->args(), c.tmpl->params);
      // In the body of a function the classes around it are complete.
      for (const Scope *s = is_in_function ? nullptr : around; s && s->kind != Scope::Block && !is_open; s = s->parent)
        is_open = r.kind == ScopeRef::Tree && s->kind == Scope::Class && s->owner == r.tree && !s->real();
      if (is_open) {
        if (!note(first, "base class has incomplete type"))
          return;
        continue;
      }
    }
    bases.push_back(b);
  } while (accept(Tok::Comma));
  c.bases = save(bases);
}

// From the colon or brace on.
void Parser::parseClassBody(ClassTree &c) {
  const Restore<ParserState> outer(*this);
  access = c.key == Tok::Class ? Access::Private : Access::Public, num_param_lists = 0, invented = nullptr;
  if (accept(Tok::Colon)) {
    if (c.key == Tok::Union && !complain(t - 1, "unions cannot have base classes"))
      return;
    parseBases(c);
    if (c.key == Tok::Union)
      c.bases = {};
  }
  cls = &c;
  if (!at(Tok::LBrace) && !trial_depth && !is_failed) {
    if (!note(t - 1, "expected '{' after base class list"))
      return;
    c.bases = {};
    c.inner = enter(Scope::Class, &c);
    c.is_read = true, c.begin_order = c.end_order = ++u.num_orders, cut_at = t;
    return;
  }
  if (!expect(Tok::LBrace))
    return;
  // Takes a number, so that Unit::endsLater() finds the class behind a declaration that directly precedes it.
  c.begin_order = ++u.num_orders;
  c.inner = enter(Scope::Class, &c);
  if (c.name && lang.isCXX()) {
    Symbol *s = arena.create<Symbol>();
    s->kind = SymbolKind::Class, s->name = c.name, s->tree = &c, s->is_injected = true;
    if (c.tmpl)
      u.class_templates.insert(c.name);
    s->depth = c.depth, s->is_templated = c.depth, s->order = ++u.num_orders;
    s->is_local = c.function;
    s->setFunction(function);
    c.inner->add(*s, arena);
  }
  OwnedVec<Delayed> list;
  const bool is_outermost = !delayed;
  if (is_outermost)
    delayed = &list;
  std::vector<DeclTree *> members;
  const size_t first_open = open_classes.size();
  const bool is_whole = parseMembers(c, members);
  // Set end_order before endClasses() reserves the orders of the member function bodies, where the class is complete.
  c.end_order = u.num_orders;
  OwnedVec<Delayed> late_ones;
  if (is_outermost)
    endClasses(first_open), late_ones.swap(late);
  if (!is_whole)
    return;
  if (t != cut_at)
    next();
  c.members = save(members);
  c.is_read = true;
  if (is_outermost) {
    delayed = nullptr;
    const Restore<const Token *> here(t, t);
    readDelayed(list);
    readDelayed(late_ones);
  }
}

// Up to the closing brace. False if the class can not go on.
bool Parser::parseMembers(ClassTree &c, std::vector<DeclTree *> &members) {
  const bool may_wait = c.name && !c.function && !trial_depth && u.waitsAt(t->loc);
  while (!is_failed && !at(Tok::RBrace)) {
    if (may_wait && waitInClass(c, members))
      continue;
    const bool is_namespace = at(Tok::Namespace) || (at(Tok::Inline) && peek().is(Tok::Namespace));
    if (at(Tok::Eof) || (is_namespace && c.name && !trial_depth)) {
      if (!note(is_namespace ? &tokens[c.base + c.extent.at] : t,
                is_namespace ? "missing '}' at end of definition of '" + std::string(c.name->name) + "'"
                             : "expected '}'"))
        return false;
      cut_at = t;
      break;
    }
    Recovery recovery(*this);
    const unsigned num_errors = u.diags.num_earlier;
    parseMember(members);
    if (c.name && (is_failed || errorsSince(num_errors)))
      u.broken_classes.insert(c.name->name), c.has_broken_member = true;
    if (!recovery.goOn())
      return false;
  }
  return !is_failed;
}

// Goes behind the body of a function, with the initializers in front of it.
bool Parser::skipBody() {
  const Token *const first = t;
  const bool is_try = accept(Tok::Try);
  if (accept(Tok::Colon)) {
    for (;;) {
      if (at(Tok::Decltype))
        t = after(t + 1);
      while (!at(Tok::LParen) && !at(Tok::LBrace) && !at(Tok::Eof)) {
        const Token *const end = at(Tok::Less) ? afterArgs(t) : nullptr;
        t = end ? end : t + 1;
      }
      t = after(t);
      accept(Tok::Ellipsis);
      if (!accept(Tok::Comma))
        break;
    }
  }
  is_half_read = false;
  if (!at(Tok::LBrace)) {
    // A(B b) : x(b.
    // void f();
    // With a cursor behind "b.", go on behind its line.
    const Token *const end =
        std::find_if(first, tokens.end(), [&](const Token &p) { return &p == u.cursor || p.is(Tok::Semi); });
    if (!u.cursor || end != u.cursor)
      return expected("'{'"), false;
    for (t = end + 1; !at(Tok::Eof) && !t->has(Token::StartOfLine);)
      ++t;
    return true;
  }
  t = after(t);
  while (is_try && at(Tok::Catch))
    t = after(after(t + 1));
  return true;
}

// What sees the whole class.
void Parser::readDelayed(OwnedVec<Delayed> &list) {
  const Token *const end = t;
  for (const Delayed &d : list) {
    const Restore<ParserPlace> outer(*this, d.place);
    const InBrackets brackets(*this);
    t = d.at, is_half_read = false;
    Recovery recovery(*this);
    switch (d.kind) {
    case Delayed::Body:
      if (!waitWithBody(*d.body_of))
        parseFunctionBody(*d.body_of);
      break;
    case Delayed::Default: {
      // int g(int b = x, int x = 5): the first x is not the parameter, whose scope begins later.
      const auto &f = *as<FunctionTree>(scope->owner);
      auto hide_later = [&](bool hides) {
        for (ParamTree *p : f.params)
          if (p->symbol && p->order > as<ParamTree>(d.value)->order)
            p->symbol->is_hidden = hides;
      };
      createSymbolsOfParams();
      hide_later(true);
      ExprTree *e = parseClause();
      hide_later(false);
      checkPacks(e, "default argument");
      if (e)
        d.value->init = save(std::vector<ExprTree *>{e});
      break;
    }
    case Delayed::Field:
      parseInitializer(*d.value);
      if (d.value->style != InitStyle::List && !at(Tok::Semi) && !at(Tok::Comma))
        noteSemicolon();
      break;
    case Delayed::Noexcept:
      if (d.type->may_throw) {
        parseThrown(*d.type);
        break;
      }
      d.type->noexcept_value = parseConstant();
      checkPacks(d.type->noexcept_value);
      d.type->is_noexcept_waiting = false;
      if (d.type->noexcept_value && expect(Tok::RParen) && d.type->tree && d.type->tree->isStaticMember() &&
          !checkNoThis(nullptr, d.type->noexcept_value))
        d.type->noexcept_value = nullptr;
      break;
    }
    if (is_failed && d.value && d.value->symbol)
      d.value->symbol->is_broken = true;
    if (!recovery.goOn())
      return;
  }
  t = end;
}

void Parser::parseMember(std::vector<DeclTree *> &out) {
  const Token *const first = t;
  switch (t->kind) {
  case Tok::Public:
  case Tok::Protected:
  case Tok::Private:
    access = at(Tok::Public) ? Access::Public : at(Tok::Protected) ? Access::Protected : Access::Private;
    next();
    if (at(Tok::Identifier)) // slots of Qt
      next();
    // As clang, accept annotate here and ignore it. Tools that read Qt headers define the signals with it.
    if (at(Tok::Attribute)) {
      std::vector<AttributeTree> annotations;
      parseAttributes(annotations, 0, /*takes_lists=*/false);
      for (const AttributeTree &a : annotations)
        if (a.name && a.name->name != "annotate" && a.name->name != "__annotate__") {
          complain(&tokens[base + a.extent.at], "access specifier can only have annotation attributes");
          break;
        }
    }
    if (!accept(Tok::Colon) && note(t, "expected ':'"))
      accept(Tok::ColonColon);
    return;
  case Tok::Semi:
    next();
    return;
  case Tok::PragmaBegin:
    return parsePragma(PragmaPlace::Class);
  case Tok::Extension:
    next();
    return parseMember(out);
  case Tok::Using:
    return parseUsing(&out);
  case Tok::LBracket:
    if (const Token *const behind = afterAttributes(t); behind->is(Tok::Using)) {
      t = behind;
      return parseUsing(&out, /*has_attributes=*/true);
    }
    return parseSimple(&out, {}, first);
  case Tok::StaticAssert:
    if (DeclTree *d = parseStaticAssert())
      out.push_back(d);
    return;
  case Tok::Template:
    return parseTemplate(&out);
  case Tok::Identifier:
    if (const Token *const end = peek().is(Tok::ColonColon) ? afterAccessDeclaration() : nullptr) {
      if (note(t, "ISO C++11 does not allow access declarations; use using declarations instead"))
        t = end;
      return;
    }
    [[fallthrough]];
  default:
    return parseSimple(&out, {}, first);
  }
}

// Behind "A::f;", or null if something else is here.
const Token *Parser::afterAccessDeclaration() {
  const Token *p = t;
  while (p && p->is(Tok::Identifier)) {
    ++p;
    if (p->is(Tok::Less))
      p = afterArgs(p);
    if (!p || !p->is(Tok::ColonColon))
      return p && p[-1].is(Tok::Identifier) && p->is(Tok::Semi) ? p + 1 : nullptr;
    ++p;
  }
  return nullptr;
}

//===----------------------------------------------------------------------===//
// Enumerations
//===----------------------------------------------------------------------===//

// The enumeration `s` of `in`, for the specialization `e`.
EnumDecl *Parser::specializedEnum(Symbol &s, Class &in, EnumTree &e, const Token *at) {
  Errors errors(u);
  Cx cx;
  cx.errors = &errors, cx.base = &tokens[base], cx.ignores_access = true;
  Decl *const d = u.lookup.entityOf(cx, s, &in);
  if (!d || d->kind != DeclKind::Enum)
    return nullptr;
  auto &of = as<EnumDecl>(*d);
  Scope *&names = u.special_enums[&in];
  if (!names) {
    names = arena.create<Scope>(*s.scope);
    names->table = {}, names->count = 0;
  }
  if (of.tree != s.tree || trial_depth)
    return &of;
  // The class defines what it has inside, except for scoped ones.
  if (!of.is_scoped && (of.completed != State::Unknown || as<EnumTree>(s.tree)->definition == s.tree))
    return fail(at, "explicit specialization of " + quoted(e.name) + " after instantiation");
  if (!checkEnumAgain(nullptr, &of, e, at))
    return nullptr;
  of.tree = &e, of.completed = State::Unknown;
  of.is_complete = of.is_fixed;
  of.slots = {}, of.constants = {};
  return &of;
}

TypeTree *Parser::parseEnum(Specifiers &s, bool is_type_only, const char *place_of) {
  const Token *const first = t;
  next();
  if (const Token *const behind = afterAttributes(t); behind->is(Tok::Class) || behind->is(Tok::Struct))
    refuseLists();
  bool is_scoped = accept(Tok::Class) || accept(Tok::Struct);
  std::vector<AttributeTree> attributes;
  parseAttributes(attributes, AttributePlaces::OnEnum);
  const Restore<ParserState> outer(*this);
  is_greater_end = false;
  NameTree *n = nullptr;
  Identifier *name = nullptr;
  const Token *word = first;
  if (at(Tok::Identifier) || at(Tok::ColonColon)) {
    word = t;
    if (at(Tok::Identifier) && !peek().is(Tok::ColonColon) && !peek().is(Tok::Less)) {
      completeIfAtCursor(Wanted::Tags);
      name = t->ident;
      next();
    } else {
      const Restore<bool> own(is_own_name, own_lists && !own_lists->empty());
      n = parseName(NameUse::Base);
      if (!n)
        return nullptr;
      name = n->id;
      word = &tokens[base + n->extent.at];
    }
  }
  TypeTree *underlying = nullptr;
  const bool may_define = !(place_of && !*place_of);
  // The type of a bit-field has no such word in it, and a definition is an error.
  auto has_tag = [&] {
    const Token *p = t + 1;
    while (p->is(Tok::Identifier) || p->is(Tok::ColonColon) || isKeyword(p->kind))
      if (const Tok k = (p++)->kind; k == Tok::Enum || k == Tok::Class || k == Tok::Struct || k == Tok::Union)
        return true;
    return false;
  };
  if (at(Tok::Colon) && may_define && lang.isCXX() && !trial_depth && has_tag()) {
    const unsigned num_errors = u.diags.num_earlier;
    next();
    Specifiers type;
    place_of_type = "a type specifier";
    if (!parseSpecifiers(type, /*is_type_only=*/true))
      return nullptr;
    underlying = errorsSince(num_errors) ? invalidType(first) : type.type;
  }
  // "enum E : int" and not a bit-field.
  if (at(Tok::Colon) && may_define) {
    Trial trial(*this);
    next();
    Specifiers type;
    if (parseSpecifiers(type, /*is_type_only=*/true) &&
        (at(Tok::LBrace) || at(Tok::Semi) || (lang.isCXX() && !at(Tok::LParen))) && trial.keep())
      underlying = type.type;
  }
  if (const Token *end = t + 1; at(Tok::Colon) && may_define && lang.isCXX() && !trial_depth) {
    while (end->is(Tok::Identifier) || end->is(Tok::ColonColon))
      ++end;
    if (end != t + 1 && end->is(Tok::LBrace)) {
      next();
      if (!(underlying = parseUnknownType()))
        return nullptr;
    }
  }
  if (underlying)
    checkPacks(underlying, &tokens[base + underlying->extent.first], "fixed underlying type");
  const bool is_definition = at(Tok::LBrace) && may_define;
  if (is_definition ? !checkMayDefine(name, place_of, word)
      : lang.isCXX() && name && underlying && (!at(Tok::Semi) || is_type_only || place_of) &&
              !u.diags.sources.isSystem(word->loc)
          ? !complain(word, "non-defining declaration of enumeration with a fixed underlying type is only permitted as "
                            "a standalone declaration; missing list of enumerators?")
      : is_scoped && name && !underlying && (!at(Tok::Semi) || s.is_friend)
          ? !complain(first, std::string("reference to enumeration must use 'enum' not 'enum ") +
                                 spelling(first[1].kind) + "'")
          : lang.isCXX() && at(Tok::Colon) && !underlying && !is_type_only && !place_of &&
                scope->kind == Scope::Class &&
                !complain(t,
                          "ISO C++ only allows ':' in member enumeration declaration to introduce a fixed underlying "
                          "type, not an anonymous bit-field"))
    return nullptr;
  if (!name && !is_definition)
    return underlying ? fail(t, "unnamed enumeration must be a definition") : expected("identifier or '{'");
  if (!name && is_scoped)
    complain(t, "scoped enumeration requires a name"), is_scoped = false;
  Identifier *key_name = tagName(name);
  // Of enum E; and enum E *p; without a declaration of E.
  auto forward = [&](bool was_noted) {
    u.setBroken(name);
    return is_failed || (!was_noted && !noteInTrial(word, no_forward_enum)) ? nullptr : invalidType(first);
  };
  // GNU C: "enum E;" and "enum E *p;" declare it.
  const bool is_declared = !lang.isCXX() && !is_definition && (at(Tok::Semi) || !lookup(key_name, Want::Type));
  const bool is_alone = at(Tok::Semi) && !is_type_only && !place_of;
  if (!is_definition && !is_declared && !((underlying || is_alone) && !s.is_friend)) {
    const Found found = findTag(n, key_name, s.is_friend);
    if (found.is_ambiguous)
      return note(word, ambiguity(*name, found)) ? invalidType(first) : nullptr;
    if (!lang.isCXX() && found && !isTagOf(*found, Tok::Enum))
      return fail(first, "use of " + quoted(name) + wrong_tag);
    if (found && refusesTag(*targetOf(found), Tok::Enum, first, word, n && n->has_args))
      return is_failed ? nullptr : invalidType(first);
    if (!found && n && !(n->mask & ~UsesFrame))
      return fail(word, missingName(*n, "enum"));
    if (!found && !n)
      return forward(!checkNamesake(scopeOfTag(s.is_friend)->find(name), Tok::Enum, first, word, /*is_use=*/true));
    if (!n) {
      n = nameOf(*found, word);
      n->setIn(found.in, arena);
      if (found.in)
        n->mask = 0;
    }
    n->is_typename = true, n->symbol = found;
    if (!found)
      n->op = Tok::Enum;
    TypeTree *type = typeTree(TypeTreeKind::Name, first);
    type->name = n, type->mask = n->mask;
    return type;
  }
  if (pending_lists && !pending_lists->empty() && !(n && n->isQualified())) {
    if (note(t, "enumeration cannot be a template"))
      reject(first, "declaration does not declare anything");
    return nullptr;
  }
  auto *e = declTree<EnumTree>(first, word, name);
  e->is_scoped = is_scoped, e->is_definition = is_definition, e->underlying = underlying;
  Scope *place = declarationScope();
  while (!lang.isCXX() && (place->kind == Scope::Class || place->kind == Scope::Enum))
    place = place->parent;
  if (place->kind == Scope::Block || place->kind == Scope::Params)
    e->function = function;
  else if (place->kind == Scope::Class)
    e->function = as<ClassTree>(place->owner)->function;
  Symbol *existing = nullptr;
  if (n) {
    e->ownRare(arena).qualified = n;
    existing = targetOf(findTag(n, name, /*is_friend=*/false));
    enterDeclaratorScope(*n);
    if (!checkQualifiedTag(*place, *n, s, word))
      return nullptr;
    if (existing && existing->kind != SymbolKind::Enum &&
        !checkNamesake(existing, Tok::Enum, first, word, /*is_use=*/false))
      return failSilently();
    if (!existing || existing->kind != SymbolKind::Enum)
      return failInScope(*n, "no enum named " + quoted(name), /*is_tag=*/true);
    std::vector<TemplateList> lists;
    if (own_lists)
      lists = *own_lists;
    const bool is_special = n->in() && existing->is_templated && !lists.empty();
    bool has_own_list = false;
    if (!matchLists(n, lists, s.is_friend, word, first, has_own_list))
      return nullptr;
    if (!is_definition && !is_special &&
        !complain(&tokens[base + n->extent.first], "forward declaration of enum cannot have a nested name specifier"))
      return nullptr;
    if (has_own_list && !trial_depth)
      return reject(first, "enumeration cannot be a template"), nullptr;
  } else if (name) {
    existing = place->find(key_name);
    if (!lang.isCXX() && existing && !isTagOf(*existing, Tok::Enum))
      return fail(first, "use of " + quoted(name) + wrong_tag);
    while (existing && existing->kind != SymbolKind::Enum)
      existing = existing->prev;
    if (!existing && lang.isCXX()) {
      const bool is_noted = !checkNamesake(place->find(name), Tok::Enum, first, word, /*is_use=*/false);
      if (is_failed || (!is_definition && (is_noted || (!underlying && !is_scoped))))
        return forward(is_noted);
      key_name = is_noted ? &u.identifiers.get("enum") : key_name;
    }
  }
  // template <> enum A<int>::E : int {}; is that of one instance.
  EnumDecl *of = nullptr;
  if (n && n->in() && existing->is_templated) {
    of = specializedEnum(*existing, *n->in(), *e, word);
    if (!of)
      return failSilently();
  }
  // std::align_val_t if a new-expression in front of <new> has declared it.
  if (existing && !existing->tree)
    existing->tree = as<EnumDecl>(existing->entity)->tree = e;
  if (existing) {
    auto *old = of ? of->tree : as<EnumTree>(existing->tree);
    if (old != e && !n && !checkSameAccess(*old, word))
      return nullptr;
    if (old != e && !trial_depth && !checkEnumAgain(old, nullptr, *e, word)) {
      if (is_failed)
        return nullptr;
      if (is_definition) {
        t = after(t);
        return invalidType(first);
      }
    }
    const bool is_repeated = is_definition && old->definition && old != e && !trial_depth;
    if (is_repeated && !(hasRepeatedTags() && !old->definition->enumerators.empty()))
      return fail(word, "redefinition of '" + std::string(name->name) + "'");
    if (is_repeated) {
      e->repeated = existing;
      declare(SymbolKind::Enum, &u.identifiers.get("enum"), e, place);
    } else {
      e->symbol = existing;
      if (is_definition)
        old->definition = e;
    }
  } else {
    declare(SymbolKind::Enum, key_name, e, place);
  }
  if (is_definition) {
    e->definition = e;
    next();
    Scope *const around = of ? u.special_enums[n->in()] : existing && n ? existing->scope : place;
    Scope *const inner = enter(Scope::Enum, e);
    e->inner = inner;
    std::vector<EnumeratorTree *> enumerators;
    const unsigned before_body = u.diags.num_earlier;
    while (!is_failed && !at(Tok::RBrace)) {
      if (at(Tok::PragmaBegin)) {
        parsePragma();
        continue;
      }
      const Token *const start = t;
      Part part(*this);
      if (!at(Tok::Identifier)) {
        expected("identifier");
        if (!part.skip(Tok::RBrace))
          return nullptr;
        if (!accept(Tok::Comma))
          break;
        continue;
      }
      auto *c = declTree<EnumeratorTree>(start, start, t->ident);
      next();
      std::vector<AttributeTree> own;
      parseAttributes(own, AttributePlaces::OnEnumerator);
      c->setAttributes(save(own), arena);
      c->index = enumerators.size(), c->of = e;
      if (accept(Tok::Equal) && !(c->value = parseConstant())) {
        if (!part.skip(Tok::RBrace))
          return nullptr;
        c->value = invalidTree(start);
      }
      checkPacks(c->value, "enumerator value");
      c->extent = extent(start);
      enumerators.push_back(c);
      // Visible behind its value.
      Symbol *symbol = arena.create<Symbol>();
      symbol->kind = SymbolKind::Enumerator, symbol->name = c->name, symbol->tree = c, symbol->order = ++u.num_orders;
      symbol->slot = c->index, symbol->access = access;
      symbol->depth = of ? existing->depth : e->depth, symbol->is_templated = symbol->depth;
      symbol->is_local = e->function, symbol->setFunction(function);
      c->symbol = symbol;
      checkShadow(c->name, start);
      if (!trial_depth)
        inner->add(*symbol, arena);
      else
        symbol->scope = inner;
      // Those of a second definition are the ones of the first.
      if (!is_scoped && !e->repeated) {
        symbol = arena.create<Symbol>(*symbol);
        symbol->prev = nullptr;
        if (!lang.isCXX() && !trial_depth)
          checkRepeated(SymbolKind::Enumerator, c->name, c, *around);
        if (!trial_depth)
          around->add(*symbol, arena);
        else
          symbol->scope = around;
      }
      if (lang.isCXX() && (symbol->prev || symbol->scope->is_body))
        checkRedeclared(*symbol, start);
      if (at(Tok::Identifier) && note(t - 1, "missing ',' between enumerators"))
        continue;
      if (!accept(Tok::Comma))
        break;
    }
    if (!lang.isCXX() && enumerators.empty() && !is_failed && !errorsSince(before_body) &&
        !complain(t, "use of empty enum"))
      return nullptr;
    e->enumerators = save(enumerators);
    if (is_failed || !expect(Tok::RBrace))
      return nullptr;
  }
  if (is_definition && at(Tok::Attribute))
    parseAttributes(attributes, AttributePlaces::OnEnum);
  e->setAttributes(save(attributes), arena);
  if (lang.isCXX())
    checkAlignas(e->attributes(), "an enumeration");
  e->extent = extent(first, word);
  TypeTree *type = typeTree(TypeTreeKind::Tag, first);
  type->decl = e, type->mask = listsBelow(e->depth) | (e->function ? UsesFrame : 0);
  return type;
}

//===----------------------------------------------------------------------===//
// Templates
//===----------------------------------------------------------------------===//

TemplateTree *Parser::wrap(DeclTree *pattern, const TemplateList &list, unsigned at_depth, const Token *first) {
  auto *tt = declTree<TemplateTree>(first, first, pattern ? pattern->name : nullptr);
  tt->depth = at_depth, tt->is_templated = at_depth;
  tt->params = list.params, tt->params_scope = list.scope, tt->requires_clause = list.requires_clause;
  tt->pattern = pattern;
  // Compilers let an alias template name what is private.
  const bool is_alias = pattern && pattern->kind == DeclTreeKind::Typedef;
  auto has_class = [&](auto &self, const TemplateParamTree *p) -> bool {
    const TypeTree *const type = p->type;
    return std::ranges::any_of(p->params, [&](const TemplateParamTree *q) { return self(self, q); }) ||
           (type && !type->mask &&
            (type->kind == TypeTreeKind::RValueReference || type->kind == TypeTreeKind::Array ||
             (type->kind == TypeTreeKind::Builtin &&
              (type->builtin == TypeKind::Void ||
               (lang.standard < LangOptions::CXX20 && type->builtin >= TypeKind::Float16 &&
                type->builtin < TypeKind::Auto))) ||
             (type->kind == TypeTreeKind::Name && type->name->symbol &&
              (targetOf(type->name->symbol)->kind == SymbolKind::Class ||
               (!is_alias && type->name->symbol->scope && type->name->symbol->scope->kind == Scope::Class)))));
  };
  tt->has_class_param =
      std::ranges::any_of(list.params, [&](const TemplateParamTree *p) { return has_class(has_class, p); });
  tt->has_param_error = list.has_error;
  if (list.has_error)
    u.setBroken(tt->name);
  if (pattern)
    tt->extent.at = pattern->extent.at;
  return tt;
}

TemplateParamTree *Parser::parseTemplateParam(uint32_t index) {
  const Token *const first = t;
  auto *p = declTree<TemplateParamTree>(first, first, nullptr);
  p->depth = depth - 1;
  const Restore<bool> greater(is_greater_end, true);
  auto parse_word = [&](SymbolKind kind) {
    p->param_kind = kind;
    p->is_pack |= accept(Tok::Ellipsis);
    p->extent.at = rel(t);
    if (at(Tok::Identifier)) {
      p->name = t->ident;
      next();
    }
  };
  bool is_type = false;
  if (at(Tok::Template)) {
    next();
    TemplateList inner;
    inner.is_inner = true;
    {
      const Restore<ParserPlace> outer(*this);
      if (!parseTemplateParams(inner))
        return nullptr;
    }
    p->params = inner.params, p->requires_clause = inner.requires_clause;
    checkParams(inner.params, nullptr, ParamsOf::Other);
    if (!accept(Tok::Class) && !accept(Tok::Typename))
      return expected("'class'");
    parse_word(SymbolKind::TemplateParam);
  } else if (at(Tok::Class) || at(Tok::Typename)) {
    // "typename T::x N" is a value.
    const Token &a = peek(), &b = peek(2);
    is_type = a.is(Tok::Comma) || a.is(Tok::Greater) || a.is(Tok::GreaterGreater) || a.is(Tok::Equal) ||
              a.is(Tok::Ellipsis) ||
              (a.is(Tok::Identifier) && (b.is(Tok::Comma) || b.is(Tok::Greater) || b.is(Tok::GreaterGreater) ||
                                         b.is(Tok::Equal) || b.is(Tok::Class) || b.is(Tok::Typename)));
    if (!is_type && at(Tok::Typename) && !a.is(Tok::ColonColon) &&
        !(a.is(Tok::Identifier) && (b.is(Tok::ColonColon) || b.is(Tok::Less))))
      return fail(&a, "expected a qualified name after 'typename'");
    if (is_type) {
      next(), refuseLists();
      parse_word(SymbolKind::TypeParam);
    }
  } else if (at(Tok::Identifier) || at(Tok::ColonColon)) {
    if (!startsType())
      if (NameTree *constraint = parseConcept()) {
        is_type = true;
        p->constraint = constraint;
        parse_word(SymbolKind::TypeParam);
      }
  }
  if (is_failed)
    return nullptr;
  if (!is_type && p->param_kind != SymbolKind::TemplateParam) {
    Specifiers s;
    const Restore<decltype(invented)> no_auto(invented, nullptr);
    place_of_type = "a type specifier";
    if (!parseSpecifiers(s))
      return nullptr;
    if (s.is_friend && !complain(first, "'friend' used outside of class"))
      return nullptr;
    if ((s.storage != Storage::None || s.is_thread || s.is_inline || s.is_noreturn || s.is_constexpr ||
         s.is_consteval || s.is_constinit || s.is_virtual || s.is_explicit || s.is_mutable) &&
        !note(first, "invalid declaration specifier in template non-type parameter"))
      return nullptr;
    Declarator d;
    if (!parseDeclarator(s.type, d, /*is_abstract_allowed=*/true))
      return nullptr;
    p->param_kind = SymbolKind::ValueParam;
    p->type = d.type, p->name = d.name, p->is_pack = d.is_pack;
    const TypeTree *type = d.type;
    while (type->kind == TypeTreeKind::Qualified)
      type = type->element;
    if (type->kind == TypeTreeKind::Deduced && !u.since(LangOptions::CXX20))
      complain(&tokens[base + type->extent.at],
               "use of class template '" + wordsOf(*type->name) + "' requires template arguments before C++20");
    p->extent.at = rel(d.id ? d.at : t);
  }
  // Its own default value does not see it, but nothing asks for that.
  Symbol *s = arena.create<Symbol>();
  s->kind = p->param_kind, s->name = p->name, s->tree = p, s->depth = depth - 1, s->is_templated = true;
  s->is_pack = p->is_pack, s->slot = index, s->order = ++u.num_orders, s->scope = scope;
  p->symbol = s;
  const Token *const behind = t;
  if (accept(Tok::Equal)) {
    const Token *const start = t;
    p->has_default = !p->is_pack, p->default_at = rel(start);
    if (p->is_pack && !trial_depth)
      note(start - 1, "template parameter pack cannot have a default argument");
    Part part(*this);
    if (p->param_kind == SymbolKind::TypeParam) {
      if (!(p->default_arg.type = parseTypeName()) && part.skip(Tok::Greater))
        p->default_arg.type = invalidType(start);
      if (!p->default_arg.type)
        return nullptr;
    } else if (p->param_kind == SymbolKind::TemplateParam) {
      if (!(p->default_arg.tmpl = parseName(NameUse::Type)))
        return nullptr;
    } else if (!(p->default_arg.value = at(Tok::LBrace) ? parseBracedList() : parseConditional())) {
      if (!part.skip(Tok::Greater))
        return nullptr;
      p->default_arg.value = invalidTree(start);
    }
    if (p->param_kind == SymbolKind::TypeParam)
      needsArgs(templateIn(p->default_arg.type));
    checkPacks(p->default_arg.type, p->name ? &tokens[base + p->extent.at] : behind, "default argument");
    if (NameTree *n = p->default_arg.tmpl)
      checkPacks(n, &tokens[base + n->extent.at], "default argument");
    checkPacks(p->default_arg.value, "default argument");
  }
  if (p->name) {
    p->name->names_parameter = true;
    checkShadow(p->name, &tokens[base + p->extent.at]);
    scope->add(*s, arena);
  }
  const uint32_t at_token = p->extent.at;
  p->extent = extent(first);
  p->extent.at = at_token;
  return p;
}

TemplateParamTree *Parser::invalidTemplateParam(uint32_t index, const Token *name) {
  auto *p = declTree<TemplateParamTree>(t, name ? name : t, name ? name->ident : nullptr);
  p->depth = depth - 1, p->param_kind = SymbolKind::TypeParam;
  Symbol *s = arena.create<Symbol>();
  s->kind = p->param_kind, s->name = p->name, s->tree = p, s->depth = depth - 1, s->is_templated = true;
  s->slot = index, s->order = ++u.num_orders, s->scope = scope;
  p->symbol = s;
  if (name)
    scope->add(*s, arena);
  return p;
}

// At "<". Enters the scope of the parameters, one list deeper.
bool Parser::parseTemplateParams(TemplateList &list) {
  list.first = t;
  if (!expect(Tok::Less))
    return false;
  list.scope = enter(Scope::TemplateParams);
  ++depth;
  std::vector<TemplateParamTree *> params;
  const unsigned num_errors = u.diags.num_earlier;
  while (!is_failed && !at(Tok::Greater) && !(at(Tok::GreaterGreater))) {
    Part part(*this);
    const Token *const first = t;
    if (at(Tok::Class) && isKeyword(peek().kind)) {
      fail(t, "declaration of anonymous class must be a definition");
      failed_at = nullptr;
      return false;
    }
    TemplateParamTree *p = at(Tok::Comma) ? expected("template parameter") : parseTemplateParam(params.size());
    if (!p && !part.skip(Tok::Greater))
      return false;
    if (!p && first->is(Tok::Typename)) {
      t = first + 1;
    } else if (!p && !first->is(Tok::Comma)) {
      p = invalidTemplateParam(params.size(), part.lastName());
    }
    if (p)
      params.push_back(p);
    if (accept(Tok::Comma))
      continue;
    if (at(Tok::Greater) || at(Tok::GreaterGreater))
      break;
    // As for clang, the template is declared without the parameters behind the error, unless a comma is there.
    if (!note(t, "expected ',' or '>' in template-parameter-list"))
      return false;
    while (!at(Tok::Comma) && !at(Tok::Greater) && !at(Tok::GreaterGreater) && !at(Tok::Semi) && !at(Tok::RBrace) &&
           !at(Tok::RParen) && !at(Tok::RBracket) && !at(Tok::Eof))
      t = after(t);
    if (!at(Tok::Greater)) {
      note(t, "expected unqualified-id");
      failSilently();
      failed_at = nullptr;
      return false;
    }
    break;
  }
  if (is_failed || !expectGreater())
    return false;
  list.has_error = errorsSince(num_errors);
  list.params = save(params);
  for (TemplateParamTree *p : params)
    if (!list.is_inner)
      checkPacks(*p);
  if (accept(Tok::Requires) && !(list.requires_clause = parseConstraint()))
    return false;
  checkPacks(list.requires_clause, "requires clause");
  if (u.cursor)
    for (TemplateParamTree *p : params)
      if (p->param_kind == SymbolKind::TypeParam)
        p->requires_clause = list.requires_clause;
  return !is_failed;
}

void Parser::parseTemplate(std::vector<DeclTree *> *out) {
  const Token *const first = t;
  const Restore<ParserPlace> outer(*this);
  std::vector<TemplateList> lists;
  // The depth behind the last list that has parameters.
  unsigned last_depth = depth;
  while (at(Tok::Template)) {
    const Token *const keyword = t;
    next();
    TemplateList list;
    if (!parseTemplateParams(list))
      return;
    list.first = first, list.keyword = keyword;
    if (!list.params.empty())
      last_depth = depth;
    lists.push_back(list);
  }
  if (outer.value().scope->kind == Scope::Class && cls->function && !at(Tok::Friend) &&
      !complain(first, "templates cannot be declared inside of a local class"))
    return;
  depth = last_depth;
  if (at(Tok::Extension))
    next();
  if (at(Tok::Concept))
    return parseConceptDefinition(lists, first);
  if (at(Tok::StaticAssert)) {
    if (note(t, "a static_assert declaration cannot be a template"))
      if (DeclTree *d = parseStaticAssert())
        finishDecl(d, out);
    return;
  }
  if (at(Tok::Using)) {
    if (peek().is(Tok::Namespace))
      return note(t, "cannot template a using directive") ? parseUsing(out) : void();
    if (!peek().is(Tok::Identifier) || peek(2).is(Tok::ColonColon))
      return void(reject(t, "cannot template a using declaration"));
    if (lists.size() > 1)
      return void(reject(t, "extraneous template parameter list in alias template declaration"));
    next();
    const Token *const word = t;
    if (!at(Tok::Identifier))
      return void(expected("identifier"));
    next();
    if (lists.back().params.empty() || at(Tok::Less))
      return void(reject(lists.back().params.empty() ? first : t,
                         std::string(lists.back().params.empty() ? "explicit" : "partial") +
                             " specialization of alias templates is not permitted"));
    std::vector<AttributeTree> attributes;
    parseAttributes(attributes, AttributePlaces::OnTypedef);
    if (!expect(Tok::Equal))
      return;
    auto *d = declTree<TypedefTree>(first, word, word->ident);
    d->type = parseTypeName(/*is_new=*/false, "a type alias template");
    if (!d->type)
      return;
    refuseAuto(d->type, "type alias");
    needsArgs(templateIn(d->type));
    checkPacks(d->type, word, "declaration type");
    d->setAttributes(save(attributes), arena);
    checkAlignas(d->attributes(), nullptr);
    d->extent = extent(first, word);
    checkTemplatePlace(lists.back());
    TemplateTree *tt = wrap(d, lists.back(), depth - 1, first);
    // It can be declared again, with other default arguments.
    Symbol *old = declarationScope()->find(word->ident);
    while (old &&
           !(old->kind == SymbolKind::Template && patternOf(*old) && patternOf(*old)->kind == DeclTreeKind::Typedef))
      old = old->prev;
    if (old && !checkAgain(*old, *tt))
      return;
    checkParams(tt->params, old ? as<TemplateTree>(old->tree) : nullptr, ParamsOf::Other);
    if (old)
      tt->symbol = old, chain(*as<TemplateTree>(old->tree), *tt);
    else
      tt->definition = tt;
    d->symbol = old ? old : declare(SymbolKind::Template, word->ident, tt);
    if (expectSemicolon(Ending::Skips))
      finishDecl(tt, out);
    return;
  }
  parseSimple(out, lists, first);
}

void Parser::parseConceptDefinition(const std::vector<TemplateList> &lists, const Token *first) {
  next();
  const Token *const word = t;
  if (!at(Tok::Identifier))
    return void(expected("identifier"));
  next();
  std::vector<AttributeTree> ignored;
  parseAttributes(ignored);
  if (!expect(Tok::Equal))
    return;
  TemplateTree *tt = wrap(nullptr, lists.back(), depth - 1, first);
  tt->name = word->ident, tt->extent.at = rel(word), tt->definition = tt;
  checkConcept(*tt, word, lists.size());
  tt->value = parseExpression();
  checkPacks(tt->value);
  if (!tt->value || !expectSemicolon(Ending::Stays))
    return;
  // Only the first definition counts.
  for (Symbol *old = declarationScope()->find(word->ident); old; old = old->prev)
    if (old->kind == SymbolKind::Template && !patternOf(*old)) {
      const Token *at = word;
      const std::string difference = u.templates.differenceOf(*old, *tt, at);
      note(word, difference.empty() ? "redefinition of '" + std::string(word->ident->name) + "'" : difference);
      return;
    }
  declare(SymbolKind::Template, word->ident, tt);
  finishDecl(tt, nullptr);
}

// Behind "template".
void Parser::parseInstantiation(bool is_extern, const Token *first) {
  const char *const no_definition = "explicit template instantiation cannot have a definition; if this definition is "
                                    "meant to be an explicit specialization, add '<>' after the 'template' keyword";
  auto *d = declTree<InstantiationTree>(first, t, nullptr);
  d->is_extern = is_extern;
  refuseLists();
  // As in clang, those of a class are ignored here, and those of a function or variable behind its declarator.
  std::vector<AttributeTree> attributes;
  if (at(Tok::Attribute))
    parseAttributes(attributes);
  if (at(Tok::Using))
    return void(reject(first, "explicit instantiation of alias templates is not permitted"));
  if (at(Tok::Enum))
    return void(reject(t, "enumerations cannot be explicitly instantiated"));
  const Token *defined = nullptr;
  if (at(Tok::Class) || at(Tok::Struct) || at(Tok::Union)) {
    const Token *const start = t;
    next(), refuseLists();
    t = is_failed ? t : start;
    Trial trial(*this);
    const Tok key = t->kind;
    next();
    std::vector<AttributeTree> own;
    parseAttributes(own);
    NameTree *n = parseName(NameUse::Type);
    defined = n && n->has_args && (at(Tok::LBrace) || at(Tok::Colon)) ? &tokens[base + n->extent.at] : nullptr;
    if (n && at(Tok::Semi) && trial.keep()) {
      const Token *const word = &tokens[base + n->extent.at];
      const Symbol *const of = targetOf(n->symbol);
      const std::string name = "'" + std::string(n->id->name) + "'";
      const DeclTree *const pattern = of && of->kind == SymbolKind::Template ? patternOf(*of) : nullptr;
      if (of && of->kind == SymbolKind::Class && !of->is_templated && !of->is_injected && !of->is_broken)
        return void(reject(is_extern ? first + 1 : first, "explicit instantiation of non-templated type " + name));
      if (pattern && (!n->has_args || pattern->kind == DeclTreeKind::Typedef))
        return void(reject(word, (n->has_args ? "alias template " : "template ") + name +
                                     " cannot be referenced with the '" + spelling(key) + "' specifier"));
      if ((pattern && !checkTag(*of, key, start)) || (of && !checkInstantiation(*of, scope, *n, word)))
        return;
      next();
      d->class_name = n, d->setAttributes(save(own), arena);
      d->extent = extent(first, &tokens[base + n->extent.at]);
      finishDecl(d, nullptr);
      return;
    }
  }
  if (defined)
    return void(reject(defined, no_definition));
  const Scope *const here = scope;
  const Restore<ParserPlace> outer(*this);
  auto *s = arena.create<Specifiers>();
  const Token *const start = t;
  if (!parseSpecifiers(*s, /*is_type_only=*/false, /*may_lack_type=*/true))
    return;
  const Token *const behind = t;
  Declarator declarator;
  if (!parseDeclarator(s->type, declarator) || !checkHasType(*s, declarator, first))
    return;
  NameTree *const id = declarator.id == &declarator.plain_id ? arena.create<NameTree>(*declarator.id) : declarator.id;
  const bool is_function = declarator.function && declarator.type->kind == TypeTreeKind::Function;
  if (s->storage != Storage::None &&
      !note(declarator.at, s->storage == Storage::Typedef
                               ? "explicit instantiation of typedef '" + std::string(declarator.name->name) + "'"
                               : "explicit instantiation cannot have a storage class"))
    return;
  for (const Token *p = start; p != behind; ++p)
    if ((p->is(Tok::Inline) || (p->is(Tok::Constexpr) && is_function)) &&
        !note(p, std::string("explicit instantiation cannot be '") + spelling(p->kind) + "'"))
      return;
  parseAttributes(declarator.attributes);
  attributes.insert(attributes.end(), s->attributes.begin(), s->attributes.end());
  if (is_function ? at(Tok::LBrace) : at(Tok::Equal) || at(Tok::LBrace))
    return void(reject(is_function ? t : declarator.at,
                       is_function ? "function cannot be defined in an explicit instantiation; if this declaration is "
                                     "meant to be a function definition, remove the 'template' keyword"
                                   : no_definition));
  if (at(Tok::Comma))
    return void(reject(t, "an explicit template instantiation can only instantiate a single entity"));
  if (is_failed || !expectSemicolon(Ending::Declaration))
    return;
  if (is_function) {
    FunctionTree *f = declarator.function;
    f->specifiers = s, f->type = declarator.type, f->name = declarator.name, f->ownRare(arena).qualified = id;
    f->function_kind = declarator.id->function_kind, f->op = declarator.id->op;
    if (f->function_kind == FunctionKind::Conversion)
      f->ownRare(arena).converted = declarator.id->type();
    f->extent = extent(first, declarator.at), f->setAttributes(save(attributes), arena);
    f->owner = cls;
    f->symbol = targetOf(declarator.id->symbol);
    if (!f->symbol && cls && cls->inner)
      f->symbol = cls->inner->find(f->name);
    if (f->symbol && !checkInstantiation(*f->symbol, here, *declarator.id, declarator.at))
      return;
    d->decl = f;
  } else {
    auto *v = declTree<VariableTree>(first, declarator.at, declarator.name);
    v->specifiers = s, v->type = declarator.type, v->ownRare(arena).qualified = id;
    v->setAttributes(save(attributes), arena);
    v->symbol = targetOf(declarator.id->symbol);
    if (v->symbol && !checkInstantiation(*v->symbol, here, *declarator.id, declarator.at))
      return;
    d->decl = v;
  }
  d->extent = extent(first, declarator.at);
  finishDecl(d, nullptr);
}
} // namespace lamvil::front
