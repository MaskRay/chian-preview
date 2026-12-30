//===- Classes.cpp - Definitions of classes and their special members -----===//
#include "HIR/Mangle.h"
#include "HIR/VTable.h"
#include "Parse/Parser.h"

using namespace lamvil;
using namespace lamvil::hir;

// What the definition of a class has shown so far.
struct Parser::ClassState {
  Record &r;
  std::vector<Field *> fields;
  // Non-static member functions that are no templates.
  std::vector<Function *> functions;
  std::vector<const Decl *> friends;
  // Another function finishes the class, if that is ever needed; then fields need complete types.
  bool may_wait = false;
  bool may_be_large = false;
};

// What finishes a class that has names only.
struct Parser::UnfinishedClass {
  ClassState state;
  SourceLoc loc;
  // Behind the definition.
  uint32_t token;
};

//===----------------------------------------------------------------------===//
// Names of classes
//===----------------------------------------------------------------------===//

Record *Parser::createRecord(Identifier *name, bool is_union, SourceLoc loc, DeclScope *scope) {
  Record *r = create<Record>(DeclKind::Record, loc, name, {});
  r->is_union = is_union;
  r->type = types.record(r);
  r->members.kind = DeclScope::Class;
  r->members.owner = r;
  r->members.parent = scope;
  r->visibility = visibility;
  // The parameters of a function that is only declared are no block.
  if (isBlockScope() && function && scope == names) {
    r->members.depth = depth();
    r->is_local = true;
    r->function = function;
    r->local_number = name ? nextLocalNumber(name) : 0;
    r->linkage = function && function->linkage == Linkage::External && (function->is_inline || function->is_linkonce)
                     ? Linkage::External
                     : Linkage::Internal;
  } else {
    r->members.depth = scope->depth;
    r->scope = scope;
    const DeclScope *s = scope;
    while (s->kind == DeclScope::Template)
      s = s->parent;
    if (s->kind == DeclScope::Class) {
      const Record *outer = static_cast<const Record *>(s->owner);
      r->is_local = outer->is_local;
      r->linkage = outer->linkage;
      if (outer->visibility)
        r->visibility = outer->visibility;
    } else if (isInternalScope(s)) {
      r->linkage = Linkage::Internal;
    }
  }
  return r;
}

// From the bases or the brace to the end of the definition of a class.
void Parser::skipClassBody() {
  while (!failed() && !at(Tok::LBrace) && !at(Tok::Eof)) {
    if (at(Tok::LParen)) {
      t = afterBracket(t);
    } else if (const Token *after = at(Tok::Less) ? afterTemplateArgs(t) : nullptr) {
      t = after;
    } else {
      next();
    }
  }
  if (at(Tok::LBrace))
    t = afterBracket(t);
  while (at(Tok::Attribute))
    t = afterBracket(t + 1);
}

QualType Parser::parseRecordCXX(DeclSpec &spec) {
  const SourceLoc loc = t->loc;
  const uint32_t key = indexOf(t);
  const bool is_union = at(Tok::Union), is_class = at(Tok::Class);
  next();
  Attributes attrs;
  for (;;) {
    if (!atAttribute() && !at(Tok::Alignas))
      break;
    parseAttributes(attrs, AttributePlaces::OnClass);
  }
  QualifiedName q;
  const bool has_name = at(Tok::Identifier) || at(Tok::ColonColon);
  const uint32_t order = position();
  if (has_name) {
    const bool outer_access = std::exchange(ignores_access, ignores_access || is_specialization);
    const bool is_valid = parseScope(q);
    ignores_access = outer_access;
    if (!is_valid)
      return types.intType();
    if (!q.is_parsed) {
      if (!at(Tok::Identifier)) {
        fail(t->loc, "expected the name of a class");
        return types.intType();
      }
      q.name = t->ident;
      q.loc = t->loc;
      next();
    }
    // The name of a specialization can use everything.
    if (is_specialization && named_types)
      named_types->clear();
  }
  const bool has_final =
      at(Tok::Identifier) && t->ident->name == "final" && (peek().is(Tok::LBrace) || peek().is(Tok::Colon));
  if (has_final)
    next();
  const bool is_definition = (at(Tok::LBrace) || at(Tok::Colon)) && !(spec.place && !*spec.place);
  if (!has_name && !is_definition) {
    fail(loc, std::string("declaration of anonymous ") +
                  (is_union   ? "union"
                   : is_class ? "class"
                              : "struct") +
                  " must be a definition");
    return types.intType();
  }
  spec.declares_type = true;
  spec.defines_type = is_definition;
  if (q.scope_type && !q.scope)
    return types.dependentName(q.scope_type, q.name, q.args);
  if (q.is_qualified && at(Tok::Semi) && !is_definition && !spec.is_friend && !is_specialization &&
      !spec.is_type_only &&
      !complain(loc, std::string("forward declaration of ") +
                         (is_union   ? "union"
                          : is_class ? "class"
                                     : "struct") +
                         " cannot have a nested name specifier"))
    return types.intType();
  Record *r = nullptr;
  if (q.has_args) {
    if (is_specialization)
      r = declareClassSpecialization(q, is_union, loc);
    else if (q.tmpl && q.tmpl->template_kind == Template::Alias) {
      fail(loc, "alias template '" + std::string(q.name->name) + "' cannot be referenced with the '" +
                    (is_union   ? "union"
                     : is_class ? "class"
                                : "struct") +
                    "' specifier");
      return types.intType();
    } else if (QualType type = typeOfTemplateId(*q.tmpl, q.args, q.loc); failed() || !type->isRecord())
      return failed() ? types.intType() : type;
    else
      r = type->record;
    if (failed() || !r)
      return types.intType();
    if (is_definition && !is_specialization) {
      fail(loc, "template specialization requires 'template<>'");
      return types.intType();
    }
  } else {
    DeclScope *scope = q.scope ? q.scope : names;
    // "template <> struct A<int>::B { }" replaces a member of an instance.
    if (q.scope && is_specialization && scope->kind == DeclScope::Class &&
        !completeRecord(*static_cast<Record *>(scope->owner)))
      return types.intType();
    const bool declares_here = is_definition || (at(Tok::Semi) && !spec.is_friend && !spec.is_type_only);
    const bool is_local_friend = spec.is_friend && !q.scope && !isBlockScope() && function &&
                                 names->kind == DeclScope::Class && static_cast<Record *>(names->owner)->is_local;
    Decl *d = nullptr;
    if (q.name) {
      if ((declares_here && isBlockScope() && !q.scope) || is_local_friend) {
        d = lookupInScope(q.name, /*is_tag=*/true);
      } else if (declares_here || q.scope) {
        d = typeAmong(q.scope && (scope->kind != DeclScope::Class || !declares_here) ? lookupInScopeOf(*scope, q.name)
                                                                                     : find(*scope, q.name));
        if (d && d->kind == DeclKind::Record && declares_here && !q.scope && find(*scope, q.name)->is_injected)
          d = nullptr;
      } else {
        auto *local = static_cast<Decl *>(q.name->tag);
        d = local && local->depth > hidden_depth ? local : lookupTag(q.name);
        // A friend is one of the nearest namespace, or of a block.
        const Decl *first = spec.is_friend && d ? lookupUnqualified(q.name) : nullptr;
        if (first && !first->is_injected && d->scope && d->scope != &enclosingNamespace() &&
            d->scope->kind == DeclScope::Namespace)
          d = typeAmong(find(enclosingNamespace(), q.name));
        // It may be hidden still.
        if (!d)
          for (Decl *o = find(enclosingNamespace(), q.name); o; o = o->next)
            if (o->kind == DeclKind::Record) {
              d = o;
              // Or a later declaration was read before.
              if (!o->is_hidden)
                o->order = std::min(o->order, order);
            }
      }
      if (!d && q.is_qualified) {
        fail(loc, std::string(is_union   ? "no union"
                              : is_class ? "no class"
                                         : "no struct") +
                      " named '" + std::string(q.name->name) + "' in " + print(*scope));
        return types.intType();
      }
      if (q.scope && !is_definition && !is_specialization && scope->kind == DeclScope::Class)
        noteNamedType(d, q.loc, static_cast<const Record *>(scope->owner));
    }
    if (declares_here && !q.scope && q.name && !checkTagName(q.name, loc))
      return types.intType();
    if (d) {
      if (d->type && !d->type->isRecord() && !d->type->is_dependent) {
        fail(loc,
             d->kind == DeclKind::Typedef && declares_here
                 ? "definition of type '" + std::string(q.name->name) + "' conflicts with typedef of the same name"
                 : "use of '" + std::string(q.name->name) + "' with tag type that does not match previous declaration");
        return types.intType();
      }
      if (d->type && !d->type->isRecord())
        return d->type;
      // "typedef struct S {...} S" with attributes hides the class.
      const bool is_hidden = d->type->record->name == q.name && d->type->record->scope == d->scope;
      if (d->kind != DeclKind::Record && !declares_here && !is_hidden) {
        fail(loc, "elaborated type refers to a typedef");
        return types.intType();
      }
      r = d->type->record;
      if (is_specialization && q.scope && is_definition && r->member_of && !r->is_complete)
        r->member_of = nullptr, r->definition_token = 0;
    }
    if (!r && declares_here && !checkShadow(q.name, loc))
      return types.intType();
    if (!r) {
      // A name that is only used belongs to the nearest namespace or block.
      const bool is_here = declares_here || (isBlockScope() && function);
      DeclScope *home = is_here ? names : &enclosingNamespace();
      const bool is_member = home->kind == DeclScope::Class;
      const auto known =
          std::ranges::find_if(local_friends, [&](auto &f) { return f.first->name == q.name && f.second == depth(); });
      if (known != local_friends.end() && (is_local_friend || isBlockScope())) {
        r = known->first;
        if (!is_local_friend)
          local_friends.erase(known);
      } else if (is_local_friend) {
        // It belongs to the block, which may declare it later.
        NamesGuard guard(*this);
        while (names->kind == DeclScope::Class)
          names = names->parent;
        names_depth = 0;
        r = createRecord(q.name, is_union, loc, names);
        local_friends.push_back({r, depth()});
      } else {
        r = createRecord(q.name, is_union, loc, home);
      }
      if (is_local_friend)
        return r->type;
      if (is_member && isInTemplate(static_cast<Record &>(*home->owner)))
        r->member_of = r;
      if (!q.name && !r->is_local)
        r->local_number = is_member ? static_cast<Record *>(home->owner)->num_unnamed++ : num_unnamed++;
      if (!q.name && r->is_local)
        r->local_number = nextLocalNumber(specialName("{unnamed}"));
      if (q.name) {
        const Access outer = access;
        // Not that of the name: the same tokens may be read again.
        if (!declares_here)
          r->order = order;
        if (is_here || (home == names && !isBlockScope())) {
          declareHere(r);
        } else {
          r->is_hidden = spec.is_friend;
          declare(r, *home);
          access = outer;
        }
      }
    } else if (r->is_hidden && !spec.is_friend) {
      r->is_hidden = false;
      r->order = position();
    }
  }
  if (is_definition)
    r->is_class_keyword = is_class;
  if (is_definition && !checkMayDefine(spec, r->type, loc))
    return r->type;
  if (!attrs.abi_tags.empty())
    r->abi_tags = attrs.abi_tags;
  r->is_not_instantiated |= attrs.is_not_instantiated;
  if (attrs.own_visibility && r->own_visibility && r->own_visibility != attrs.own_visibility && !is_specialization &&
      !complain(exclusive_loc, "visibility does not match previous declaration"))
    return r->type;
  if (attrs.visibility)
    r->visibility = attrs.visibility, r->own_visibility = attrs.own_visibility;
  if (!is_definition)
    return r->type;
  if (r->is_complete || r->is_being_defined || waiting_classes.contains(r)) {
    fail(loc, "redefinition of '" + std::string(r->name->name) + "'");
    return r->type;
  }
  if (is_union != r->is_union) {
    fail(loc, "use of '" + print(r->type) + "' with tag type that does not match previous declaration");
    return r->type;
  }
  r->is_final = has_final;
  if (q.name && !q.scope && !r->is_local && names->kind == DeclScope::Class && !isBlockScope() &&
      isInTemplate(static_cast<Record &>(*names->owner))) {
    // A member of an instance is only defined when something needs that.
    r->member_of = r;
    r->definition_token = key;
    skipClassBody();
    return r->type;
  }
  if (waiting_class.scope && waiting_class.key == key) {
    waiting_class.body = indexOf(t);
    waiting_classes.try_emplace(r, waiting_class);
    r->members.pending = &undefined_members;
    waiting_class.scope->pending->outline->entries[waiting_class.number].record = r;
    skipClassBody();
    return r->type;
  }
  // A definition outside of the class or namespace sees the names of that.
  NamesGuard guard(*this);
  if (q.scope)
    names = q.scope, names_depth = depth();
  const bool was_specialization = std::exchange(is_specialization, false);
  const bool was_single = std::exchange(is_single_linkage, false);
  const bool was_c = std::exchange(is_extern_c, false);
  defineRecord(*r, attrs);
  is_specialization = was_specialization, is_single_linkage = was_single, is_extern_c = was_c;
  return r->type;
}

//===----------------------------------------------------------------------===//
// Definitions
//===----------------------------------------------------------------------===//

// Whether the base that the tokens name depends on the arguments of a template around it. A typedef there counts, too.
bool Parser::isDependentBase(const Token *p, const Token *end) {
  for (; p != end; ++p) {
    if (!p->is(Tok::Identifier) || p[-1].is(Tok::ColonColon))
      continue;
    const Decl *d = findUnqualified(p->ident);
    if (d && !d->scope && d->kind == DeclKind::Record && isInTemplate(static_cast<const Record &>(*d)))
      return true;
    if (!d || !d->scope)
      continue;
    if (d->scope->kind == DeclScope::Template)
      return true;
    if (d->scope->kind == DeclScope::Class && isInTemplate(*static_cast<const Record *>(d->scope->owner)))
      return true;
  }
  return false;
}

void Parser::parseBases(Record &r, bool may_wait) {
  std::vector<BaseClass> bases;
  const bool is_in_template = isInTemplate(r);
  auto add_base = [&](QualType type, const Token *start, bool is_virtual, Access base_access, SourceLoc loc) {
    if (failed())
      return;
    if (!type || !type->isRecord())
      return fail(loc, "base specifier must name a class");
    if (type->record->is_union)
      return fail(loc, "unions cannot be base classes");
    if (may_wait ? !readNames(*type->record) : !completeRecord(*type->record))
      return failed() ? void() : fail(loc, "base class has incomplete type '" + print(type) + "'");
    if (type->record->is_final)
      return fail(loc, "base '" + print(type) + "' is marked 'final'");
    for (const BaseClass &b : bases)
      if (b.record == type->record)
        return fail(loc, "base class '" + print(type) + "' specified more than once as a direct base class");
    bases.push_back({type->record, is_virtual, base_access, 0, is_in_template && isDependentBase(start, t)});
  };
  if (r.is_union && !complain(t->loc, "unions cannot have base classes"))
    return;
  do {
    Attributes ignored;
    parseAttributes(ignored);
    const SourceLoc loc = t->loc;
    bool is_virtual = false;
    Access base_access = r.is_class_keyword ? Access::Private : Access::Public;
    for (;; next()) {
      if (at(Tok::Virtual))
        is_virtual = true;
      else if (at(Tok::Public))
        base_access = Access::Public;
      else if (at(Tok::Protected))
        base_access = Access::Protected;
      else if (at(Tok::Private))
        base_access = Access::Private;
      else
        break;
    }
    accept(Tok::Typename);
    if (!at(Tok::Identifier) && !at(Tok::ColonColon) && !at(Tok::Decltype))
      return fail(t->loc, "expected class name");
    const Token *start = t;
    auto read = [&] {
      // A namespace does not hide a class here.
      if (const Decl *d = at(Tok::Identifier) && !peek().is(Tok::ColonColon) ? findUnqualified(t->ident) : nullptr;
          d && d->kind == DeclKind::Namespace && d->scope && d->scope->parent)
        if (const Decl *type = typeAmong(lookupInScopeOf(*d->scope->parent, t->ident)))
          return next(), type->type;
      return parseTypeOfName(true);
    };
    if (forEachExpansion(start, [&] { add_base(read(), start, is_virtual, base_access, loc); }))
      continue;
    add_base(read(), start, is_virtual, base_access, loc);
  } while (!failed() && accept(Tok::Comma));
  r.bases = arena.copy(std::span<const BaseClass>(bases));
  for (const BaseClass &b : bases)
    r.has_hidden_base |= b.access != Access::Public || b.record->has_hidden_base;
}

// What lookups and the members that are read later need to know.
void Parser::noteMembers(ClassState &c) {
  Record &r = c.r;
  for (size_t i = 0; i != c.fields.size(); ++i) {
    c.fields[i]->index = i;
    // Without constructors a field may have the name of the class.
    if (r.name && c.fields[i]->name == r.name && r.members.findKnown(specialName("{ctor}")) &&
        !complain(c.fields[i]->loc, "member '" + std::string(r.name->name) + "' has the same name as its class"))
      return;
  }
  r.fields = arena.copy(std::span<Field *const>(c.fields));
  r.friends = arena.copy(std::span<const Decl *const>(c.friends));
  r.is_polymorphic =
      std::any_of(c.functions.begin(), c.functions.end(), [](const Function *f) { return f->is_virtual; }) ||
      std::any_of(r.bases.begin(), r.bases.end(), [](const BaseClass &b) { return b.record->is_polymorphic; });
}

// The parser is at the bases or the brace.
// `is_instance`: other classes have the same tokens.
// `may_wait`: this ends when the names of the members are known.
void Parser::defineRecord(Record &r, Attributes &attrs, bool is_instance, bool may_wait) {
  const SourceLoc loc = t->loc;
  const size_t first_function = functions_with_defaults.size(), first_field = fields_with_values.size();
  r.is_being_defined = true;
  if (accept(Tok::Colon)) {
    const AccessGuard access_guard(*this);
    parseBases(r, may_wait);
    const NamesGuard guard(*this, &r.members);
    checkNamedTypes(nullptr);
    if (!failed() && !at(Tok::LBrace))
      fail(t->loc, "expected '{' after base class list");
    if (failed())
      r.bases = {};
  }
  if (failed())
    return;
  ClassState c{r, {}, {}, {}, may_wait};
  [[maybe_unused]] const uint32_t body_depth = depth();
  NamesGuard guard(*this, &r.members);
  checkNamedTypes(nullptr);
  const AccessGuard access_guard(*this, /*is_known=*/true);
  access = r.is_class_keyword ? Access::Private : Access::Public;
  if (r.name) {
    auto *u = create<UsingDecl>(DeclKind::Using, loc, r.name, {});
    u->target = &r;
    u->is_injected = true;
    declare(u, r.members);
    u->access = Access::Public;
  }
  if (r.is_local && r.function && at(Tok::LBrace)) {
    if (std::vector<Decl *> found = namesOfBlocks(t, afterBracket(t), hidden_depth); !found.empty())
      block_names[&r] = std::move(found);
  }
  expect(Tok::LBrace);
  if (is_instance && !failed())
    parseOutlined(c);
  while (!failed() && !at(Tok::RBrace)) {
    if (at(Tok::Eof))
      return fail(t->loc, "expected '}'");
    Recovery recovery(*this);
    parseMember(c);
    if (failed())
      recovery.recover();
  }
  assert(failed() || body_depth == depth());
  expect(Tok::RBrace);
  while (atAttribute())
    parseAttributes(attrs, AttributePlaces::OnClass), may_wait = false;
  if (failed())
    return;
  noteMembers(c);
  // The others can have errors that only show when the class is complete.
  if (may_wait && !r.is_polymorphic && !c.may_be_large) {
    r.is_being_defined = false, r.has_names = true;
    unfinished_classes.emplace(&r, std::make_shared<UnfinishedClass>(std::move(c), loc, indexOf(t)));
    return;
  }
  if (c.may_wait)
    completeSubobjects(c);
  if (!failed())
    finishRecord(c, attrs, loc);
  if (failed())
    return;
  // The enclosing function is only visible now.
  if (r.is_local)
    for (Function *f : c.functions)
      if (f->body_token)
        parseBodyOf(*f);
  if (r.is_local)
    for (Decl *d : membersInOrder(r))
      if (auto &f = static_cast<Function &>(*d); d->kind == DeclKind::Function && !failed()) {
        if (f.body_token)
          parseBodyOf(f);
        else if (f.is_defaulted && f.special == SpecialMember::None && !f.is_deleted)
          comparesMembers(f);
      }
  // Later the names of the function are gone.
  if (r.is_local)
    checkUnreadInitializers(first_function, first_field, true);
}

//===----------------------------------------------------------------------===//
// Members that wait until a lookup finds their name
//===----------------------------------------------------------------------===//

// Whether a base has a virtual function with the name; these never wait.
static bool hasVirtual(const Record &r, const Identifier *name) {
  return std::any_of(r.bases.begin(), r.bases.end(), [&](const BaseClass &b) {
    if (!b.record->is_polymorphic)
      return false;
    for (const Decl *d = b.record->members.findKnown(name); d; d = d->next)
      if (d->kind == DeclKind::Function && static_cast<const Function *>(d)->is_virtual)
        return true;
    return hasVirtual(*b.record, name);
  });
}

// Whether layout, virtual tables and special members do not depend on it.
OutlineEntry::Waits Parser::waitsFor(const OutlineEntry &e) {
  if (!e.name || !e.end || e.is_friend || e.is_virtual || e.is_defaulted)
    return OutlineEntry::Never;
  switch (e.shape) {
  case OutlineEntry::Function:
    // No template is a special member.
    if (e.name == specialName("{ctor}") || e.name == specialName("operator="))
      return e.is_template && !e.is_deleted ? OutlineEntry::Always : OutlineEntry::Never;
    return OutlineEntry::IfNotVirtual;
  case OutlineEntry::Variable:
    return e.is_static || e.is_template ? OutlineEntry::Always : OutlineEntry::Never;
  case OutlineEntry::Class:
  case OutlineEntry::Typedef:
  case OutlineEntry::Alias:
    return OutlineEntry::Always;
  case OutlineEntry::UsingName:
    return OutlineEntry::IfNoBase;
  default:
    return OutlineEntry::Never;
  }
}

static bool mayWait(const Record &r, const OutlineEntry &e) {
  switch (e.waits) {
  case OutlineEntry::Never:
    return false;
  case OutlineEntry::Always:
    return true;
  case OutlineEntry::IfNotVirtual:
    return !hasVirtual(r, e.name);
  case OutlineEntry::IfNoBase:
    // The constructors of a base have its name.
    return std::none_of(r.bases.begin(), r.bases.end(), [&](const BaseClass &b) { return b.record->name == e.name; });
  }
  return false;
}

// The members of an instance; the parser is behind the brace.
void Parser::parseOutlined(ClassState &c) {
  const DeclScope &scope = c.r.members;
  const uint32_t close = t[-1].match;
  Outline &o = outlines[indexOf(t)];
  auto *pending = arena.create<PendingMembers>();
  pending->outline = &o;
  c.r.members.pending = pending;
  if (options.reads_all)
    outlined_scopes.push_back(&scope);
  const bool outer_order = std::exchange(is_in_order, true);
  for (uint32_t next = indexOf(t); next != close && !failed(); ++pending->num_passed) {
    const uint32_t i = pending->num_passed;
    // An instance inside of another one may have gone on.
    if (i == o.entries.size()) {
      OutlineEntry e = Outliner(tokens, identifiers).read(&tokens[next], c.r.name);
      e.access = i ? o.entries[i - 1].access : access;
      if (e.shape == OutlineEntry::AccessSpecifier)
        e.access = t->is(Tok::Public) ? Access::Public : t->is(Tok::Protected) ? Access::Protected : Access::Private;
      if (e.is_friend)
        e.name = nullptr;
      e.waits = waitsFor(e);
      o.add(e);
    }
    const OutlineEntry e = o.entries[i];
    access = e.access;
    if (e.shape != OutlineEntry::AccessSpecifier && !mayWait(c.r, e)) {
      markRead(*pending, i);
      Recovery recovery(*this);
      parseMember(c);
      if (failed()) {
        if (!e.end || !recovery.recover())
          break;
        t = &tokens[e.end];
      }
      endEntry(e);
      if (e.end && e.end != indexOf(t))
        return unsupported(tokens[e.token].loc, "member of a template with this form");
      o.entries[i].end = indexOf(t);
    } else {
      c.r.has_waiting_constructor |= e.is_constructor;
    }
    next = o.entries[i].end;
    t = &tokens[next];
  }
  is_in_order = outer_order;
}

// "template <...> int x{};" leaves the semicolon.
void Parser::endEntry(const OutlineEntry &e) {
  if (indexOf(t) + 1 == e.end)
    accept(Tok::Semi);
}

// Returns whether it was not read before.
bool Parser::markRead(PendingMembers &p, uint32_t number) {
  if (number / 64 >= p.done.size()) {
    std::vector<uint64_t> bits(p.done.begin(), p.done.end());
    bits.resize(std::max<size_t>(number / 64 + 1, p.outline->entries.size() / 64 + 1));
    p.done = arena.copy(std::span<const uint64_t>(bits));
  }
  const uint64_t bit = uint64_t(1) << number % 64;
  const bool is_new = !(p.done[number / 64] & bit);
  p.done[number / 64] |= bit;
  return is_new;
}

void Parser::readPending(const DeclScope &scope, const Identifier *id, size_t num_args, bool with_explicit) {
  PendingMembers &p = *scope.pending;
  if (&p == &undefined_members)
    return void(completeRecord(*static_cast<Record *>(scope.owner)));
  if (scope.kind == DeclScope::Namespace)
    return readWaiting(scope, id);
  const Outline &o = *p.outline;
  uint32_t next;
  for (uint32_t link = o.find(id); link && !failed(); link = next) {
    const uint32_t i = o.links[link - 1].entry;
    next = o.links[link - 1].next;
    const OutlineEntry &e = o.entries[i];
    if (i >= p.num_passed)
      break;
    if ((num_args != ~size_t(0) &&
         (num_args < e.min_args || (e.max_args != OutlineEntry::any_number && num_args > e.max_args))) ||
        (e.is_explicit && !with_explicit))
      continue;
    if (markRead(p, i))
      readEntry(scope, i);
    else if (p.isReading(i))
      break;
  }
}

// The declarations of a namespace that have the name.
void Parser::readWaiting(const DeclScope &scope, const Identifier *id) {
  if (!id->num_waiting)
    return;
  Outline &o = *scope.pending->outline;
  const uint32_t first = o.find(id);
  for (uint32_t link = first ? o.links[first - 1].unread : 0, next; link && !failed(); link = next) {
    const uint32_t i = o.links[link - 1].entry;
    if (o.entries[i].token >= read_limit)
      break;
    if (markRead(*scope.pending, i))
      readDeclaration(scope, i);
    // Something in the class has the name.
    Record *const r = o.entries[i].record;
    const bool needs_definition = r && r->name != id;
    if (needs_definition)
      completeRecord(*r);
    next = o.links[link - 1].next;
    if (uint32_t &unread = o.links[first - 1].unread; unread == link && (!needs_definition || r->is_complete))
      unread = next, --id->num_waiting;
  }
  // The namespace around an inline one may specialize its templates.
  if (scope.parent && scope.parent->pending && static_cast<const NamespaceDecl *>(scope.owner)->is_inline)
    readPending(*scope.parent, id);
}

void Parser::readAllPending(const DeclScope &scope, bool only_user) {
  if (scope.pending)
    for (uint32_t i = 0; i < scope.pending->num_passed && !failed(); ++i) {
      Recovery recovery(*this);
      if (only_user && diags.sources.isSystem(tokens[scope.pending->outline->entries[i].token].loc))
        continue;
      if (scope.pending->outline->entries[i].name && markRead(*scope.pending, i))
        scope.kind == DeclScope::Namespace ? readDeclaration(scope, i) : readEntry(scope, i);
      if (Record *r = scope.kind == DeclScope::Namespace ? scope.pending->outline->entries[i].record : nullptr)
        completeRecord(*r);
      if (failed())
        recovery.recover();
    }
  if (scope.kind == DeclScope::Class && !failed())
    completeRecord(*static_cast<Record *>(scope.owner));
}

void Parser::readEntry(const DeclScope &scope, uint32_t number) {
  const OutlineEntry e = scope.pending->outline->entries[number];
  Record &r = *static_cast<Record *>(scope.owner);
  InstantiationGuard guard(*this, e.token, &r.members, /*is_immediate=*/false);
  const uint32_t outer_visibility = std::exchange(visibility, r.visibility);
  access = e.access;
  is_in_order = true;
  ClassState c{r, {}, {}, {}};
  const PendingMembers::Reading reading{number, scope.pending->reading};
  scope.pending->reading = &reading;
  parseMember(c);
  endEntry(e);
  scope.pending->reading = reading.outer;
  visibility = outer_visibility;
  const bool has_virtual =
      std::any_of(c.functions.begin(), c.functions.end(), [](const Function *f) { return f->is_virtual; });
  if (!failed() &&
      (indexOf(t) != e.end || !scope.findKnown(e.name) || has_virtual || !c.fields.empty() || !c.friends.empty()))
    unsupported(tokens[e.token].loc, "member of a template with this form");
}

// Skips the default argument of a parameter or the initializer of a member, up to the comma or bracket behind it.
void Parser::skipInitializer() {
  while (!at(Tok::Eof)) {
    switch (t->kind) {
    case Tok::LParen:
    case Tok::LBracket:
    case Tok::LBrace:
      t = afterBracket(t);
      continue;
    case Tok::RParen:
    case Tok::RBracket:
    case Tok::RBrace:
    case Tok::Comma:
    case Tok::Semi:
      return;
    case Tok::Greater:
      if (is_greater_end)
        return;
      break;
    case Tok::GreaterGreater:
      if (is_greater_end)
        return;
      break;
    case Tok::Less:
      if (t[-1].is(Tok::Identifier) || isCastKeyword(t[-1].kind) || t[-1].is(Tok::RBracket))
        if (const Token *end = afterTemplateArgs(t, &is_half_read)) {
          t = end;
          continue;
        }
      break;
    default:
      break;
    }
    next();
  }
}

// The token behind the ">" for the "<" at `open`, or null if it is a comparison. `half`: the first half of ">>" is
// the end; the result is this token.
const Token *Parser::afterTemplateArgs(const Token *open, bool *half) {
  if (half)
    *half = false;
  if (open[-1].is(Tok::Identifier) && !open[-2].is(Tok::ColonColon) && !open[-2].is(Tok::Template) &&
      !open[-2].is(Tok::Dot) && !open[-2].is(Tok::Arrow)) {
    const bool outer = std::exchange(is_probing_names, true);
    Decl *d = findUnqualified(open[-1].ident);
    is_probing_names = outer;
    if (d && d->kind == DeclKind::Pack) {
      const auto &pack = static_cast<const PackDecl &>(*d);
      if (pack.is_variable)
        return nullptr;
      d = pack.elements.empty() ? nullptr : pack.elements[0];
    }
    if (d && !templateAmong(d))
      return nullptr;
  }
  int level = 0;
  for (const Token *p = open; !p->is(Tok::Eof); ++p) {
    switch (p->kind) {
    case Tok::Less:
      if (p == open || p[-1].is(Tok::Identifier) || p[-1].is(Tok::Greater) || p[-1].is(Tok::Template))
        ++level;
      break;
    case Tok::Greater:
      if (!--level)
        return p + 1;
      break;
    case Tok::GreaterGreater:
      level -= 2;
      if (level > 0)
        break;
      if (half)
        *half = level;
      return level ? p : p + 1;
    case Tok::LParen:
    case Tok::LBracket:
    case Tok::LBrace:
      p = afterBracket(p) - 1;
      break;
    case Tok::RParen:
    case Tok::RBracket:
    case Tok::RBrace:
    case Tok::Semi:
      return nullptr;
    default:
      break;
    }
  }
  return nullptr;
}

bool Parser::isCastKeyword(Tok k) {
  return k == Tok::StaticCast || k == Tok::ConstCast || k == Tok::ReinterpretCast || k == Tok::DynamicCast;
}

void Parser::addFriend(ClassState &c, const Decl *d) { c.friends.push_back(d); }

void Parser::parseMember(ClassState &c) {
  Record &r = c.r;
  switch (t->kind) {
  case Tok::Semi:
  case Tok::Extension:
    return next();
  case Tok::Public:
  case Tok::Protected:
  case Tok::Private:
    access = at(Tok::Public) ? Access::Public : at(Tok::Protected) ? Access::Protected : Access::Private;
    next();
    return expect(Tok::Colon);
  case Tok::Using:
    return parseUsing();
  case Tok::StaticAssert:
    parseStaticAssert();
    return;
  case Tok::Template:
    return r.is_local ? fail(t->loc, "templates cannot be declared inside of a local class") : parseTemplate(&c);
  case Tok::PragmaBegin:
    return parsePragma();
  default:
    break;
  }
  if (isGuide())
    return parseGuideHere();
  const Token *const start = t;
  const AccessGuard access_guard(*this, /*is_known=*/!at(Tok::Friend));
  DeclSpec spec;
  parseSpecifiers(spec);
  if (failed())
    return;
  if (at(Tok::Semi) && !checkEmptyDeclaration(spec))
    return;
  auto check_friend_list = [&] {
    return !start->is(Tok::LBracket) || !start[1].is(Tok::LBracket) ||
           complain(start->loc, "an attribute list cannot appear here");
  };
  if (spec.is_friend && (at(Tok::Semi) || at(Tok::Ellipsis))) {
    if (!check_friend_list())
      return;
    if (spec.type->isRecord())
      c.friends.push_back(spec.type->record);
    accept(Tok::Ellipsis);
    return expect(Tok::Semi);
  }
  if (at(Tok::Semi)) {
    next();
    if (spec.type->isRecord() && !spec.type->record->name && spec.defines_type) {
      Field *f = create<Field>(DeclKind::Field, spec.loc, nullptr, spec.type);
      const Record &own = *spec.type->record;
      const std::string kind = own.is_union ? "union" : own.is_class_keyword ? "class" : "struct";
      for (const Field *inner : own.fields)
        if (inner->access != Access::Public && inner->name &&
            !complain(inner->loc, "anonymous " + kind + " cannot contain a " +
                                      (inner->access == Access::Private ? "private" : "protected") + " data member"))
          return;
      for (Decl *first : own.members.table)
        for (Decl *d = first; d; d = d->next)
          if (d->kind == DeclKind::Function && !static_cast<Function *>(d)->is_implicit &&
              !complain(d->loc, "functions cannot be declared in an anonymous " + kind))
            return;
      f->is_anonymous = true;
      f->align = spec.attrs.align;
      f->access = access;
      f->scope = &r.members;
      c.fields.push_back(f);
      declareAnonymousMembers(*spec.type->record, NodeId::None, &r.members);
    }
    return;
  }
  do {
    Declarator d;
    d.loc = t->loc;
    parseAttributes(d.attrs);
    NamesGuard guard(*this);
    d.has_no_type = spec.is_implicit_int;
    d.is_static_member = spec.storage == Storage::Static;
    if (at(Tok::Colon))
      d.type = spec.type;
    else
      parseDeclarator(spec.type, d);
    if (failed() || !checkResult(d))
      return;
    if (isAbbreviated(d)) {
      names = &r.members;
      return parseAbbreviated(&c, start);
    }
    if (spec.is_friend) {
      if (!d.type->isFunction())
        return fail(d.loc, "friends can only be classes or functions");
      Function *f = declareFunctionCXX(spec, d);
      if (!f)
        return;
      if (!checkFriendFunction(d, *f, r) || (!at(Tok::LBrace) && !at(Tok::Equal) && !check_friend_list()))
        return;
      checkNamedTypes(f);
      c.friends.push_back(f->instance && f->instance->from ? static_cast<const Decl *>(f->instance->from) : f);
      // Its condition can name members.
      if (d.noexcept_token && f->noexcept_token == d.noexcept_token)
        f->body_scope = names;
      if (at(Tok::LBrace)) {
        f->is_inline = true;
        f->is_linkonce = f->linkage == Linkage::External;
        return beginBody(*f, d);
      }
      if (at(Tok::Equal))
        parseSpecialDefinition(*f);
      if (f->is_defaulted) {
        f->is_inline = true;
        f->is_linkonce = f->linkage == Linkage::External;
        f->body_scope = names;
      }
      continue;
    }
    if (spec.storage == Storage::Typedef) {
      if (at(Tok::Colon))
        return fail(d.loc, "typedef member '" + std::string(d.name ? d.name->name : "") + "' cannot be a bit-field");
      declareTypedef(spec, d);
      continue;
    }
    if (d.type->isFunction()) {
      if (d.type == spec.type && d.name && namesParameter(start))
        return fail(d.loc, "data member instantiated with function type '" + print(d.type) + "'");
      if (parseMemberFunction(c, spec, d))
        return;
      continue;
    }
    if (!checkSpecifiers(spec, d))
      return;
    if (spec.storage == Storage::Static)
      parseStaticMember(spec, d);
    else
      parseField(c, spec, d);
    if (at(Tok::Comma) && peek().is(Tok::LBracket) && peek(2).is(Tok::LBracket) &&
        !complain(peek().loc, "an attribute list cannot appear here"))
      return;
  } while (!failed() && accept(Tok::Comma));
  if (!failed() && !at(Tok::Semi) && t[-1].length != Token::long_text)
    return fail(t[-1].loc + t[-1].length, "expected ';' at end of declaration list");
  expect(Tok::Semi);
}

// Whether a parameter of a template around the parser is between `p` and it.
bool Parser::namesParameter(const Token *p) const {
  for (; p < t; ++p)
    for (const DeclScope *s = p->is(Tok::Identifier) ? names : nullptr; s; s = s->parent)
      if (s->kind == DeclScope::Template && s->findKnown(p->ident))
        return true;
  return false;
}

// Returns whether a body followed, which ends the declaration.
bool Parser::parseMemberFunction(ClassState &c, DeclSpec &spec, Declarator &d) {
  bool is_override = false, is_final = false;
  for (; at(Tok::Identifier); next()) {
    if (t->ident->name == "override")
      is_override = true;
    else if (t->ident->name == "final")
      is_final = true;
    else
      break;
  }
  if ((is_override || is_final) && atAttribute())
    parseAttributes(d.attrs);
  Function *f = checkShadow(d.name, d.loc) ? declareFunctionCXX(spec, d) : nullptr;
  if (!f)
    return true;
  f->is_override = is_override;
  f->is_final = is_final;
  f->is_virtual = spec.is_virtual;
  if (f->function_kind == FunctionKind::Destructor)
    c.r.destructor = f;
  if (!f->is_static_member)
    c.functions.push_back(f);
  // Whether it is virtual can depend on the bases, and "= 0" on that.
  findOverridden(*f);
  if (failed())
    return true;
  if (at(Tok::Equal)) {
    parseSpecialDefinition(*f);
    if (f->is_defaulted && !failed() && !checkDefaulted(*f, /*is_first=*/true))
      return true;
    f->is_inline |= f->is_defaulted || f->is_deleted;
    f->is_linkonce = f->is_inline && f->linkage == Linkage::External;
    return false;
  }
  if (at(Tok::LBrace) || at(Tok::Colon) || at(Tok::Try)) {
    f->is_inline = true;
    f->is_linkonce = f->linkage == Linkage::External;
    beginBody(*f, d);
    return true;
  }
  return false;
}

// A function with the signature of a virtual one of a base is virtual, too.
void Parser::findOverridden(Function &f) {
  if (f.is_static_member || f.function_kind == FunctionKind::Constructor || (f.instance && f.instance->from))
    return;
  bool overrides = false;
  auto visit = [&](auto &self, const Record &r) -> void {
    for (const BaseClass &b : r.bases) {
      const Decl *d =
          f.function_kind == FunctionKind::Destructor ? b.record->destructor : b.record->members.findKnown(f.name);
      bool is_found = false;
      for (; d && !is_found; d = f.function_kind == FunctionKind::Destructor ? nullptr : d->next) {
        if (d->kind != DeclKind::Function)
          continue;
        const auto &g = static_cast<const Function &>(*d);
        if (!g.is_virtual || !isSameSignature(f, g))
          continue;
        is_found = overrides = true;
        if (options.reads_all)
          overriders.push_back({&f, &g});
        if (g.is_final)
          return fail(f.loc, "declaration of '" + nameOf(f) + "' overrides a 'final' function");
        const QualType to = g.type.element(), from = f.type.element();
        if (f.function_kind != FunctionKind::Destructor && !isSame(from, to) && !f.has_deduced_result) {
          const bool is_pointer = from->kind == to->kind && (to->isPointer() || to->isReference());
          if (!is_pointer || !from.element()->isRecord() || !to.element()->isRecord() ||
              (from.element().quals() & ~to.element().quals()) ||
              (from.element()->record != to.element()->record && from.element()->record != f.parent &&
               !isBaseOf(to.element(), from.element()))) {
            const bool is_class = is_pointer && from.element()->isRecord() && to.element()->isRecord() &&
                                  from.element()->record != to.element()->record;
            if (is_class)
              return fail(f.loc, "return type of virtual function '" + nameOf(f) +
                                     "' is not covariant with the return type of the function it overrides ('" +
                                     print(from) + "' is not derived from '" + print(to) + "')");
            return fail(f.loc, "virtual function '" + nameOf(f) + "' has a different return type ('" + print(from) +
                                   "') than the function it overrides (which has return type '" + print(to) + "')");
          }
        }
      }
      if (!is_found)
        self(self, *b.record);
    }
  };
  if (!f.parent->bases.empty())
    visit(visit, *f.parent);
  if (overrides)
    f.is_virtual = true;
  if (f.is_virtual && f.requires_token && !complain(f.loc, "virtual function cannot have a requires clause"))
    return;
  if (overrides)
    return;
  if (f.is_override)
    fail(f.loc, f.is_virtual ? "'" + nameOf(f) + "' marked 'override' but does not override any member functions"
                             : "only virtual member functions can be marked 'override'");
  else if (f.is_final && !f.is_virtual)
    fail(f.loc, "only virtual member functions can be marked 'final'");
}

void Parser::parseStaticMember(DeclSpec &spec, Declarator &d) {
  Variable *v =
      checkShadow(d.name, d.loc) && checkStaticMember(spec, d, d.type) ? declareVariableCXX(spec, d) : nullptr;
  if (!v)
    return;
  v->is_static_member = true;
  const Record &r = *static_cast<const Record *>(names->owner);
  v->linkage = r.linkage;
  setThread(*v, spec);
  v->attrs.visibility = r.visibility;
  v->is_inline = spec.is_inline || (spec.is_constexpr && options.lang.standard >= LangOptions::CXX17);
  v->is_linkonce = v->is_inline && v->linkage == Linkage::External;
  if (at(Tok::Equal) || at(Tok::LBrace)) {
    v->init_token = indexOf(t);
    v->init_scope = names;
    if (options.reads_all)
      static_members_with_values.push_back(v);
    if (at(Tok::LBrace))
      t = afterBracket(t);
    else
      next(), skipInitializer();
    if (containsAuto(v->type) || (v->type->isArray() && v->type->is_unbounded))
      ensureInitializer(*v);
  } else if (v->is_inline) {
    // A constructor may do something.
    v->init_token = indexOf(t);
    v->init_scope = names;
  }
  // Its initializer runs even if nothing uses it.
  if (v->is_inline && !spec.is_constexpr && !(v->type.isConst() && v->type->isArithmetic()) && !isInTemplate(r))
    client.first_uses.push_back(v);
}

void Parser::parseField(ClassState &c, DeclSpec &spec, Declarator &d) {
  Record &r = c.r;
  QualType type = applyTypeAttributes(d.type, d.attrs, d.loc);
  if ((spec.is_constexpr || spec.is_consteval || spec.is_constinit) &&
      !complain(spec.loc, "non-static data member cannot be constexpr; did you intend to make it " +
                              std::string(at(Tok::Equal) || at(Tok::LBrace) ? "static?" : "const?")))
    return;
  if (spec.is_inline && !complain(spec.loc, "'inline' can only appear on functions and non-local variables"))
    return;
  Field *f = create<Field>(DeclKind::Field, d.loc, d.name, type);
  const uint32_t place = at(Tok::Colon) ? AttributePlaces::OnBitField : AttributePlaces::OnField;
  if (!checkPlace(spec.attrs, place) || !checkPlace(d.attrs, place))
    return;
  f->align = std::max(spec.attrs.align, d.attrs.align);
  if (!checkAlignas(spec.attrs, d.attrs, type))
    return;
  f->is_packed = spec.attrs.packed || d.attrs.packed;
  f->is_mutable = spec.is_mutable;
  f->is_no_unique_address = spec.attrs.no_unique_address || d.attrs.no_unique_address;
  if (accept(Tok::Colon)) {
    __int128 width = 0;
    NodeId n = parseConditionalExpression();
    if (!failed() && !typeOf(n)->isInteger() && !typeOf(n)->isEnum() && !typeOf(n)->isRecord())
      fail(locOf(n), "integral constant expression must have integral or unscoped enumeration type, not '" +
                         print(typeOf(n)) + "'");
    if (!failed() && !constantInteger(n, width))
      fail(d.loc, "the width of a bit-field is not an integer constant expression");
    parseAttributes(d.attrs);
    for (const Attributes *a : {&spec.attrs, &d.attrs})
      if (!rejectAlignas(*a, "cannot be applied to a bit-field"))
        return;
    f->align = std::max(f->align, d.attrs.align);
    f->is_packed |= d.attrs.packed;
    if (failed())
      return;
    f->is_bit_field = true;
    const std::string name = d.name ? "bit-field '" + std::string(d.name->name) + "'" : "anonymous bit-field";
    if (!type->isInteger())
      return fail(d.loc, name + " has non-integral type '" + print(type) + "'");
    if (width < 0)
      return fail(d.loc, name + " has negative width (" + std::to_string(int64_t(width)) + ")");
    if (!width && d.name)
      return fail(d.loc, "named " + name + " has zero width");
    if (width > UINT16_MAX)
      return fail(d.loc, name + " is too wide");
    f->bit_width = width;
  }
  if (at(Tok::Equal) || at(Tok::LBrace)) {
    if (!d.name)
      return fail(t->loc, "anonymous bit-field cannot have a default member initializer");
    if (containsAuto(type))
      return fail(d.loc, "'auto' not allowed in non-static struct member");
    f->init_token = indexOf(t);
    if (options.reads_all)
      fields_with_values.push_back(f);
    if (std::exchange(r.has_field_initializer, true) && r.is_union &&
        !complain(d.loc, "initializing multiple members of union"))
      return;
    if (at(Tok::LBrace))
      t = afterBracket(t);
    else
      next(), skipInitializer();
  }
  if (type->isArray() && type->is_unbounded) {
    if (!requireComplete(type.element(), d.loc))
      return;
    r.has_flexible_array = true;
  } else if (type->isFunction() || containsAuto(type) ||
             (!type->isReference() && !(c.may_wait ? readFieldType(c, type) : requireComplete(type, d.loc)))) {
    return failed()             ? void()
           : containsAuto(type) ? fail(d.loc, "'auto' not allowed in non-static struct member")
                                : failIncomplete(type, d.loc, "field");
  }
  if (!checkConcrete(type, d.loc, "field"))
    return;
  if (r.is_union && type->isReference())
    return fail(d.loc, "union member '" + std::string(d.name ? d.name->name : "") + "' has reference type '" +
                           print(type) + "'");
  if (!r.is_union && !c.fields.empty() && c.fields.back()->type->isArray() && c.fields.back()->type->is_unbounded &&
      c.fields.back()->name &&
      !complain(c.fields.back()->loc, "flexible array member '" + std::string(c.fields.back()->name->name) +
                                          "' with type '" + print(c.fields.back()->type) + "' is not at the end of " +
                                          (r.is_class_keyword ? "class" : "struct")))
    return;
  if (!checkShadow(d.name, d.loc))
    return;
  if (d.name) {
    for (Decl *o = find(r.members, d.name); o; o = o->next)
      if (!isTypeLikeDecl(o))
        return fail(d.loc, "duplicate member '" + std::string(d.name->name) + "'");
    declare(f, r.members);
  } else {
    f->access = access;
    f->scope = &r.members;
  }
  c.fields.push_back(f);
}

// Of a class that may wait. Whether the type of a field can be completed, as far as this can be an error.
bool Parser::readFieldType(ClassState &c, QualType type) {
  constexpr uint64_t large = 1ull << 32;
  const QualType element = elementOf(type);
  if (!element->isRecord()) {
    c.may_be_large |= type->isArray() && isComplete(type) && sizeOf(type) >= large;
    return isComplete(type);
  }
  // Without arrays of classes, only large fields make a class too large.
  if (type->isArray())
    return c.may_be_large = true, tryComplete(type);
  Record &r = *element->record;
  if (!readNames(r) || failed())
    return false;
  c.may_be_large |= r.is_complete && sizeOf(type) >= large;
  return true;
}

// `what`: "field" and the like, or null for a value.
bool Parser::checkConcrete(QualType type, SourceLoc loc, const char *what) {
  type = elementOf(type);
  if (!type->isRecord() || !type->record->is_abstract || type->record == initialized_base)
    return true;
  fail(loc, what ? std::string(what) + " type '" + print(type) + "' is an abstract class"
                 : "allocating an object of abstract class type '" + print(type) + "'");
  return false;
}

// The bases and members of the class are known, if they can be. An instantiation reads its template now.
bool Parser::readNames(Record &r) {
  if (r.is_complete || r.has_names || r.is_being_defined || !is_cxx)
    return r.is_complete || r.has_names;
  if (r.name && !failed()) {
    readDefinitionsOf(r.scope, r.name);
    if (r.is_complete || r.has_names || r.is_being_defined || defineWaiting(r))
      return r.is_complete || r.has_names;
  }
  if (r.instance || r.member_of)
    instantiateClass(r);
  return r.is_complete || r.has_names;
}

// Makes the class complete if it can be.
bool Parser::completeRecord(Record &r) {
  if (!r.is_complete && readNames(r) && r.has_names && !failed())
    finishWaiting(r);
  return r.is_complete;
}

// What the names of the members did not need of bases and fields.
void Parser::completeSubobjects(const ClassState &c) {
  for (const BaseClass &b : c.r.bases)
    if (!failed() && !completeRecord(*b.record) && !failed())
      fail(b.record->loc, "base class has incomplete type '" + print(b.record->type) + "'");
  for (const Field *f : c.fields) {
    if (failed())
      return;
    if (f->type->isReference() || (f->type->isArray() && f->type->is_unbounded))
      continue;
    if (!tryComplete(f->type))
      return failed() ? void() : failIncomplete(f->type, f->loc, "field");
    if (!checkConcrete(f->type, f->loc, "field"))
      return;
  }
}

void Parser::finishWaiting(Record &r) {
  const auto it = unfinished_classes.find(&r);
  const std::shared_ptr<UnfinishedClass> u = std::move(it->second);
  unfinished_classes.erase(it);
  r.has_names = false, r.is_being_defined = true;
  InstantiationGuard guard(*this, u->token, &r.members, /*is_immediate=*/false);
  const uint32_t outer_visibility = std::exchange(visibility, r.visibility);
  completeSubobjects(u->state);
  if (!failed())
    finishRecord(u->state, {}, u->loc);
  visibility = outer_visibility;
}

//===----------------------------------------------------------------------===//
// Properties of a class
//===----------------------------------------------------------------------===//

// Calls `fn` for the class of each base and field, with the access to it and whether a const object has it.
// An assignment does not go to virtual bases of the bases.
template <class Fn> static void visitSubobjects(const Record &r, SpecialMember kind, Fn fn) {
  // The virtual bases of an abstract class are left to the classes derived from it.
  const bool has_virtual = !r.is_abstract || assigns(kind);
  for (const BaseClass &b : r.bases)
    if (!b.is_virtual || has_virtual)
      fn(*b.record, nullptr, false);
  for (const VirtualBase &b : r.virtual_bases)
    if (!assigns(kind) && has_virtual &&
        std::none_of(r.bases.begin(), r.bases.end(), [&](const BaseClass &d) { return d.record == b.record; }))
      fn(*b.record, nullptr, false);
  for (const Field *f : r.fields)
    if (QualType type = elementOf(f->type); type->isRecord())
      fn(*type->record, f, f->is_mutable);
}

// The function of a class that copies or creates an object as `kind` says, without a full resolution.
// `on_const`: what is assigned to is const.
const Function *Parser::selectSpecial(const Record &r, SpecialMember kind, bool is_const, bool on_const) {
  if (kind == SpecialMember::Destructor)
    return r.destructor;
  const bool is_assignment = assigns(kind);
  const Function *copy = nullptr, *exact = nullptr;
  bool is_ambiguous = false;
  auto quals_of = [](const Function &f) {
    const QualType p = f.type->params[0];
    return p->isReference() ? p.element().quals() : 0;
  };
  for (Decl *d = r.members.findKnown(specialName(is_assignment ? "operator=" : "{ctor}")); d; d = d->next) {
    if (d->kind != DeclKind::Function)
      continue;
    const Function *f = static_cast<Function *>(d);
    if (bool(f->type->method_quals & QualType::Const) != on_const || !satisfiesConstraints(*f))
      continue;
    // Constraints make a function the better one.
    if (f->special == kind && kind != SpecialMember::CopyConstructor && kind != SpecialMember::CopyAssignment) {
      if (!exact || exact->inherited || (f->requires_token && !f->inherited))
        exact = f;
      continue;
    }
    const bool is_copy = f->special == (is_assignment ? SpecialMember::CopyAssignment : SpecialMember::CopyConstructor);
    if (kind == SpecialMember::DefaultConstructor || !is_copy)
      continue;
    const QualType p = f->type->params[0];
    const bool takes_const = !p->isReference() || p.element().isConst();
    if ((is_const || kind == SpecialMember::MoveConstructor || kind == SpecialMember::MoveAssignment) && !takes_const)
      continue;
    // The one with fewer qualifiers is better.
    const unsigned own = quals_of(*f), other = copy ? quals_of(*copy) : own;
    const bool is_better = !copy || f->requires_token || (own != other && !(own & ~other));
    is_ambiguous = !is_better && (other & ~own);
    if (is_better)
      copy = f;
  }
  if (is_assignment && !on_const && !exact && !copy)
    return selectSpecial(r, kind, is_const, true);
  std::vector<Decl *> templates;
  if (kind == SpecialMember::DefaultConstructor && !exact) {
    constructorsOf(r, 0, /*with_explicit=*/true, templates);
    std::erase_if(templates, [](const Decl *d) { return d->kind != DeclKind::Template; });
  }
  if (!templates.empty() && !failed()) {
    // A template with default arguments makes default constructors too, but none that copies.
    std::vector<Candidate> candidates;
    addCandidates(templates, NodeId::None, {}, {}, /*with_explicit=*/true, candidates);
    bool is_ambiguous;
    if (const Candidate *best = candidates.empty() ? nullptr : bestCandidate(candidates, is_ambiguous))
      return best->function;
  }
  return exact ? exact : is_ambiguous ? nullptr : copy;
}

static bool isTopVolatile(QualType t) {
  while (t->isArray() && !t.isVolatile())
    t = t.element();
  return t.isVolatile();
}

// Whether a volatile object can be copied, or assigned to another one.
bool Parser::takesVolatile(const Record &r, bool is_assignment) {
  for (Decl *d = r.members.findKnown(specialName(is_assignment ? "operator=" : "{ctor}")); d; d = d->next)
    if (const auto *f = static_cast<Function *>(d);
        d->kind == DeclKind::Function && f->special != SpecialMember::None && !f->type->params.empty() &&
        (!is_assignment || (f->type->method_quals & QualType::Volatile)) &&
        (!f->type->params[0]->isReference() || f->type->params[0].element().isVolatile()))
      return true;
  return false;
}

bool Parser::isAccessibleFrom(const Function &f, const Record &r, const Field *field) {
  if (f.access == Access::Public)
    return true;
  if (!field && f.access == Access::Protected)
    return true;
  const Record &owner = *f.parent;
  if (&owner == &r || std::find(owner.friends.begin(), owner.friends.end(), &r) != owner.friends.end())
    return true;
  for (const DeclScope *s = r.members.parent; s; s = s->parent)
    if (s->owner == &owner)
      return true;
  return r.instance && r.instance->from &&
         std::find(owner.friends.begin(), owner.friends.end(), r.instance->from) != owner.friends.end();
}

// Sets what a defaulted or deleted function does and whether it can exist.
void Parser::finishDefaulted(Function &f) {
  if (f.special == SpecialMember::None || !(f.is_defaulted || f.is_deleted))
    return;
  Record &r = *f.parent;
  const SpecialMember kind = f.special;
  const bool is_copy = kind == SpecialMember::CopyConstructor || kind == SpecialMember::CopyAssignment;
  const bool is_move = kind == SpecialMember::MoveConstructor || kind == SpecialMember::MoveAssignment;
  const bool is_assignment = assigns(kind);
  const bool is_const = is_copy && f.type->params[0]->isReference() && f.type->params[0].element().isConst();
  bool is_trivial = !r.is_dynamic || (kind == SpecialMember::Destructor && !f.is_virtual), is_deleted = false;
  if ((!r.virtual_bases.empty() && kind != SpecialMember::Destructor) || f.type->is_variadic ||
      (is_copy && f.type->params[0].element().isVolatile()))
    is_trivial = false;
  bool is_constexpr = r.virtual_bases.empty();
  // Before C++20 a constexpr constructor initializes everything.
  const bool needs_values = kind == SpecialMember::DefaultConstructor && options.lang.standard < LangOptions::CXX20;
  // What can throw is looked at when somebody asks: a default initializer or the operand of noexcept need not even fit.
  bool throws = false, is_open = kind == SpecialMember::DefaultConstructor && r.has_field_initializer;
  visitSubobjects(r, kind, [&](const Record &m, const Field *field, bool is_mutable) {
    if (kind == SpecialMember::DefaultConstructor && field &&
        (field->init_token || (r.is_union && field->is_anonymous && m.has_field_initializer))) {
      is_trivial = false;
      return;
    }
    // The assignments of a lambda are deleted, but are still trivial with a const or a deleted part.
    const bool is_lambda_assignment = is_assignment && r.is_lambda;
    const bool on_const = is_assignment && field && isTopConst(field->type) && !is_lambda_assignment;
    // The implicit functions of the class of the part do not take volatile objects.
    if (field && (is_copy || is_move) && !field->is_anonymous && isTopVolatile(field->type) &&
        !takesVolatile(m, is_assignment)) {
      is_deleted = true;
      return;
    }
    const Function *g = selectSpecial(m, kind, is_const && !is_mutable, on_const);
    const bool is_variant = r.is_union && field;
    const bool has_trivial = m.trivial_members & bitOf(kind);
    is_trivial &= kind == SpecialMember::DefaultConstructor || kind == SpecialMember::Destructor
                      ? has_trivial
                      : (is_const && !is_mutable && has_trivial) ||
                            (g && (g->is_trivial || (is_lambda_assignment && g->is_deleted)));
    if (g && !g->type.isNoexcept() && !g->attrs.nothrow) {
      const bool is_unknown = g->noexcept_token || (g->is_defaulted && !g->is_exception_known);
      (is_unknown ? is_open : throws) = true;
    }
    if ((!g || is_mutable) && is_const && f.is_defaulted && !f.is_implicit &&
        options.lang.standard < LangOptions::CXX20 && !selectSpecial(m, kind, true) && selectSpecial(m, kind, false) &&
        !std::exchange(is_deleted, true) &&
        !complain(f.loc, std::string("the parameter for this explicitly-defaulted copy ") +
                             (is_assignment ? "assignment operator" : "constructor") +
                             " is const, but a member or base requires it to be non-const"))
      return;
    if (!g || g->is_deleted || !isAccessibleFrom(*g, r, field) || (is_variant && !g->is_trivial)) {
      if (!(is_variant && g && kind == SpecialMember::DefaultConstructor && r.has_field_initializer))
        is_deleted = true;
      return;
    }
    is_constexpr &= g->is_constexpr || (g->is_trivial && !needs_values);
    // A constructor destroys what it has built when a later part throws.
    if (kind != SpecialMember::Destructor && !is_assignment && !(is_variant))
      if (!m.destructor || m.destructor->is_deleted || !isAccessibleFrom(*m.destructor, r, field))
        is_deleted = true;
  });
  for (const Field *field : r.fields) {
    const QualType type = elementOf(field->type);
    if (kind == SpecialMember::DefaultConstructor) {
      if (field->init_token) {
        is_trivial = false;
        continue;
      }
      is_constexpr &= !needs_values || r.is_union || type->isRecord();
      if (type->isReference())
        is_deleted = true;
      if (isTopConst(field->type) && !r.is_union && !hasDefaultValue(type) && !field->is_anonymous)
        is_deleted = true;
    }
    if (is_assignment && !type->isRecord() && (type->isReference() || isTopConst(field->type)))
      is_deleted = true;
    if (is_copy && type->kind == TypeKind::RValueReference)
      is_deleted = true;
  }
  f.is_trivial = is_trivial && !(kind == SpecialMember::Destructor && f.is_virtual);
  if (!f.is_defaulted)
    return;
  f.is_deleted |= is_deleted;
  if (kind == SpecialMember::DefaultConstructor && !is_deleted && r.is_union && !r.has_field_initializer)
    is_constexpr = options.lang.standard >= LangOptions::CXX20;
  f.is_constexpr |= is_constexpr && !is_deleted;
  if (!f.type.isNoexcept() && !f.noexcept_token && !f.is_exception_known && (throws || !is_open)) {
    f.is_exception_known = true;
    if (!throws)
      f.type = types.method(f.type, f.type->method_quals, f.type->ref_qualifier, true);
  }
  if (is_move && is_deleted)
    f.is_hidden = true;
}

// The first declaration, in the class, says what it can throw. For others it is a function like any other.
void Parser::finishDefaultedLater(Function &f, SourceLoc loc) {
  f.is_exception_known |=
      f.special != SpecialMember::None && f.special != SpecialMember::Destructor && !f.noexcept_token;
  const bool was_constexpr = f.is_constexpr;
  finishDefaulted(f);
  f.is_trivial = false, f.is_constexpr = was_constexpr;
  if (f.is_deleted && !failed())
    complain(loc, "defaulting this " + nameOf(f.special) + " would delete it after its first declaration");
}

Function *Parser::declareImplicit(Record &r, SpecialMember kind, bool is_const) {
  const bool is_destructor = kind == SpecialMember::Destructor;
  const bool is_assignment = assigns(kind);
  std::vector<QualType> params;
  if (!is_destructor && kind != SpecialMember::DefaultConstructor) {
    const bool is_move = kind == SpecialMember::MoveConstructor || kind == SpecialMember::MoveAssignment;
    params.push_back(types.referenceTo(is_const ? r.type.with(QualType::Const) : r.type, is_move));
  }
  const QualType result = is_assignment ? types.referenceTo(r.type, false) : types.voidType();
  DeclSpec spec;
  Declarator d;
  d.name = specialName(is_destructor ? "~" : is_assignment ? "operator=" : "{ctor}");
  d.loc = r.loc;
  d.type = types.function(result, params, true, false);
  d.id = std::make_unique<QualifiedName>();
  d.id->function_kind = is_destructor   ? FunctionKind::Destructor
                        : is_assignment ? FunctionKind::Operator
                                        : FunctionKind::Constructor;
  d.id->op = is_assignment ? Tok::Equal : Tok::Eof;
  for (QualType p : params) {
    Variable *v = createLocal(p, specialName("{other}"), r.loc);
    v->is_parameter = true;
    d.params.push_back(v);
  }
  Function *f = createFunction(spec, d, r.members);
  f->is_implicit = f->is_defaulted = f->is_defined = f->is_inline = f->has_inline_keyword = true;
  f->is_linkonce = f->linkage == Linkage::External;
  f->special = kind;
  f->order = 1;
  const Access outer = std::exchange(access, Access::Public);
  declare(f, r.members);
  access = outer;
  if (is_destructor) {
    r.destructor = f;
    findOverridden(*f);
  }
  return f;
}

void Parser::declareImplicitMembers(ClassState &c) {
  Record &r = c.r;
  // One of several destructors is that of the class.
  if (r.destructor)
    for (Decl *d = find(r.members, r.destructor->name); d; d = d->next)
      if (auto *f = static_cast<Function *>(d); f != r.destructor && satisfiesConstraints(*f))
        if (!satisfiesConstraints(*r.destructor) || compareConstraints(*f, *r.destructor) > 0)
          r.destructor = f;
  if (r.destructor && r.destructor->requires_token) {
    if (!satisfiesConstraints(*r.destructor)) {
      complain(r.loc, "no viable destructor found for class '" + print(r.type) + "'");
      r.destructor = nullptr;
    } else {
      for (Decl *d = find(r.members, r.destructor->name); d; d = d->next)
        if (auto *f = static_cast<Function *>(d);
            f != r.destructor && satisfiesConstraints(*f) && compareConstraints(*r.destructor, *f) <= 0)
          complain(r.loc, "destructor of class '" + print(r.type) + "' is ambiguous");
    }
    if (failed())
      return;
  }
  Function *const destructor = r.destructor ? nullptr : declareImplicit(r, SpecialMember::Destructor, false);
  bool has_constructor = r.has_user_constructor, has_copy = false, has_move = false, has_copy_assignment = false,
       has_move_assignment = false;
  for (Decl *d = r.members.findKnown(specialName("{ctor}")); d; d = d->next) {
    has_constructor |= d->kind != DeclKind::Using;
    if (d->kind != DeclKind::Function || static_cast<Function *>(d)->inherited)
      continue;
    has_copy |= static_cast<Function *>(d)->special == SpecialMember::CopyConstructor;
    has_move |= static_cast<Function *>(d)->special == SpecialMember::MoveConstructor;
  }
  if (const Decl *d = r.members.findKnown(specialName("{ctor}"));
      d && !has_copy && !has_move && !r.has_waiting_constructor) {
    // Inherited constructors do not count.
    has_constructor = false;
    for (; d; d = d->next)
      has_constructor |= d->kind == DeclKind::Template ? !static_cast<const Template *>(d)->inherited
                                                       : !static_cast<const Function *>(d)->inherited;
  }
  for (Decl *d = r.members.findKnown(specialName("operator=")); d; d = d->next)
    if (d->kind == DeclKind::Function) {
      has_copy_assignment |= static_cast<Function *>(d)->special == SpecialMember::CopyAssignment;
      has_move_assignment |= static_cast<Function *>(d)->special == SpecialMember::MoveAssignment;
    }
  const bool has_destructor = !r.destructor->is_implicit;
  // Whether each part can be copied from a const object.
  auto takes_const = [&](SpecialMember kind) {
    bool result = true;
    visitSubobjects(r, kind, [&](const Record &m, const Field *, bool) {
      if (!selectSpecial(m, kind, true) && selectSpecial(m, kind, false))
        result = false;
    });
    return result;
  };
  auto add_virtual = [&](Function *f) {
    if (!r.bases.empty())
      findOverridden(*f);
    if (f->is_virtual)
      c.functions.push_back(f);
  };
  // Since C++20 a lambda that captures nothing is like other classes.
  const bool is_plain_lambda = r.is_lambda && !r.has_capture && options.lang.standard >= LangOptions::CXX20;
  if (!has_constructor && (!r.is_lambda || is_plain_lambda))
    declareImplicit(r, SpecialMember::DefaultConstructor, false);
  const bool is_cxx11 = options.lang.standard >= LangOptions::CXX11;
  std::vector<Function *> equal;
  if (options.lang.standard >= LangOptions::CXX20)
    equal = declareImplicitEqual(r, c.friends);
  if (!has_copy) {
    Function *f = declareImplicit(r, SpecialMember::CopyConstructor, takes_const(SpecialMember::CopyConstructor));
    f->is_deleted = has_move || has_move_assignment;
  }
  if (!has_copy_assignment) {
    Function *f = declareImplicit(r, SpecialMember::CopyAssignment, takes_const(SpecialMember::CopyAssignment));
    f->is_deleted = has_move || has_move_assignment || (r.is_lambda && !is_plain_lambda);
    add_virtual(f);
  }
  if (is_cxx11 && !has_copy && !has_move && !has_copy_assignment && !has_move_assignment && !has_destructor) {
    declareImplicit(r, SpecialMember::MoveConstructor, false);
    Function *f = declareImplicit(r, SpecialMember::MoveAssignment, false);
    f->is_deleted = r.is_lambda && !is_plain_lambda;
    add_virtual(f);
  }
  // The order of the ABI for the virtual table: assignments, destructor, ==.
  if (destructor)
    c.functions.push_back(destructor);
  for (Function *f : equal)
    add_virtual(f);
}

// Whether other fields may be where it is.
static bool hasNoSize(const Field &f) {
  return f.is_no_unique_address && f.type->isRecord() && f.type->record->is_empty;
}

// Whether `x` or the class of an object at its beginning is a base of `r`: these two have different addresses.
static bool isBaseAtBeginning(const Record &r, const Record &x) {
  if (isDerivedFrom(r, x))
    return true;
  for (const Field *f : x.fields) {
    if (const QualType type = elementOf(f->type); type->isRecord() && isBaseAtBeginning(r, *type->record))
      return true;
    if (!x.is_union && !hasNoSize(*f))
      return false;
  }
  return !x.bases.empty() && std::any_of(x.bases.begin(), x.bases.end(), [&](const BaseClass &b) {
    return !b.record->is_empty && isBaseAtBeginning(r, *b.record);
  });
}

// Whether the class or a base has a member that is no bit-field. It can be empty then, too.
static bool hasObjects(const Record &r) {
  return std::any_of(r.fields.begin(), r.fields.end(), [](const Field *f) { return !f->is_bit_field; }) ||
         std::any_of(r.bases.begin(), r.bases.end(), [](const BaseClass &b) { return hasObjects(*b.record); });
}

void Parser::finishRecord(ClassState &c, const Attributes &attrs, SourceLoc loc) {
  Record &r = c.r;
  bool has_virtual = false;
  for (Function *f : c.functions) {
    has_virtual |= f->is_virtual;
    r.has_user_constructor |= f->function_kind == FunctionKind::Constructor;
  }
  std::vector<VirtualBase> virtual_bases;
  auto add_virtual = [&](Record *b) {
    if (std::none_of(virtual_bases.begin(), virtual_bases.end(), [&](const VirtualBase &v) { return v.record == b; }))
      virtual_bases.push_back({b, 0, 0});
  };
  r.is_empty = true;
  r.is_polymorphic = r.is_dynamic = has_virtual;
  const Record *first_with_fields = nullptr;
  for (const BaseClass &b : r.bases) {
    for (const VirtualBase &v : b.record->virtual_bases)
      add_virtual(v.record);
    if (b.is_virtual)
      add_virtual(b.record);
    r.is_empty &= b.record->is_empty && !b.is_virtual;
    r.is_polymorphic |= b.record->is_polymorphic;
    r.is_dynamic |= b.record->is_dynamic || b.is_virtual;
    r.has_reference_field |= b.record->has_reference_field;
    r.has_mutable_field |= b.record->has_mutable_field;
    r.is_standard_layout &= b.record->is_standard_layout && !b.is_virtual;
    if (!b.record->is_empty || hasObjects(*b.record)) {
      r.is_standard_layout &= !first_with_fields;
      first_with_fields = b.record;
    }
  }
  r.virtual_bases = arena.copy(std::span<const VirtualBase>(virtual_bases));
  r.is_dynamic |= !virtual_bases.empty();
  r.is_empty &= !r.is_dynamic;
  auto is_users = [](const Function &f) { return !f.is_defaulted && !f.is_deleted; };
  r.is_pod = r.bases.empty() && !r.is_dynamic && !r.has_field_initializer && !(r.destructor && is_users(*r.destructor));
  bool has_nonpublic = false;
  for (const Field *f : r.fields) {
    const QualType type = elementOf(f->type);
    const bool has_no_size = f->is_bit_field ? !f->bit_width : hasNoSize(*f);
    if (!has_no_size)
      r.is_empty = false;
    has_nonpublic |= f->access != Access::Public;
    r.is_standard_layout &= f->access == r.fields[0]->access;
    r.has_mutable_field |= f->is_mutable;
    r.has_reference_field |= type->isReference();
    r.has_const_field |= isTopConst(f->type);
    if (type->isReference())
      r.is_pod = r.is_standard_layout = false;
    if (type->isRecord()) {
      r.is_pod &= type->record->is_pod;
      r.is_standard_layout &= type->record->is_standard_layout;
      if (r.is_standard_layout && !r.bases.empty() && (r.is_union || f == r.fields[0] || has_no_size))
        r.is_standard_layout = !isBaseAtBeginning(r, *type->record);
      r.has_mutable_field |= type->record->has_mutable_field;
      r.has_reference_field |= type->record->has_reference_field && f->is_anonymous;
    }
  }
  if (first_with_fields && !r.fields.empty())
    r.is_standard_layout = false;
  r.is_standard_layout &= !r.is_dynamic;

  // Without the user's constructors a list initializes the members.
  const bool is_cxx20 = options.lang.standard >= LangOptions::CXX20,
             is_cxx17 = options.lang.standard >= LangOptions::CXX17;
  bool has_user_provided_constructor = r.has_waiting_constructor, has_inherited_constructor = false;
  r.has_user_constructor |= r.has_waiting_constructor;
  r.is_pod &= !r.has_waiting_constructor;
  for (const Decl *d = r.members.findKnown(specialName("{ctor}")); d; d = d->next) {
    if (d->kind == DeclKind::Template) {
      const Function *f = static_cast<const Template *>(d)->function;
      const bool is_deleted = f && f->is_deleted;
      r.has_user_constructor = true;
      has_user_provided_constructor |= !is_deleted || (is_cxx17 && f->is_explicit);
      r.is_pod &= is_deleted;
    } else if (d->kind == DeclKind::Function) {
      const auto &f = *static_cast<const Function *>(d);
      has_user_provided_constructor |= is_users(f) || (is_cxx17 && f.is_explicit);
      r.is_pod &= !is_users(f);
      has_inherited_constructor |= f.inherited != nullptr;
    }
  }
  for (const Decl *d = r.members.findKnown(specialName("operator=")); d; d = d->next)
    if (d->kind == DeclKind::Function)
      if (const auto &f = *static_cast<const Function *>(d); f.special == SpecialMember::CopyAssignment)
        r.is_pod &= !is_users(f);
  r.is_aggregate = !(is_cxx20 ? r.has_user_constructor : has_user_provided_constructor) && !has_inherited_constructor &&
                   !has_nonpublic && !has_virtual && !r.is_lambda && !r.is_polymorphic;
  for (const BaseClass &b : r.bases)
    r.is_aggregate &= is_cxx17 && !b.is_virtual && b.access == Access::Public;
  if (options.lang.standard == LangOptions::CXX11 && r.has_field_initializer)
    r.is_aggregate = false;

  declareImplicitMembers(c);
  if (failed())
    return;
  // Destructors come first: the constructors look at them.
  if (Function *f = r.destructor) {
    if (!f->type.isNoexcept() && !f->noexcept_token && !f->is_exception_known && !f->is_defaulted &&
        options.lang.standard >= LangOptions::CXX11) {
      bool throws = false;
      visitSubobjects(r, SpecialMember::Destructor, [&](const Record &m, const Field *, bool) {
        throws |= m.destructor && !isNoexcept(*m.destructor);
      });
      if (!throws)
        f->type = types.method(f->type, 0, 0, true);
    }
    finishDefaulted(*f);
  }
  r.has_trivial_destructor = r.destructor->is_trivial && !r.destructor->is_deleted;
  r.trivial_members = r.nontrivial_members = 0;
  auto count = [&](const Function &f) {
    (f.is_trivial ? r.trivial_members : r.nontrivial_members) |= bitOf(f.special);
  };
  count(*r.destructor);
  bool can_copy = false, is_copy_trivial = true;
  std::vector<const Function *> special;
  for (const char *name : {"{ctor}", "operator="})
    for (Decl *d = r.members.findKnown(specialName(name)); d; d = d->next) {
      if (d->kind != DeclKind::Function)
        continue;
      auto &f = static_cast<Function &>(*d);
      finishDefaulted(f);
      r.has_constexpr_constructor |= f.is_constexpr && f.function_kind == FunctionKind::Constructor &&
                                     f.special != SpecialMember::CopyConstructor &&
                                     f.special != SpecialMember::MoveConstructor;
      if (f.special != SpecialMember::None)
        special.push_back(&f);
    }
  for (const Function *f : special) {
    // Only those count that constraints do not remove.
    if (f->requires_token ? !satisfiesConstraints(*f)
                          : std::any_of(special.begin(), special.end(), [&](const Function *g) {
                              return g->requires_token && g->special == f->special && isSameSignature(*g, *f) &&
                                     satisfiesConstraints(*g);
                            }))
      continue;
    count(*f);
    if (f->special == SpecialMember::CopyConstructor || f->special == SpecialMember::MoveConstructor)
      can_copy |= !f->is_deleted, is_copy_trivial &= f->is_deleted || f->is_trivial;
  }
  auto is_trivial = [&](SpecialMember kind) {
    return (r.trivial_members & bitOf(kind)) && !(r.nontrivial_members & bitOf(kind));
  };
  r.has_trivial_default_constructor = std::any_of(special.begin(), special.end(), [](const Function *f) {
    return f->special == SpecialMember::DefaultConstructor && f->is_trivial && !f->is_deleted;
  });
  r.is_passed_as_bytes = can_copy && is_copy_trivial && (r.destructor->is_trivial || r.destructor->is_deleted);
  r.has_trivial_copy = can_copy && is_copy_trivial;
  if (attrs.trivial_abi)
    return unsupported(loc, "attribute 'trivial_abi'");
  r.is_trivially_copyable =
      is_trivial(SpecialMember::Destructor) &&
      !(r.nontrivial_members & (bitOf(SpecialMember::CopyConstructor) | bitOf(SpecialMember::MoveConstructor) |
                                bitOf(SpecialMember::CopyAssignment) | bitOf(SpecialMember::MoveAssignment)));
  r.is_pod &= !has_nonpublic && !r.is_lambda;

  if (!layOut(r, attrs.align, attrs.packed, pack, /*is_cxx=*/true, options.target))
    return fail(loc, "'" + print(r.type) + "' is too large");
  if (!checkAlignas(attrs, attrs, r.type, r.align))
    return;
  r.is_transparent_union = attrs.transparent_union && r.is_union;
  r.may_alias = attrs.may_alias;
  std::vector<Function *> virtual_functions;
  for (Function *f : c.functions)
    if (f->is_virtual && !f->is_consteval)
      virtual_functions.push_back(f);
  if (r.is_dynamic)
    numberVirtualFunctions(r, virtual_functions, arena);
  if (r.is_dynamic && !r.virtual_bases.empty())
    checkFinalOverriders(r);
  if (r.destructor->is_virtual && !r.destructor->is_deleted) {
    unsigned flags = 0;
    r.is_complete = true;
    // [class.dtor]: without a function that frees it an implicit one is deleted; for another its definition is wrong.
    Trial trial(*this);
    Function *f = findDelete(r.type, false, false, flags, loc);
    if (trial.succeed())
      r.destructor->deallocate = f, r.destructor->deallocate_flags = flags;
    else if (r.destructor->is_defaulted && !is_fatal)
      r.destructor->is_deleted = true;
  }
  r.is_being_defined = false;
  r.is_complete = true;
  for (const Function *f : r.virtual_functions)
    if (const Overrider o = f->is_pure || !r.bases.empty() ? overriderOf(r, *f) : Overrider{f, 0};
        o.function && o.function->is_pure)
      r.is_abstract = true;
  if (!r.is_abstract)
    for (const BaseClass &b : r.bases)
      r.is_abstract |= b.record->is_abstract && hasPureFunction(r);
  if (r.is_abstract && !r.virtual_bases.empty())
    for (Decl *d = find(r.members, specialName("{ctor}")); d; d = d->next)
      if (auto &f = static_cast<Function &>(*d); d->kind == DeclKind::Function && f.is_defaulted && f.is_deleted)
        f.is_deleted = false, finishDefaulted(f);
  if (!r.instance || r.instance->is_explicit_specialization)
    for (const Function *f : virtual_functions)
      if (!f->is_pure && !f->is_inline && !r.key_function && !isInTemplate(r))
        r.key_function = f;
  // clang does not ask for a destructor of a union with a member that has a non-trivial one.
  const bool is_undestroyed =
      r.is_union && r.destructor->is_deleted && r.destructor->is_defaulted &&
      std::any_of(r.fields.begin(), r.fields.end(), [](const Field *f) {
        const QualType type = elementOf(f->type);
        return type->isRecord() && !(type->record->trivial_members & bitOf(SpecialMember::Destructor));
      });
  r.is_literal =
      is_cxx20 ? r.destructor->is_constexpr || is_undestroyed : r.trivial_members & bitOf(SpecialMember::Destructor);
  r.is_literal &= r.is_aggregate || r.has_constexpr_constructor || r.is_lambda ||
                  (r.trivial_members & bitOf(SpecialMember::DefaultConstructor));
  // A union needs one literal member only.
  bool all_literal = true, one_literal = r.fields.empty();
  for (const Field *f : r.fields) {
    const QualType type = elementOf(f->type);
    const bool is_literal = !type.isVolatile() && (!type->isRecord() || type->record->is_literal);
    all_literal &= is_literal, one_literal |= is_literal;
  }
  r.is_literal &= r.is_union ? one_literal : all_literal;
  for (const BaseClass &b : r.bases)
    r.is_literal &= b.record->is_literal;
  r.has_conversions = find(r.members, specialName("operator type"));
  for (const BaseClass &b : r.bases)
    r.has_conversions |= b.record->has_conversions;
}

// A class that has no tokens: that of a lambda, whose operator is declared, or a builtin one.
void Parser::completeOwnRecord(Record &r, std::span<Field *const> fields, SourceLoc loc) {
  ClassState c{r, {fields.begin(), fields.end()}, {}, {}};
  if (r.call_operator && !r.call_template)
    c.functions.push_back(r.call_operator);
  NamesGuard guard(*this, &r.members);
  access = Access::Public;
  const bool has_pointer = r.is_lambda && !r.has_capture && !r.call_operator->hasExplicitObject();
  if (has_pointer && !r.call_template) {
    Function &conversion = createLambdaConversion(*r.call_operator);
    declare(&conversion, r.members), declare(conversion.lambda_link, r.members);
  }
  noteMembers(c);
  finishRecord(c, {}, loc);
  // Those of a generic one are made when they are needed.
  r.has_conversions |= has_pointer;
}

Overrider Parser::overriderOf(const Record &r, const Function &f) {
  Overrider result{&f, 0};
  auto visit = [&](auto &self, const Record &c, uint64_t offset) -> bool {
    if (&c == f.parent) {
      result = finalOverrider(r, f, {&c, offset});
      return true;
    }
    for (const BaseClass &b : c.bases)
      if (self(self, *b.record, b.is_virtual ? findVirtualBase(r, b.record)->offset : offset + b.offset))
        return true;
    return false;
  };
  visit(visit, r, 0);
  return result;
}

// Whether a function of any base stays pure in the class.
bool Parser::hasPureFunction(const Record &r) {
  bool result = false;
  auto visit = [&](auto &self, const Record &c, uint64_t offset) -> void {
    for (const Function *f : c.virtual_functions)
      if (f->parent == &c && !result) {
        const Overrider o = finalOverrider(r, *f, {&c, offset});
        result |= o.function && o.function->is_pure;
      }
    for (const BaseClass &b : c.bases)
      if (b.record->is_polymorphic)
        self(self, *b.record, b.is_virtual ? findVirtualBase(r, b.record)->offset : offset + b.offset);
  };
  visit(visit, r, 0);
  return result;
}

// Whether it is read once more for each instantiation of something around it.
bool Parser::isInTemplate(const Function &f) {
  if ((f.instance && !f.instance->is_explicit_specialization) || (f.parent && isInTemplate(*f.parent)))
    return true;
  // A friend that is defined in a class.
  for (const DeclScope *s = f.body_scope; s; s = s->parent)
    if (s->kind == DeclScope::Class)
      return isInTemplate(*static_cast<const Record *>(s->owner));
  return false;
}

bool Parser::isInTemplate(const Record &r) {
  if (r.instance && !r.instance->is_explicit_specialization)
    return true;
  if (r.member_of)
    return true;
  if (r.function && isInTemplate(*r.function))
    return true;
  for (const DeclScope *s = r.scope; s; s = s->parent)
    if (s->kind == DeclScope::Class)
      return isInTemplate(*static_cast<const Record *>(s->owner));
  return false;
}

// Whether it throws no exceptions. Reads what follows noexcept when it is asked for the first time.
bool Parser::parseNoexceptCondition() {
  __int128 value = 0;
  NodeId n = parseConditionalExpression();
  if (!failed())
    n = contextualBool(n);
  if (!failed() && !constantInteger(n, value))
    fail(t->loc, "the argument of noexcept is not a constant expression");
  return value;
}

bool Parser::isNoexcept(const Function &fn) {
  Function &f = const_cast<Function &>(fn);
  if (f.type.isNoexcept() || f.attrs.nothrow)
    return true;
  if (f.noexcept_token) {
    const uint32_t token = std::exchange(f.noexcept_token, 0);
    f.is_exception_known = true;
    bool value = false;
    {
      DeclScope *scope = f.instance && f.instance->scope ? f.instance->scope : f.body_scope ? f.body_scope : f.scope;
      ContextGuard guard(*this, &tokens[token], scope);
      function = &f;
      ScopeGuard scope_guard(*this);
      createThis(f);
      bindParameters(f);
      is_unevaluated = true;
      has_no_this = f.is_static_member;
      value = parseNoexceptCondition();
    }
    if (value)
      f.type = types.method(f.type, f.type->method_quals, f.type->ref_qualifier, true);
    return value;
  }
  if (f.is_defaulted && f.special == SpecialMember::None && !f.is_exception_known) {
    // A comparison is as its parts are.
    f.is_exception_known = true;
    if (!comparesMembers(f) || !f.body)
      return false;
    if (std::any_of(f.body->nodes.begin(), f.body->nodes.end(), [&](const Node &n) { return canThrow(*f.body, n); }))
      return false;
    f.type = types.method(f.type, f.type->method_quals, f.type->ref_qualifier, true);
    return true;
  }
  if ((f.inherited || (f.is_defaulted && f.special != SpecialMember::None)) && !f.is_deleted && !f.is_exception_known) {
    f.is_exception_known = true;
    // An inherited constructor is a default one for all but its base.
    const SpecialMember kind = f.inherited ? SpecialMember::DefaultConstructor : f.special;
    const bool is_default = kind == SpecialMember::DefaultConstructor;
    const bool is_copy = kind == SpecialMember::CopyConstructor || kind == SpecialMember::CopyAssignment;
    const bool is_const = is_copy && f.type->params[0]->isReference() && f.type->params[0].element().isConst();
    bool throws = false;
    // The default initializers decide.
    if (is_default && f.parent->has_field_initializer) {
      parseBodyOf(f);
      if (failed() || !f.body)
        return false;
      for (const Node &n : f.body->nodes)
        throws |= canThrow(*f.body, n);
    }
    visitSubobjects(*f.parent, kind, [&](const Record &m, const Field *field, bool is_mutable) {
      if (is_default && field && field->init_token)
        return;
      const Function *g = f.inherited && !field && &m == f.inherited->parent
                              ? f.inherited
                              : selectSpecial(m, kind, is_const && !is_mutable);
      throws |= g && !isNoexcept(*g);
    });
    if (!throws)
      f.type = types.method(f.type, f.type->method_quals, f.type->ref_qualifier, true);
    return !throws;
  }
  return false;
}

// Whether the node itself can end with an exception.
bool Parser::canThrow(const Body &b, const Node &n) {
  if (n.flags & Node::Unevaluated)
    return false;
  switch (n.kind) {
  case NodeKind::Call: {
    const Node &callee = b[n.a];
    if (callee.type->isPointer() && callee.type.element().isNoexcept())
      return false;
    if (callee.is(NodeKind::Decay) && b[callee.a].is(NodeKind::DeclRef))
      return !isNoexcept(static_cast<const Function &>(*b[callee.a].decl));
    if (callee.is(NodeKind::VirtualCallee))
      return !isNoexcept(static_cast<const Function &>(*callee.decl));
    return true;
  }
  case NodeKind::Construct:
    return !isNoexcept(static_cast<const Function &>(*n.decl));
  case NodeKind::Destroy:
    return n.decl && !isNoexcept(static_cast<const Function &>(*n.decl));
  case NodeKind::Delete: {
    const QualType type = b[n.a].type.element();
    const Record *r = (type->isArray() ? elementOf(type) : type)->record;
    const bool has_destructor = type->isRecord() || (type->isArray() && elementOf(type)->isRecord());
    const Function *const destructor = has_destructor ? r->destructor : nullptr;
    if (destructor && destructor->is_virtual)
      return !isNoexcept(*destructor);
    return !isNoexcept(static_cast<const Function &>(*n.decl)) ||
           (destructor && !(n.extra & DeleteDestroying) && !isNoexcept(*destructor));
  }
  case NodeKind::Throw:
  case NodeKind::DynamicCast:
    return n.is(NodeKind::Throw) || n.extra;
  case NodeKind::TypeInfoOf:
    // *p for a null pointer.
    return n.a != NodeId::None && b[n.a].is(NodeKind::Deref) && b[b[n.a].a].type->isPointer();
  case NodeKind::New: {
    const NewInfo &info = b.news[uint32_t(n.a)];
    return !isNoexcept(*info.allocate);
  }
  default:
    return false;
  }
}

//===----------------------------------------------------------------------===//
// Constructors and destructors
//===----------------------------------------------------------------------===//

NodeId Parser::thisPointer(SourceLoc loc) {
  if (isInLambda())
    return captureThis(loc);
  if (!function || !function->this_param) {
    if (initialized_object != NodeId::None) {
      uses_initialized_object = true;
      return initialized_object;
    }
    if (this_type) {
      // In the declaration of a member function: only its type matters.
      return opaque(this_type, loc);
    }
    fail(loc, has_no_this ? "'this' cannot be used in a static member function declaration"
                          : "invalid use of 'this' outside of a non-static member function");
    return errorNode(loc);
  }
  return add(NodeKind::Load, function->this_param->type.unqualified(), loc, reference(function->this_param, loc));
}

NodeId Parser::thisObject(SourceLoc loc) {
  NodeId pointer = thisPointer(loc);
  return failed() ? pointer : dereference(pointer, loc);
}

// The initializers of a constructor, in the order of the members. `args`: where those are that the source gives.
struct Parser::MemberInits {
  struct Given {
    // A Record that is a base, a Field, or the class itself.
    const Decl *target;
    const Token *args;
    SourceLoc loc;
    // The base is one of a pack: the state of that is needed to read the arguments.
    int32_t pack_index;
    bool is_used;
  };
  std::vector<Given> given;
  Given *find(const Decl *target) {
    for (Given &g : given)
      if (g.target == target) {
        g.is_used = true;
        return &g;
      }
    return nullptr;
  }
};

// Reads "x(1), Base{}" and only notes where the arguments are.
void Parser::parseMemberInitializers(Record &r, MemberInits &inits) {
  do {
    const SourceLoc loc = t->loc;
    const Decl *target = nullptr;
    if (at(Tok::Identifier) && (peek().is(Tok::LParen) || peek().is(Tok::LBrace)))
      for (Decl *d = find(r.members, t->ident); d; d = d->next)
        if (Decl *f = targetOf(d); f->kind == DeclKind::Field)
          target = f;
    if (target) {
      next();
    } else {
      const Token *start = t;
      auto add_base = [&](int32_t pack_index) {
        QualType type = parseTypeOfName(true);
        if (failed())
          return;
        if (!type || !type->isRecord())
          return fail(loc,
                      "member initializer '" +
                          (type ? print(type) : std::string(start->is(Tok::Identifier) ? start->ident->name : "")) +
                          "' does not name a non-static data member or base class");
        const Record *b = type->record;
        const bool is_base =
            b == &r || findVirtualBase(r, b) ||
            std::any_of(r.bases.begin(), r.bases.end(), [&](const BaseClass &c) { return c.record == b; });
        if (!is_base)
          return fail(loc, "type '" + print(type) + "' is not a direct or virtual base of '" + print(r.type) + "'");
        if (!at(Tok::LParen) && !at(Tok::LBrace))
          return fail(t->loc, "expected '(' or '{'");
        if (inits.find(b) && b != &r && !complain(loc, "multiple initializations given for base '" + print(type) + "'"))
          return;
        inits.given.push_back({b, t, loc, pack_index, false});
        t = afterBracket(t);
      };
      if (!forEachExpansion(start, [&] { add_base(currentPackIndex()); }))
        add_base(-1);
      accept(Tok::Ellipsis);
      continue;
    }
    if (inits.find(target) && !complain(loc, "multiple initializations given for non-static member '" +
                                                 std::string(target->name->name) + "'"))
      return;
    if (!at(Tok::LParen) && !at(Tok::LBrace))
      return fail(t->loc, "expected '(' or '{'");
    inits.given.push_back({target, t, loc, -1, false});
    t = afterBracket(t);
  } while (!failed() && accept(Tok::Comma));
}

// The value of a base or member from the parentheses or braces at `at`.
NodeId Parser::memberValue(QualType type, const Token *at_token, SourceLoc loc, int32_t pack_index, bool is_base) {
  const Token *const after = std::exchange(t, at_token);
  const PackIndexGuard pack_guard(*this, pack_index);
  const unsigned outer = std::exchange(num_temporaries, 0);
  NodeId value;
  if (at(Tok::LBrace)) {
    value = parseBracedList();
    const std::vector<NodeId> items = failed() ? std::vector<NodeId>() : listOf(value);
    if (is_base && items.size() == 1 && typeOf(items[0])->isRecord() && typeOf(items[0])->record == type->record)
      value = initializeDirect(type, items, loc, is_base);
    else if (!failed())
      value = initialize(type, value, InitKind::Direct, loc);
  } else {
    next();
    std::vector<NodeId> args;
    parseArguments(args);
    if (!failed())
      value = initializeDirect(type, args, loc, is_base);
  }
  if (failed())
    return errorNode(loc);
  if (value != NodeId::None)
    value = fullExpression(value);
  num_temporaries = outer;
  t = after;
  return value;
}

// The initializer that the declaration of a field has. Not a full expression in an aggregate: its temporaries live as
// long as those around it.
NodeId Parser::defaultMemberValue(const Field &f, SourceLoc loc, bool is_full) {
  Record &r = *static_cast<Record *>(f.scope->owner);
  if (std::find(fields_in_progress.begin(), fields_in_progress.end(), &f) != fields_in_progress.end()) {
    fail(loc, "default member initializer for '" + std::string(f.name ? f.name->name : "") +
                  "' needed within definition of enclosing class '" + print(r.type) + "' outside of member functions");
    return errorNode(loc);
  }
  const Token *const after = std::exchange(t, &tokens[f.init_token]);
  const unsigned outer = std::exchange(num_temporaries, 0);
  const uint16_t outer_hidden = std::exchange(hidden_depth, depth());
  const SourceLoc outer_loc = std::exchange(default_loc, default_loc ? default_loc : loc);
  // The full expression around this one still needs those that it names.
  std::vector<NodeId> outer_constants;
  std::swap(named_constants, outer_constants);
  QualType type = f.type;
  NodeId value;
  {
    NamesGuard guard(*this, &r.members);
    fields_in_progress.push_back(&f);
    value = parseInitializerOf(type, loc, false);
    fields_in_progress.pop_back();
  }
  default_loc = outer_loc;
  if (failed())
    return errorNode(loc);
  if (!is_full)
    captureConstants();
  else if (value != NodeId::None)
    value = fullExpression(value);
  std::swap(named_constants, outer_constants);
  hidden_depth = outer_hidden;
  num_temporaries += outer;
  t = after;
  return value;
}

// The value of a part of the object from the same part of `other`, for an implicit copy.
NodeId Parser::copyOfPart(QualType type, NodeId other, bool is_move, SourceLoc loc, bool with_explicit) {
  if (type->isReference()) {
    // The reference itself: other is what it refers to.
    if (type->isLValueReference())
      return bindReference(type, other, loc);
    return bindReference(type, toXValue(other, loc), loc);
  }
  if (type->isArray()) {
    const QualType element = elementOf(type);
    if (!element->isRecord() || element->record->is_trivially_copyable)
      return add(NodeKind::Load, types.unqualified(type), loc, other);
    NodeId index = opaque(types.get(TypeKind::Long), loc);
    NodeId part =
        dereference(add(NodeKind::PointerAdd, types.pointerTo(typeOf(other).element().with(other_quals(other))), loc,
                        rvalue(other), index),
                    loc);
    if (is_move)
      part = toXValue(part, loc);
    NodeId value = copyOfPart(type.element(), part, is_move, loc, with_explicit);
    return add(NodeKind::Fill, types.unqualified(type), loc, value, index);
  }
  if (is_move)
    other = toXValue(other, loc);
  return type->isRecord() ? copyClass(type.unqualified(), other, loc, with_explicit)
                          : convertCopy(type.unqualified(), other, "copying", loc);
}

unsigned Parser::other_quals(NodeId n) { return typeOf(n).quals(); }

NodeId Parser::initializeStatement(NodeId object, NodeId value, unsigned flags, SourceLoc loc) {
  if (flags & OfBase)
    markBaseVariant(value);
  NodeId s = statement(NodeKind::Initialize, loc, object, value);
  node(s).extra = flags;
  return s;
}

// The constructor builds a part of another object.
void Parser::markBaseVariant(NodeId value) {
  Node &n = node(value);
  if (n.is(NodeKind::Construct))
    n.extra |= BaseVariant;
  else if (n.is(NodeKind::FullExpr))
    markBaseVariant(n.a);
}

NodeId Parser::destroyLater(NodeId object, unsigned flags, SourceLoc loc) {
  NodeId s = statement(NodeKind::DestroyLater, loc, object);
  node(s).extra = flags;
  const Record &r = *elementOf(typeOf(object))->record;
  node(s).decl = nullptr;
  const bool is_base = flags & (OfBase | OfVirtualBase);
  useDestructor(r, loc,
                is_base && flags & OfVirtualBase && function->function_kind == FunctionKind::Destructor
                    ? "inherited virtual base class"
                : is_base                           ? "base class"
                : node(object).is(NodeKind::Member) ? "field of type"
                                                    : "variable of type");
  return s;
}

bool Parser::isAddressOfTemporary(NodeId e) {
  while (node(e).is(NodeKind::FullExpr) || node(e).is(NodeKind::Cast) || node(e).is(NodeKind::AddressOf) ||
         node(e).is(NodeKind::Member) || node(e).is(NodeKind::ToBase))
    e = node(e).a;
  return node(e).is(NodeKind::CompoundLiteral) && static_cast<const Variable *>(node(e).decl)->is_temporary;
}

// `other`: the object that an implicit constructor copies, or None.
void Parser::initializeFields(const Record &r, NodeId object, MemberInits &inits, NodeId other, bool is_move,
                              std::vector<NodeId> &out, SourceLoc loc) {
  const bool is_copy = other != NodeId::None;
  auto contains_given = [&](auto &self, const Record &c) -> bool {
    for (const Field *f : c.fields) {
      if (f->is_anonymous && self(self, *f->type->record))
        return true;
      for (const MemberInits::Given &g : inits.given)
        if (g.target == f)
          return true;
    }
    return false;
  };
  bool has_given = false;
  bool has_choice = !r.is_union || contains_given(contains_given, r);
  for (const Field *f : r.fields) {
    if (failed())
      return;
    if (!f->name && !f->is_anonymous)
      continue;
    const QualType type = f->type;
    MemberInits::Given *given = inits.find(f);
    if (r.is_union && !is_copy) {
      const bool is_chosen =
          given || (f->is_anonymous && contains_given(contains_given, *type->record)) ||
          (!has_choice && (f->init_token || (f->is_anonymous && type->record->has_field_initializer)));
      if (!is_chosen)
        continue;
      has_choice = true;
    }
    NodeId part = member(object, f, loc);
    if (f->is_anonymous && !given && !is_copy) {
      initializeFields(*type->record, part, inits, NodeId::None, false, out, loc);
      continue;
    }
    // The object that a reference is, not what it refers to.
    NodeId value = NodeId::None;
    const SourceLoc at_loc = given ? given->loc : loc;
    if (r.is_union && given && std::exchange(has_given, true) &&
        !complain(at_loc, "initializing multiple members of union"))
      return;
    if (given) {
      value = memberValue(type, given->args, at_loc, given->pack_index);
    } else if (is_copy) {
      NodeId from = member(other, f, loc);
      if (type->isReference())
        from = referTo(add(NodeKind::Load, type, loc, from), loc);
      value = copyOfPart(type, from, is_move, loc);
    } else if (f->init_token) {
      value = defaultMemberValue(*f, loc);
    } else if (type->isReference()) {
      return fail(loc, "constructor for '" + print(r.type) + "' must explicitly initialize the reference member '" +
                           nameOf(*f) + "'");
    } else {
      value = initializeDefault(type, loc);
      if (value == NodeId::None && isTopConst(type) && !hasDefaultValue(type))
        return fail(loc, "constructor for '" + print(r.type) + "' must explicitly initialize the const member '" +
                             nameOf(*f) + "'");
    }
    if (type->isReference() && !failed() && isAddressOfTemporary(value))
      complain(at_loc, "reference member '" + std::string(f->name ? f->name->name : "") +
                           "' binds to a temporary object whose lifetime would be shorter than the lifetime of the "
                           "constructed object");
    if (failed())
      return;
    if (value != NodeId::None)
      out.push_back(initializeStatement(part, value, 0, at_loc));
    if (needsDestructor(type) && !r.is_union)
      out.push_back(destroyLater(member(object, f, loc), 0, at_loc));
    else if (!r.is_union && elementOf(type)->isRecord())
      useDestructor(*elementOf(type)->record, at_loc, "field of type");
  }
}

// All that a constructor does before its body.
void Parser::initializeMembers(Function &f, std::vector<NodeId> &out, NodeId other, bool is_move) {
  Record &r = *f.parent;
  const SourceLoc loc = f.loc;
  MemberInits inits;
  if (accept(Tok::Colon))
    parseMemberInitializers(r, inits);
  if (failed())
    return;
  if (MemberInits::Given *own = inits.find(&r)) {
    if (inits.given.size() != 1)
      return fail(own->loc, "an initializer for a delegating constructor must appear alone");
    const Record *const outer_base = std::exchange(initialized_base, &r);
    NodeId value = memberValue(r.type, own->args, own->loc, -1, /*is_base=*/true);
    initialized_base = outer_base;
    if (failed())
      return;
    if (const Node &n = node(value); n.is(NodeKind::Construct)) {
      const auto *to = static_cast<const Function *>(n.decl);
      delegates[&f] = to;
      const Function *next = to;
      // Another cycle that this one leads to was reported before.
      for (size_t i = 0; i != delegates.size() && next != &f; ++i) {
        const auto found = delegates.find(next);
        if (found == delegates.end())
          break;
        next = found->second;
      }
      if (next == &f && !complain(own->loc, "constructor for '" + print(r.type) + "' creates a delegation cycle"))
        return;
    }
    NodeId s = statement(NodeKind::Initialize, own->loc, thisObject(loc), value);
    node(s).extra = OfDelegate;
    out.push_back(s);
    if (!r.has_trivial_destructor)
      out.push_back(destroyLater(thisObject(loc), OfDelegate, loc));
    return;
  }
  auto base_value = [&](const Record &b, bool is_virtual) -> NodeId {
    initialized_base = &b;
    if (MemberInits::Given *given = inits.find(&b))
      return memberValue(b.type, given->args, given->loc, given->pack_index, /*is_base=*/true);
    if (other != NodeId::None) {
      NodeId from = toPart(other, b, is_virtual, loc);
      return failed() ? from : copyOfPart(b.type, from, is_move, loc);
    }
    // A virtual base can be behind several that inherit the constructor.
    for (Function *g = f.inherited; g; g = g->inherited)
      if (g->parent == &b)
        return forwardToInherited(f, *g, loc);
    return initializeDefault(b.type, loc);
  };
  auto add_base = [&](const Record &b, unsigned flags) {
    const bool is_virtual = flags & OfVirtualBase;
    const size_t first_node = body->nodes.size();
    NodeId value = base_value(b, is_virtual);
    initialized_base = nullptr;
    if (failed())
      return;
    // Its arguments may need the tables, for a virtual base or a call.
    if (r.is_dynamic && std::any_of(body->nodes.begin() + first_node, body->nodes.end(),
                                    [&](const Node &n) { return n.is(NodeKind::DeclRef) && n.decl == f.this_param; }))
      out.push_back(statement(NodeKind::SetVPtrs, loc, thisObject(loc)));
    NodeId object = toPart(thisObject(loc), b, is_virtual, loc);
    if (value != NodeId::None)
      out.push_back(initializeStatement(object, value, flags, loc));
    if (!failed() && !b.has_trivial_destructor)
      out.push_back(destroyLater(toPart(thisObject(loc), b, is_virtual, loc), flags, loc));
  };
  for (const VirtualBase &b : r.virtual_bases)
    if (!failed() && !r.is_abstract)
      add_base(*b.record, OfVirtualBase | OfBase);
  for (const BaseClass &b : r.bases)
    if (!failed() && !b.is_virtual)
      add_base(*b.record, OfBase);
  if (failed())
    return;
  if (r.is_dynamic)
    out.push_back(statement(NodeKind::SetVPtrs, loc, thisObject(loc)));
  if (r.is_union && other != NodeId::None) {
    // The bytes, whatever the member is.
    out.push_back(initializeStatement(thisObject(loc), add(NodeKind::Load, r.type, loc, other), 0, loc));
    return;
  }
  initializeFields(r, thisObject(loc), inits, other, is_move, out, loc);
}

// Whether neither the body of the destructor nor those of fields and, unless it is `r` itself, of bases do anything.
bool Parser::isDestructorEmpty(const Record &r, bool is_field) const {
  const Function *d = r.destructor;
  if (r.has_trivial_destructor)
    return true;
  if (!d->is_defaulted &&
      !(d->body_token && tokens[d->body_token].is(Tok::LBrace) && tokens[d->body_token].match == d->body_token + 1))
    return false;
  for (const Field *f : r.fields)
    if (const QualType type = elementOf(f->type); type->isRecord() && !isDestructorEmpty(*type->record, true))
      return false;
  if (is_field) {
    for (const BaseClass &b : r.bases)
      if (!b.is_virtual && !isDestructorEmpty(*b.record, true))
        return false;
    for (const VirtualBase &b : r.virtual_bases)
      if (!isDestructorEmpty(*b.record, true))
        return false;
  }
  return true;
}

// All that a destructor does; the parts are destroyed after the body.
void Parser::destroyMembers(Function &f, std::vector<NodeId> &out) {
  const Record &r = *f.parent;
  const SourceLoc loc = f.loc;
  if (f.is_virtual && !f.deallocate) {
    unsigned flags = 0;
    f.deallocate = findDelete(r.type, false, false, flags, loc);
    f.deallocate_flags = flags;
    if (failed())
      return;
  }
  // Code that does not exist cannot call a virtual function.
  if (r.is_dynamic && !r.is_final && !isDestructorEmpty(r, false))
    out.push_back(statement(NodeKind::SetVPtrs, loc, thisObject(loc)));
  // No object is only of an abstract class: another destructor destroys its virtual bases.
  for (const VirtualBase &b : r.virtual_bases)
    if (!b.record->has_trivial_destructor && !r.is_abstract)
      out.push_back(destroyLater(toPart(thisObject(loc), *b.record, true, loc), OfVirtualBase | OfBase, loc));
  for (const BaseClass &b : r.bases)
    if (!b.is_virtual && !b.record->has_trivial_destructor)
      out.push_back(destroyLater(toPart(thisObject(loc), *b.record, false, loc), OfBase, loc));
  if (r.is_union)
    return;
  auto visit = [&](auto &self, const Record &c, bool is_own) -> void {
    for (const Field *field : c.fields)
      if (is_own && needsDestructor(field->type) && !(field->is_anonymous && field->type->record->is_union))
        out.push_back(destroyLater(member(thisObject(loc), field, loc), 0, loc));
    (void)self;
  };
  visit(visit, r, true);
}

// The destructor of `what` is called, a type follows in messages.
void Parser::useDestructor(const Record &r, SourceLoc loc, std::string_view what) {
  if (!r.destructor || failed())
    return;
  if (const Access access = r.destructor->access; access != Access::Public && !mayAccess(r, access))
    if (!complain(loc, std::string(what) + " '" + print(r.type) + "' has " +
                           (access == Access::Private ? "private" : "protected") + " destructor"))
      return;
  if (r.destructor->is_deleted)
    return fail(loc, "attempt to use a deleted function");
  if (!is_unevaluated)
    isNoexcept(*r.destructor);
}

// Assigns each part of the other object to the same one of this.
void Parser::assignMembers(Function &f, std::vector<NodeId> &out) {
  const Record &r = *f.parent;
  const SourceLoc loc = f.loc;
  const bool is_move = f.special == SpecialMember::MoveAssignment;
  Variable *other = f.params[0];
  auto from = [&] { return nameVariable(*other, loc); };
  auto assign_part = [&](auto &self, NodeId to, NodeId value) -> NodeId {
    const QualType type = typeOf(to);
    if (type->isArray()) {
      const QualType element = elementOf(type);
      if (!element->isRecord() || element->record->is_trivially_copyable) {
        NodeId n = add(NodeKind::Assign, type, loc, to, add(NodeKind::Load, types.unqualified(type), loc, value));
        node(n).flags |= Node::LValue;
        return n;
      }
      NodeId index = opaque(types.get(TypeKind::Long), loc);
      auto part = [&](NodeId array) {
        QualType pointer = types.pointerTo(types.qualified(typeOf(array).element(), typeOf(array).quals()));
        return dereference(add(NodeKind::PointerAdd, pointer, loc, rvalue(array), index), loc);
      };
      NodeId a = part(to), b = part(value);
      NodeId each = toVoid(self(self, a, b));
      return add(NodeKind::Cast, types.voidType(), loc, add(NodeKind::Fill, types.unqualified(type), loc, each, index));
    }
    if (is_move)
      value = toXValue(value, loc);
    return assignCXX(to, value, loc);
  };
  if (r.is_union) {
    NodeId n = add(NodeKind::Assign, r.type, loc, thisObject(loc), add(NodeKind::Load, r.type, loc, from()));
    node(n).flags |= Node::LValue;
    out.push_back(toVoid(n));
  } else {
    for (const BaseClass &b : r.bases) {
      NodeId to = toPart(thisObject(loc), *b.record, b.is_virtual, loc);
      NodeId value = toPart(from(), *b.record, b.is_virtual, loc);
      if (failed())
        return;
      is_base_assignment = true;
      out.push_back(toVoid(assign_part(assign_part, to, value)));
      is_base_assignment = false;
    }
    for (const Field *field : r.fields) {
      if (failed())
        return;
      if (!field->name && !field->is_anonymous)
        continue;
      out.push_back(toVoid(assign_part(assign_part, member(thisObject(loc), field, loc), member(from(), field, loc))));
    }
  }
  NodeId result = bindReference(f.type.element(), thisObject(loc), loc);
  out.push_back(statement(NodeKind::Return, loc, result));
}

// What a call of `f` of a base runs for an object of the class `r`.
const Function *Parser::overriderIn(const Record &r, const Function &f) {
  auto find = [&](auto &self, const Record &c, uint64_t offset) -> const Function * {
    if (&c == f.parent)
      return finalOverrider(r, f, {&c, offset}).function;
    for (const BaseClass &b : c.bases)
      if (const Function *g =
              self(self, *b.record, b.is_virtual ? findVirtualBase(r, b.record)->offset : offset + b.offset))
        return g;
    return nullptr;
  };
  return find(find, r, 0);
}

// The body of a function that the source only declares.
void Parser::synthesizeBody(Function &f) {
  f.is_body_pending = true;
  {
    ContextGuard guard(*this, tokens.end() - 1, f.body_scope ? f.body_scope : f.scope);
    // Parts that do not compare make a comparison deleted.
    if (f.function_kind == FunctionKind::Operator && f.special == SpecialMember::None)
      trial_depth = guard.context().trial_depth;
    function = &f;
    result_pattern = types.voidType();
    ScopeGuard scope_guard(*this);
    createThis(f);
    for (Variable *p : f.params)
      p->function = &f;
    std::vector<NodeId> statements;
    body->scopes.push({0, 0});
    f.end_loc = f.body_loc = f.loc;
    const bool is_move = f.special == SpecialMember::MoveConstructor;
    if (f.is_deleted) {
      fail(f.loc, "attempt to use a deleted function");
    } else if (f.function_kind == FunctionKind::Destructor) {
      destroyMembers(f, statements);
    } else if (f.function_kind == FunctionKind::Constructor) {
      const bool is_copy = is_move || f.special == SpecialMember::CopyConstructor;
      initializeMembers(f, statements, is_copy && !f.inherited ? nameVariable(*f.params[0], f.loc) : NodeId::None,
                        is_move);
    } else if (f.special == SpecialMember::CopyAssignment || f.special == SpecialMember::MoveAssignment) {
      assignMembers(f, statements);
    } else if (f.parent && f.parent->is_lambda) {
      synthesizeLambdaFunction(f, statements);
    } else {
      compareMembers(f, statements);
    }
    if (!failed()) {
      body->root = block(statements, 0, f.loc);
      f.body = function_body.release();
    }
  }
  f.is_body_pending = false;
}

// using Base::Base; makes a constructor for each one of the base.
void Parser::inheritConstructors(Record &r, Record &base, SourceLoc loc) {
  completeRecord(base);
  for (Decl *d = find(base.members, specialName("{ctor}")); d; d = d->next) {
    if (d->kind == DeclKind::Template) {
      inheritTemplate(r, static_cast<Template &>(*d));
      continue;
    }
    if (d->kind != DeclKind::Function)
      continue;
    auto &g = static_cast<Function &>(*d);
    if (g.special != SpecialMember::None && g.special != SpecialMember::DefaultConstructor)
      continue;
    if (findFunction(find(r.members, specialName("{ctor}")), g.type, FunctionKind::Constructor, 0))
      continue;
    Function *f = inheritConstructor(r, g, loc);
    declare(f, r.members);
    f->access = g.access;
  }
}

// A constructor that gives its arguments to the one of the base.
Function *Parser::inheritConstructor(Record &r, Function &g, SourceLoc loc) {
  Function *f = cloneFunction(g, loc);
  f->parent = &r;
  f->inherited = &g;
  f->instance = nullptr;
  f->is_defaulted = f->is_trivial = f->is_exception_known = false;
  f->noexcept_token = 0;
  f->type = types.method(f->type, f->type->method_quals, f->type->ref_qualifier, false);
  f->linkage = r.linkage;
  f->is_linkonce = f->linkage == Linkage::External;
  return f;
}

// Another function like `g`, without a body.
Function *Parser::cloneFunction(const Function &g, SourceLoc loc) {
  Function *f = arena.create<Function>(g);
  f->loc = loc;
  f->symbol = 0, f->symbol_name = {}, f->next = nullptr, f->order = 0, f->body = nullptr, f->this_param = nullptr;
  f->body_token = 0, f->is_body_parsed = false, f->is_used = f->is_emitted = false;
  f->is_defined = f->is_inline = true;
  std::vector<Variable *> params;
  for (Variable *p : g.params) {
    Variable *v = arena.create<Variable>(*p);
    v->slot = ~0u;
    params.push_back(v);
  }
  f->params = arena.copy(std::span<Variable *const>(params));
  f->packs = {};
  return f;
}

// The argument that gives a parameter to another function. An object of a class is handed on, not copied.
NodeId Parser::forwardParameter(Variable &p, SourceLoc loc) {
  NodeId a = nameVariable(p, loc);
  if (!p.type->isRecord())
    return p.type->isLValueReference() ? a : toXValue(a, loc);
  a = add(NodeKind::Load, p.type.unqualified(), loc, a);
  node(a).extra = 1;
  return a;
}

// The parameters of an inherited constructor go to `g`, that of the base. Who calls `f` needs access to `g`.
NodeId Parser::forwardToInherited(Function &f, Function &g, SourceLoc loc) {
  std::vector<NodeId> args;
  for (Variable *p : f.params)
    args.push_back(forwardParameter(*p, loc));
  const bool outer_access = std::exchange(ignores_access, true);
  const NodeId value = constructWith(g, g.parent->type, args, loc);
  ignores_access = outer_access;
  return value;
}
