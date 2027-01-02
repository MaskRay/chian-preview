//===- Waiting.cpp - Declarations that nobody has asked for yet -----------===//
#include "Front/Waiting.h"
#include "Front/Parser.h"
#ifndef NDEBUG
#include <cstdio>
#include <cstdlib>
#include <unordered_set>
#endif

namespace lamvil::front {
#ifndef NDEBUG
// With this set, a declaration that could wait is parsed at once, and the names that this declares are compared with
// those that it would wait for. A line on stderr tells each difference.
static bool checksOutline() { return std::getenv("LAMVIL_CHECK_OUTLINE"); }

static std::unordered_set<const Symbol *> symbolsOf(const Scope &scope) {
  std::unordered_set<const Symbol *> all;
  for (const Symbol *newest : scope.table)
    for (const Symbol *s = newest; s; s = s->prev)
      all.insert(s);
  return all;
}

// `listed`: the names that the declaration would wait for. "missing": a lookup of the name would not read it, which can
// hide an overload. "extra": a lookup reads it for nothing, unless it defines or specializes what was declared before.
template <class F>
static void checkNames(Unit &u, const Scope &scope, const hir::OutlineEntry &e, SourceLoc loc,
                       const std::vector<const Identifier *> &listed, F parse) {
  const std::unordered_set<const Symbol *> before = symbolsOf(scope);
  parse();
  std::unordered_set<const Identifier *> declared;
  for (const Symbol *s : symbolsOf(scope))
    if (!before.contains(s) && !s->is_hidden)
      declared.insert(s->name);
  const PresumedLoc at = u.diags.sources.presumed(loc);
  auto report = [&](const char *kind, const Identifier *name) {
    std::fprintf(stderr, "outline: %s '%.*s' shape %d at %.*s:%u\n", kind, int(name->name.size()), name->name.data(),
                 int(e.shape), int(at.file.size()), at.file.data(), at.line);
  };
  for (const Identifier *name : declared)
    if (std::ranges::find(listed, name) == listed.end())
      report("missing", name);
  for (const Identifier *name : listed)
    if (!declared.contains(name))
      report("extra", name);
}
#endif

void Scope::readWaiting(const Identifier &name) const { waiting->read(name); }

// How many symbols the tokens of a member or body can declare. Trials count theirs each time.
static uint32_t ordersOf(size_t num_tokens) { return 8 * num_tokens + 8; }

// Members of classes that wait need theirs twice.
static uint32_t ordersOfAll(size_t num_tokens) { return 3 * ordersOf(num_tokens); }

// Whether nobody wants to know of errors in what is not used there.
bool Unit::waitsAt(SourceLoc loc) const {
  return options.lazy_declarations &&
         (cursor || (options.reads_all ? diags.sources.isChecked(loc) : client.isInHeader(loc)));
}

// In the namespace and those around it, without reading anything: whether it names a class by another name. Nobody asks
// for that name if the class needs its members.
bool Parser::isAlias(const Identifier *name) const {
  for (const Scope *s = scope; s; s = s->parent) {
    if (const Symbol *known = s->findKnown(name))
      return known->kind == SymbolKind::Typedef || known->kind == SymbolKind::Using;
    if (const uint32_t link = s->waiting ? s->waiting->outline.find(name) : 0) {
      const auto shape = s->waiting->outline.entries[s->waiting->outline.links[link - 1].entry].shape;
      return shape == hir::OutlineEntry::Typedef || shape == hir::OutlineEntry::Alias ||
             shape == hir::OutlineEntry::UsingName;
    }
  }
  return false;
}

// Whether a namespace or class around has the name, without reading anything.
bool Parser::isKnown(const Identifier *name) const {
  for (const Scope *s = scope; s; s = s->parent)
    if (s->findKnown(name) || (s->waiting && s->waiting->has(*name)))
      return true;
  return false;
}

// Whether "A b(c);" is no variable. Looks up as few names as possible, because that reads their declarations.
bool Parser::isFunction(const hir::Outliner &outliner, const hir::OutlineEntry &e) {
  const Token *const open = &tokens[e.params];
  if (!lang.isCXX() || e.is_template || e.has_body || !open[-1].is(Tok::Identifier) || open[-2].is(Tok::Void))
    return true;
  const Token *const after = open[1].is(Tok::Identifier) ? outliner.afterTypeName(open + 1) : nullptr;
  return (after && after->is(Tok::Identifier)) || isParameterClause(open, Typename::Implied);
}

// Whether the entry defines a class or primary template that was declared before, and a lookup of the name learns
// nothing from it: the parameters have no default arguments.
static bool isLateClass(const hir::OutlineEntry &e, const OwnedVec<Token> &tokens, const Scope &scope) {
  const Token *p = &tokens[e.token];
  if (e.shape != hir::OutlineEntry::Class || (p->is(Tok::Template) && p[2].is(Tok::Greater)))
    return false;
  for (; p->ident != e.name || !p->is(Tok::Identifier); ++p)
    if (p->is(Tok::Equal) || p->is(Tok::LParen) || p->is(Tok::LBrace))
      return false;
  if (!p[1].is(Tok::LBrace) && !p[1].is(Tok::Colon))
    return false;
  if (const Symbol *s = scope.findKnown(e.name)) {
    // A template with an error can have no pattern.
    const DeclTree *const of = s->kind == SymbolKind::Template ? patternOf(*s) : nullptr;
    return !s->is_hidden && (s->kind == SymbolKind::Class || (of && of->kind == DeclTreeKind::Class));
  }
  const hir::Outline &o = scope.waiting->outline;
  const uint32_t link = o.find(e.name);
  if (!link)
    return false;
  const hir::OutlineEntry &first = o.entries[o.links[link - 1].entry];
  return first.shape == hir::OutlineEntry::Class && first.name == e.name;
}

// The key of a function that is defined outside of its class: its name, or for an operator that of the class. Null if
// others than its users need to know: of a specialization and of default arguments.
static const Identifier *nameOfLateFunction(const hir::OutlineEntry &e, const OwnedVec<Token> &tokens) {
  const Token *const first = &tokens[e.token], *const open = &tokens[e.params];
  if (e.shape != hir::OutlineEntry::MemberDefinition || !e.params || !e.has_body ||
      (first->is(Tok::Template) && first[2].is(Tok::Greater)))
    return nullptr;
  if (std::any_of(open, &tokens[open->match], [](const Token &p) { return p.is(Tok::Equal); }))
    return nullptr;
  const bool is_operator = std::any_of(first, open, [](const Token &p) { return p.is(Tok::Operator); });
  return !is_operator && open[-1].is(Tok::Identifier) ? open[-1].ident : e.name;
}

// Notes the declaration at t instead of reading it, if that is possible.
bool Parser::wait() {
  switch (t->kind) {
  case Tok::Semi:
  case Tok::Extension:
  case Tok::StaticAssert:
  case Tok::PragmaBegin:
  case Tok::Asm:
  case Tok::Namespace:
  case Tok::RBrace:
    return false;
  case Tok::Inline:
    if (peek().is(Tok::Namespace))
      return false;
    break;
  default:
    break;
  }
  if (is_reader || scope->kind != Scope::Namespace || !u.waitsAt(t->loc))
    return false;
#ifndef NDEBUG
  if (t == outline_checked)
    return false;
#endif
  const hir::Outliner outliner(tokens, u.identifiers);
  hir::OutlineEntry e = outliner.read(t, nullptr);
  uint8_t attributes = 0;
  if (u.cursor && u.hasCursor(t, &tokens[e.end])) [[unlikely]]
    return false;
  if (!outliner.mayWait(e, &attributes) || (e.shape == hir::OutlineEntry::Function && !isFunction(outliner, e))) {
    // A definition that follows has the attribute, too, so it must not wait.
    if (attributes & hir::Outliner::Defines)
      u.emitted_names.insert(e.name);
    return false;
  }
  if (!lang.isCXX() && e.shape == hir::OutlineEntry::Function) {
    // int f(a) int a; {}
    const Tok after = tokens[tokens[e.params].match + 1].kind;
    if (after != Tok::Semi && after != Tok::LBrace && after != Tok::Attribute && after != Tok::Asm)
      return false;
  }
  if (lang.isCXX() && (e.shape == hir::OutlineEntry::MemberDefinition || e.shape == hir::OutlineEntry::Class) &&
      isAlias(e.name))
    return false;
  if (e.shape == hir::OutlineEntry::Guide)
    e.name = &u.identifiers.get(e.name->name.substr(std::string_view("{guide} ").size()));
  // Declaring a function or variable again can change how its definition is emitted. In C, which has no overloads, a
  // definition can also be of what is used already.
  const bool is_variable = e.shape == hir::OutlineEntry::Variable;
  if (is_variable)
    attributes = outliner.emissionAttributes(e);
  // An "extern inline" definition with gnu_inline, as glibc has with optimization, emits nothing and is only needed
  // for uses.
  const bool is_inline_only = attributes == hir::Outliner::GnuInline && e.is_extern && e.is_inline && e.has_body;
  if ((e.shape == hir::OutlineEntry::Function || is_variable) &&
      (u.emitted_names.contains(e.name) ||
       (((!lang.isCXX() && !is_inline_only) || attributes & hir::Outliner::ChangesEmission) && isKnown(e.name))))
    return false;
  e.pack = pack, e.visibility = visibility, e.pushed_attributes = pushed_attributes;
  e.is_extern_c = is_extern_c, e.is_single_linkage = is_single_linkage;
  std::vector<Identifier *> others, mentioned, templates;
  if (lang.isCXX()) {
    outliner.findNames(e, others, mentioned, &templates);
  } else {
    if (e.shape == hir::OutlineEntry::Class || e.shape == hir::OutlineEntry::Enum)
      e.name = tagName(e.name);
    std::vector<Identifier *> tags;
    outliner.findNamesInC(e, others, tags, mentioned);
    for (Identifier *tag : tags)
      if (Identifier *const key = tagName(tag); key != e.name)
        others.push_back(key);
    for (Identifier *&tag : mentioned)
      tag = tagName(tag);
  }
  u.member_templates.insert(templates.begin(), templates.end());
  if (e.is_template && e.shape == hir::OutlineEntry::Class)
    u.class_templates.insert(e.name);
  std::erase_if(mentioned, [&](const Identifier *id) { return isKnown(id); });
  if (!scope->waiting)
    scope->waiting = &u.waiting_names.emplace_back(u, *scope);
  Waiting **place = &scope->waiting;
  const Identifier *key = e.name;
  if (lang.isCXX() && others.empty() && mentioned.empty()) {
    if (const Identifier *name = nameOfLateFunction(e, tokens))
      place = &scope->waiting->functions, key = name;
    else if (isLateClass(e, tokens, *scope))
      place = &scope->waiting->classes;
  }
#ifndef NDEBUG
  if (checksOutline()) {
    std::vector<const Identifier *> listed = {key};
    listed.insert(listed.end(), others.begin(), others.end());
    listed.insert(listed.end(), mentioned.begin(), mentioned.end());
    outline_checked = t;
    checkNames(u, *scope, e, t->loc, listed, [&] { parseTopLevel(); });
    return true;
  }
#endif
  if (!*place)
    *place = &u.waiting_names.emplace_back(u, *scope);
  Waiting &w = **place;
  w.outline.entries.push(e);
  w.states.push({u.num_orders + 1});
  u.num_orders += ordersOfAll(e.end - e.token);
  w.outline.wait(key);
  if (is_inline_only && !lang.isCXX())
    u.inline_only_names.push(e.name);
  for (const std::vector<Identifier *> &list : {others, mentioned})
    for (const Identifier *id : list)
      w.outline.wait(id);
  t = &tokens[e.end];
  return true;
}

// Whether the layout, special members and virtual functions of the class are the same without the member, if no base
// has virtual functions.
static bool isPlainMember(const hir::Outliner &outliner, const hir::OutlineEntry &e, const OwnedVec<Token> &tokens) {
  if (e.is_virtual || e.is_defaulted)
    return false;
  switch (e.shape) {
  case hir::OutlineEntry::Function:
    return !e.is_constructor && e.name->name != "{ctor}" && e.name->name != "operator=" && outliner.mayWait(e);
  case hir::OutlineEntry::Typedef:
  case hir::OutlineEntry::Alias:
    return outliner.mayWait(e) &&
           std::none_of(&tokens[e.token], &tokens[e.end], [](const Token &p) { return p.is(Tok::LBrace); });
  default:
    return false;
  }
}

// Notes the member at t instead of reading it, if that is possible.
bool Parser::waitInClass(const ClassTree &c, [[maybe_unused]] std::vector<DeclTree *> &members) {
  const hir::Outliner outliner(tokens, u.identifiers);
  hir::OutlineEntry e = outliner.read(t, c.name);
  // A body in the class makes it inline.
  e.is_inline = true;
  if (!e.name || !e.end || u.hasCursor(t, &tokens[e.end]) || !isPlainMember(outliner, e, tokens))
    return false;
  std::vector<Identifier *> others, mentioned;
  outliner.findNames(e, others, mentioned);
  if (!others.empty() || !std::ranges::all_of(mentioned, [&](const Identifier *id) { return isKnown(id); }))
    return false;
#ifndef NDEBUG
  if (checksOutline()) {
    checkNames(u, *scope, e, t->loc, {e.name}, [&] { parseMember(members); });
    return true;
  }
#endif
  if (!scope->waiting) {
    scope->waiting = &u.waiting_names.emplace_back(u, *scope);
    scope->waiting->depth = depth, scope->waiting->delayed = &late;
    open_classes.push(scope->waiting);
  }
  Waiting &w = *scope->waiting;
  e.pack = pack, e.visibility = visibility, e.pushed_attributes = pushed_attributes, e.access = access;
  w.outline.entries.push(e);
  w.states.push({u.num_orders + 1, w.num_late});
  const uint32_t orders = ordersOf(e.end - e.token);
  u.num_orders += orders, w.num_late += orders;
  w.outline.wait(e.name);
  if (e.is_template)
    u.member_templates.insert(e.name);
  t = &tokens[e.end];
  return true;
}

// The outermost class ends: what is read from now on sees all of it.
void Parser::endClasses(size_t first) {
  for (size_t i = first; i != open_classes.size(); ++i) {
    Waiting &w = *open_classes[i];
    w.end_order = u.num_orders, w.delayed = nullptr;
    u.num_orders += w.num_late;
  }
  open_classes.shrink(first);
}

// Reads the body of a function in a header later. It sees what is declared so far.
// In headers, too, whose errors somebody wants to know: read just before the analysis, a body that is no template can
// be freed behind it.
bool Parser::waitWithBody(FunctionTree &f) {
  if (trial_depth || (f.owner && f.owner->function) || !lang.isCXX() || !u.options.lazy_declarations ||
      !(u.cursor || u.client.isInHeader(t->loc)))
    return false;
  const Token *const first = t;
  // At a cursor the end of an initializer can be missing: A() : a(x.
  if (u.cursor && at(Tok::Colon)) {
    const Token *const body =
        std::find_if(t, tokens.end(), [&](const Token &p) { return &p == u.cursor || p.is(Tok::LBrace); });
    if (body == u.cursor)
      return false;
  }
  if (!skipBody())
    return true;
  if (u.hasCursor(first, t)) {
    t = first;
    return false;
  }
  f.is_strict_fp = is_strict_fp;
  f.is_body_waiting = true, f.body_token = rel(first), f.order = u.num_orders + 1;
  u.num_orders += ordersOf(t - first);
  return true;
}

// The state at the beginning of a declaration of a namespace.
void Parser::beginReading(uint32_t first) {
  is_reader = true, is_failed = false, is_half_read = false, base = first, access = Access::Public;
}

void Parser::readBody(FunctionTree &f) {
  beginReading(f.base);
  scope = f.params_scope, t = &tokens[f.base + f.body_token], pack = f.pack(), visibility = f.visibility;
  pushed_attributes = f.pushed_attributes(), is_extern_c = f.specifiers && f.specifiers->is_extern_c;
  Recovery recovery(*this);
  parseFunctionBody(f);
  recovery.goOn();
}

void Parser::read(const Waiting &w, uint32_t number) {
  const hir::OutlineEntry e = w.outline.entries[number];
  beginReading(e.token);
  scope = &w.scope, t = &tokens[e.token];
  pack = e.pack, visibility = e.visibility, pushed_attributes = e.pushed_attributes;
  is_extern_c = e.is_extern_c, is_single_linkage = e.is_single_linkage;
  Recovery recovery(*this);
  parseTopLevel();
  if (!is_failed && t != &tokens[e.end])
    u.unsupported(tokens[e.token].loc, "declaration of this form in a header");
  recovery.goOn();
}

void Parser::readMember(Waiting &w, uint32_t number) {
  const hir::OutlineEntry e = w.outline.entries[number];
  auto &c = *as<ClassTree>(w.scope.owner);
  beginReading(c.base);
  scope = &w.scope, cls = &c, depth = w.depth, access = e.access;
  t = &tokens[e.token], pack = e.pack, visibility = e.visibility, pushed_attributes = e.pushed_attributes;
  is_extern_c = is_single_linkage = false;
  OwnedVec<Delayed> own;
  delayed = &own;
  Recovery recovery(*this);
  parseMember(w.members);
  if (!is_failed && t != &tokens[e.end])
    u.unsupported(tokens[e.token].loc, "member of this form in a header");
  recovery.goOn();
  delayed = nullptr;
  if (w.delayed) {
    w.delayed->append(own);
  } else if (!own.empty()) {
    u.num_orders = w.end_order + w.states[number].late_order;
    readDelayed(own);
  }
  cls = nullptr, depth = 0;
}

// Whether one that is not being read has the name.
bool Waiting::has(const Identifier &name) const {
  const uint32_t first = outline.find(&name);
  for (uint32_t link = first ? outline.links[first - 1].unread : 0; link; link = outline.links[link - 1].next)
    if (const State &s = states[outline.links[link - 1].entry]; !s.is_read && s.order <= u.num_orders)
      return true;
  return false;
}

void Waiting::read(const Identifier &name) {
  const uint32_t first = outline.find(&name);
  for (uint32_t link = first ? outline.links[first - 1].unread : 0, next; link; link = next) {
    const uint32_t i = outline.links[link - 1].entry;
    // Code behind a class sees all of its members, and a member declaration only those in front of it. Reading a later
    // member for it would read it before the earlier ones are declared.
    if (states[i].order > u.num_orders && (!end_order || u.num_orders < end_order))
      break;
    if (!std::exchange(states[i].is_read, true))
      u.read(*this, i);
    next = outline.links[link - 1].next;
    if (uint32_t &unread = outline.links[first - 1].unread; unread == link)
      unread = next, --name.num_waiting;
  }
  // The namespace around an inline one may specialize its templates.
  if (scope.is_inline && scope.parent->waiting && this == scope.waiting)
    scope.parent->waiting->read(name);
}

template <class F> void Unit::withReader(uint32_t order, F fn) {
  if (num_readers == readers.size())
    readers.push_back(std::make_unique<Parser>(*this));
  Parser &reader = *readers[num_readers++];
  const uint32_t outer_orders = std::exchange(num_orders, order);
  const uint32_t outer_seen = std::exchange(seen_order, at_reader);
  const bool has_failed = std::exchange(loud.has_failed, false);
  fn(reader);
  loud.has_failed |= has_failed;
  num_orders = outer_orders, seen_order = outer_seen, --num_readers;
  keepTrees();
}

void Unit::read(Waiting &w, uint32_t number) {
  withReader(w.states[number].order, [&](Parser &reader) {
    w.scope.kind == Scope::Class ? reader.readMember(w, number) : reader.read(w, number);
  });
  ++num_read, ++num_lasting;
}

void Unit::readMembers(ClassTree &c) {
  if (Waiting *const w = c.inner ? c.inner->waiting : nullptr)
    for (uint32_t i = 0; i != w->states.size(); ++i)
      if (!std::exchange(w->states[i].is_read, true))
        read(*w, i);
  joinMembers(c);
}

void Unit::joinMembers(ClassTree &c) {
  Waiting *const w = c.inner ? c.inner->waiting : nullptr;
  if (!w)
    return;
  if (w->members.empty())
    return;
  std::vector<DeclTree *> members(c.members.begin(), c.members.end());
  members.insert(members.end(), w->members.begin(), w->members.end());
  std::ranges::stable_sort(members, {}, [](const DeclTree *m) { return m->extent.first; });
  c.members = arena.copy(std::span<DeclTree *const>(members)), w->members.clear();
}

void Unit::readBody(FunctionTree &f) {
  if (!std::exchange(f.is_body_waiting, false))
    return;
  withReader(f.order, [&](Parser &reader) { reader.readBody(f); });
  ++num_lasting;
}

void Unit::createSymbol(ParamTree &p) {
  auto &f = *as<FunctionTree>(p.scope->owner);
  Symbol *s = trees.create<Symbol>();
  s->kind = SymbolKind::Variable, s->name = p.name, s->tree = &p, s->is_local = true, s->setFunction(&f);
  s->slot = f.num_slots++, s->depth = p.depth, s->is_templated = p.depth, s->is_pack = p.is_pack;
  s->order = p.order, s->scope = p.scope, s->is_broken = p.type->mask & HasError;
  p.symbol = s;
  if (p.name)
    p.scope->add(*s, trees);
}

Unit::BodyReader::BodyReader(Unit &u, FunctionTree &f, bool is_pattern)
    : u(u), f(f), stays(f.is_templated && !is_pattern) {
  if (std::exchange(f.is_body_waiting, false)) {
    is_skipped = true;
    // They stay when the body is freed.
    if (std::exchange(f.params_scope->has_waiting_params, false))
      for (ParamTree *p : waitingParams(f))
        if (p->name && !p->symbol)
          u.createSymbol(*p);
    own = u.startBody(f);
    u.withReader(f.order, [&](Parser &reader) { reader.readBody(f); });
  } else if (!f.is_templated && u.last_body.function == &f && u.last_body.end == u.trees.mark()) {
    own = u.last_body;
  }
}

Unit::BodyReader::~BodyReader() {
  if (!own.function)
    return;
  // One that stays is not to go with a body around it.
  if (stays || u.references || u.num_lasting != own.num_lasting) {
    ++u.num_lasting;
    return;
  }
  f.body = nullptr, f.body_scope = nullptr, f.inits = {};
  // A body that was skipped can be read again: nothing in it stays.
  f.is_body_waiting = f.is_templated || is_skipped;
  u.trees.rewind(own.start);
  u.kept = own.kept, u.num_kept = own.num_kept;
  if (f.is_body_waiting)
    u.readers[u.num_readers]->forgetNames();
}

bool Unit::readDefinitions(const DeclTree *t) {
  if (waiting_names.empty() || !t)
    return false;
  const size_t before = num_read;
  // The definition may name the class or namespace around first, also in that namespace.
  std::array<const Identifier *, 16> path;
  size_t num = 0;
  if (const Identifier *name = t->name) {
    const bool is_tag = t->kind == DeclTreeKind::Class || t->kind == DeclTreeKind::Enum;
    path[num++] = is_tag && name->tag ? static_cast<const Identifier *>(name->tag) : name;
  }
  for (const Scope *s = t->scope; s; s = s->parent) {
    const Scope &real = s->real() ? *s->real() : *s;
    const Identifier *name = nullptr;
    if (real.kind == Scope::Class)
      name = real.owner->name;
    else if (real.kind == Scope::Namespace && real.symbol())
      name = real.symbol()->name;
    if (name && num != path.size())
      path[num++] = name;
    if (real.kind == Scope::Namespace && real.waiting)
      for (size_t i = 0; i != num; ++i) {
        real.find(path[i]);
        for (Waiting *const w : {real.waiting->classes, real.waiting->functions})
          if (w && path[i]->num_waiting)
            w->read(*path[i]);
      }
  }
  return num_read != before;
}
} // namespace lamvil::front
