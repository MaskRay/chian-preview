//===- Templates.cpp - Declarations of templates and their arguments ------===//
// A template is its tokens: an instantiation reads them again with the names of the parameters bound to the arguments.
// Only the declarations of function templates and the arguments of partial specializations have dependent types.
#include "Parse/Templates.h"
#include "HIR/Mangle.h"

using namespace lamvil;
using namespace lamvil::hir;

Parser::DepthGuard::DepthGuard(Parser &p, uint32_t depth)
    : p(p), previous(std::exchange(p.instantiation_depth, depth)) {
  if (p.instantiation_depth > 1024 && !p.failed()) {
    p.trial_depth = 0;
    p.fail(p.t->loc, "recursive template instantiation exceeded maximum depth of 1024");
  }
}

Parser::InstantiationGuard::InstantiationGuard(Parser &p, uint32_t token, DeclScope *names, bool is_immediate)
    : p(p), outer_c(std::exchange(p.is_extern_c, false)),
      outer_specialization(std::exchange(p.is_specialization, false)),
      outer_single(std::exchange(p.is_single_linkage, false)), outer_pack(std::exchange(p.pack, 0)),
      outer_probing(std::exchange(p.is_probing_names, false)),
      outer_namespace_wanted(std::exchange(p.is_namespace_wanted, false)),
      outer_scope_wanted(std::exchange(p.is_scope_wanted, false)), guard(p, &p.tokens[token], names),
      depth_guard(p, p.instantiation_depth + 1) {
  if (is_immediate)
    p.trial_depth = guard.context().trial_depth, p.checks_types = true;
}

Parser::InstantiationGuard::~InstantiationGuard() {
  p.is_extern_c = outer_c, p.is_specialization = outer_specialization, p.is_single_linkage = outer_single;
  p.pack = outer_pack, p.is_probing_names = outer_probing;
  p.is_namespace_wanted = outer_namespace_wanted, p.is_scope_wanted = outer_scope_wanted;
}

//===----------------------------------------------------------------------===//
// Parameters and their names
//===----------------------------------------------------------------------===//

DeclScope *Parser::createScope(DeclScope *parent) {
  DeclScope *s = arena.create<DeclScope>();
  s->kind = DeclScope::Template;
  s->parent = parent;
  s->depth = parent->depth;
  return s;
}

// What a parameter stands for with the argument.
Decl *Parser::declarationOf(Identifier *name, const TemplateArg &a) {
  switch (a.kind) {
  case TemplateArg::Type:
    return create<Decl>(DeclKind::Typedef, 0, name, a.type);
  case TemplateArg::Template: {
    auto *u = create<UsingDecl>(DeclKind::Using, 0, name, {});
    u->target = const_cast<Decl *>(a.decl);
    return u;
  }
  case TemplateArg::Pack: {
    auto *p = create<PackDecl>(DeclKind::Pack, 0, name, {});
    std::vector<Decl *> elements;
    for (const TemplateArg &e : a.elements())
      elements.push_back(declarationOf(name, e));
    p->elements = arena.copy(std::span<Decl *const>(elements));
    return p;
  }
  default: {
    auto *v = create<ValueDecl>(DeclKind::Value, 0, name, a.type);
    v->arg = a;
    return v;
  }
  }
}

void Parser::bindArgument(DeclScope &s, const TemplateParam &p, const TemplateArg &a) {
  if (!p.name)
    return;
  Decl *d = declarationOf(p.name, a);
  if (a.kind == TemplateArg::Template && !a.value &&
      std::any_of(p.params.begin(), p.params.end(), [](const TemplateParam &q) { return q.default_token; })) {
    auto *alias = create<Template>(DeclKind::Template, 0, p.name, {});
    alias->template_kind = Template::Alias;
    alias->params = p.params, alias->outer = &s;
    alias->target = static_cast<Template *>(targetOf(d));
    d = alias;
  }
  declare(d, s);
}

// The names of the first parameters, as many as there are arguments.
DeclScope *Parser::bindArguments(DeclScope *parent, TemplateParams params, std::span<const TemplateArg> args) {
  DeclScope *s = createScope(parent);
  for (size_t i = 0; i != std::min(params.size(), args.size()); ++i)
    if (args[i].kind != TemplateArg::None)
      bindArgument(*s, params[i], args[i]);
  return s;
}

// What a parameter that is a template stands for in the declaration.
Template *Parser::paramTemplate(unsigned level, unsigned index, Identifier *name) {
  Template *&p = param_templates[uint64_t(level) << 32 | index];
  if (!p) {
    p = create<Template>(DeclKind::Template, 0, name, {});
    p->template_kind = Template::Param;
    p->index = uint64_t(level) << 32 | index;
  }
  return p;
}

// T::template U. The number is that of no parameter: nothing is deduced for it.
Template *Parser::dependentTemplate(QualType name) {
  const uint64_t index = uint64_t(1) << 63 | reinterpret_cast<uintptr_t>(name.raw()->canonical);
  Template *&p = param_templates[index];
  if (!p) {
    p = create<Template>(DeclKind::Template, 0, name->name, {});
    p->template_kind = Template::Param;
    p->index = index, p->dependent = name;
  }
  return p;
}

TemplateArg Parser::dependentArg(const TemplateParam &p, unsigned level, unsigned index) {
  TemplateArg a;
  if (p.kind == TemplateParam::Type) {
    a.kind = TemplateArg::Type;
    a.type = types.templateParam(level, index, p.is_pack, p.name);
  } else if (p.kind == TemplateParam::Template) {
    a.kind = TemplateArg::Template;
    a.decl = paramTemplate(level, index, p.name);
    a.value = 1;
  } else {
    a.kind = TemplateArg::Tokens;
    a.type = p.type;
    a.text = specialName("T" + std::to_string(level) + "_" + std::to_string(index));
    a.param = index + 1;
    a.count = p.is_pack;
  }
  return a;
}

TemplateArg Parser::packOf(std::span<const TemplateArg> elements) {
  TemplateArg a;
  a.kind = TemplateArg::Pack;
  a.count = elements.size();
  a.pack = arena.copy(elements).data();
  return a;
}

// The concept whose name begins at `p`, or null. `after`: behind its arguments.
Template *Parser::conceptAt(const Token *p, const Token *&after, bool *half) {
  if (options.lang.standard < LangOptions::CXX20 || (!p->is(Tok::Identifier) && !p->is(Tok::ColonColon)))
    return nullptr;
  Trial trial(*this);
  t = p;
  QualifiedName q;
  if (!parseScope(q) || q.is_parsed || !at(Tok::Identifier))
    return nullptr;
  q.name = t->ident;
  Template *tmpl = q.scope_type ? nullptr : templateAmong(lookupName(q));
  if (failed() || !tmpl || tmpl->template_kind != Template::Concept)
    return nullptr;
  after = t + 1;
  if (after->is(Tok::Less))
    after = afterTemplateArgs(after, half);
  return after ? tmpl : nullptr;
}

// Whether "auto" before `p` only stands for the type behind "->", as in auto (*f)() -> int.
bool Parser::hasTrailingResult(const Token *p) {
  if (p->is(Tok::Identifier))
    ++p;
  if (!p->is(Tok::LParen))
    return false;
  while (p->is(Tok::LParen) || p->is(Tok::Const) || p->is(Tok::Volatile) || p->is(Tok::Noexcept))
    p = p->is(Tok::LParen) ? afterBracket(p) : p + 1;
  return p->is(Tok::Arrow);
}

// "auto" in the parameters of a function: a parameter of its template, or the argument for that.
QualType Parser::inventedType(const Token *constraint) {
  if (invented) {
    const Token *p = t + 1;
    while (p->is(Tok::Amp) || p->is(Tok::AmpAmp) || p->is(Tok::Star) || p->is(Tok::Const) || p->is(Tok::Volatile))
      ++p;
    TemplateParam param;
    param.is_pack = p->is(Tok::Ellipsis);
    param.is_invented = true;
    param.has_constraint = constraint;
    if (const Token *after; constraint)
      param.concept_decl = conceptAt(constraint, after);
    param.declaration = constraint ? indexOf(constraint) : 0;
    num_packs += param.is_pack;
    invented->push_back(param);
    return types.templateParam(0, invented->size() - 1, param.is_pack, nullptr);
  }
  if (num_autos >= auto_args.size())
    return types.get(TypeKind::Auto);
  const TemplateArg &a = auto_args[num_autos++];
  if (a.kind != TemplateArg::Pack)
    return a.type;
  if (pack_index < 0 || size_t(pack_index) >= a.count) {
    fail(t->loc, "pack expansion contains parameter packs that have different lengths");
    return types.intType();
  }
  return a.pack[pack_index].type;
}

TemplateParam Parser::parseTemplateParam(unsigned level) {
  TemplateParam p;
  Attributes ignored;
  parseAttributes(ignored);
  p.loc = t->loc;
  auto is_end = [](const Token &x) {
    return x.is(Tok::Comma) || x.is(Tok::Greater) || x.is(Tok::GreaterGreater) || x.is(Tok::Equal);
  };
  auto parse_name = [&] {
    p.is_pack = accept(Tok::Ellipsis);
    if (at(Tok::Identifier)) {
      p.name = t->ident;
      next();
    }
  };
  if (accept(Tok::Template)) {
    p.kind = TemplateParam::Template;
    expect(Tok::Less);
    std::vector<TemplateParam> inner;
    {
      NamesGuard guard(*this, createScope(names));
      parseTemplateParams(level + 1, inner);
      if (accept(Tok::Requires)) {
        p.declaration = indexOf(t);
        skipConstraint();
      }
    }
    p.params = copyParams(inner);
    if (!accept(Tok::Class))
      expect(Tok::Typename);
    parse_name();
    return p;
  }
  if ((at(Tok::Class) || at(Tok::Typename)) &&
      (is_end(peek()) || peek().is(Tok::Ellipsis) || (peek().is(Tok::Identifier) && is_end(peek(2))))) {
    next();
    parse_name();
    return p;
  }
  const Token *after = nullptr;
  p.declaration = indexOf(t);
  if (bool half = false; const Template *tmpl = conceptAt(t, after, &half)) {
    p.concept_decl = tmpl;
    p.has_constraint = true;
    if (!after->is(Tok::Auto) && !after->is(Tok::Decltype)) {
      if (!checkTypeConcept(*tmpl, t, after))
        return p;
      t = after, is_half_read = half;
      parse_name();
      return p;
    }
  }
  if (failed())
    return p;
  p.kind = TemplateParam::Value;
  DeclSpec spec;
  spec.place = "a type specifier";
  parseSpecifiers(spec);
  if (spec.is_implicit_int && !failed())
    fail(t->loc, "expected a parameter of a template");
  Declarator d;
  d.loc = t->loc;
  if (!failed())
    parseDeclarator(spec.type, d, /*is_abstract_allowed=*/true);
  if (failed())
    return p;
  p.type = adjustParameter(d.type).unqualified();
  if (!checkValueParam(p.type, d.loc))
    return p;
  p.name = d.name;
  p.is_pack = d.is_pack;
  return p;
}

// template <class... T> struct A { template <T... N> struct B; }: in A<int, char> it has two arguments of these types.
bool Parser::parseFixedPack(unsigned level, TemplateParam &p) {
  const Token *const start = t, *dots = t;
  while (dots->is(Tok::Template) && dots[1].is(Tok::Less))
    if (dots = afterTemplateArgs(dots + 1); !dots)
      return false;
  dots = ellipsisAfter(dots);
  // C<T>... U is a pack of any types, each with a constraint.
  if (const Token *after; !dots || conceptAt(start, after))
    return false;
  std::vector<const PackDecl *> known;
  findPacks(start, dots, known);
  if (known.empty())
    return false;
  std::vector<TemplateParam> elements;
  const size_t size = packSize(start, dots);
  for (size_t i = 0; i != size && !failed(); ++i) {
    const PackIndexGuard guard(*this, i);
    t = start;
    elements.push_back(parseTemplateParam(level));
  }
  if (failed())
    return true;
  t = dots + 1;
  p.type = types.intType();
  if (!elements.empty())
    p = elements[0];
  p.kind = start->is(Tok::Template) ? TemplateParam::Template : TemplateParam::Value;
  p.loc = start->loc;
  if (at(Tok::Identifier))
    p.name = t->ident, next();
  p.is_pack = p.is_fixed = true;
  p.elements = copyParams(elements);
  return true;
}

// From behind "<" to ">". The names go to the innermost scope.
void Parser::parseTemplateParams(unsigned level, std::vector<TemplateParam> &params) {
  const bool outer_end = std::exchange(is_greater_end, true);
  while (!failed() && !at(Tok::Greater) && !at(Tok::GreaterGreater)) {
    if (TemplateParam fixed; num_packs && parseFixedPack(level, fixed))
      params.push_back(fixed);
    else if (!failed())
      params.push_back(parseTemplateParam(level));
    if (failed())
      break;
    TemplateParam &p = params.back();
    num_packs += p.is_pack;
    if (!checkShadow(p.name, p.loc))
      break;
    if (p.name)
      p.name->names_parameter = true;
    bindArgument(*names, p, dependentArg(p, level, params.size() - 1));
    if (accept(Tok::Equal)) {
      p.default_token = indexOf(t);
      skipInitializer();
      if (p.is_pack && !complain(p.loc, "template parameter pack cannot have a default argument"))
        break;
      if (p.is_pack)
        p.default_token = 0;
    }
    if (!accept(Tok::Comma))
      break;
  }
  is_greater_end = outer_end;
  if (!failed())
    expectGreater();
}

TemplateParams Parser::copyParams(std::span<const TemplateParam> params) {
  const std::span<TemplateParam> own = arena.copy(params);
  for (TemplateParam &p : own)
    if (p.default_token && p.default_names.empty())
      p.default_names = own;
  return own;
}

//===----------------------------------------------------------------------===//
// What depends on parameters
//===----------------------------------------------------------------------===//

// What the name at `p` stands for if that depends on parameters, or null.
const Decl *Parser::dependentDecl(const Token *p) {
  if (!p->is(Tok::Identifier) || p[-1].is(Tok::Dot) || p[-1].is(Tok::Arrow) || p[-1].is(Tok::ColonColon))
    return nullptr;
  const bool outer = std::exchange(is_probing_names, true);
  const Decl *d = targetOf(findUnqualified(p->ident));
  is_probing_names = outer;
  if (!d)
    return nullptr;
  if (d->kind == DeclKind::Pack && pack_index >= 0 &&
      size_t(pack_index) < static_cast<const PackDecl *>(d)->elements.size())
    d = targetOf(elementOfPack(const_cast<Decl *>(d)));
  switch (d->kind) {
  case DeclKind::Typedef:
  case DeclKind::Variable:
    return d->type->is_dependent ? d : nullptr;
  case DeclKind::Value:
    return static_cast<const ValueDecl *>(d)->arg.isDependent() ? d : nullptr;
  case DeclKind::Template:
    return static_cast<const Template *>(d)->template_kind == Template::Param ? d : nullptr;
  case DeclKind::Pack:
    // Of an alias whose arguments depend on parameters.
    for (const Decl *e : static_cast<const PackDecl *>(d)->elements) {
      e = targetOf(const_cast<Decl *>(e));
      if (e->kind == DeclKind::Typedef
              ? e->type->is_dependent
              : e->kind != DeclKind::Value || static_cast<const ValueDecl *>(e)->arg.isDependent())
        return d;
    }
    return nullptr;
  default:
    return nullptr;
  }
}

bool Parser::isDependent(const Token *p, const Token *end) {
  if (is_signature)
    for (; p != end; ++p)
      if (dependentDecl(p))
        return true;
  return false;
}

// Brackets have the place of the other one instead of a text.
std::string_view Parser::spellingOf(const Token &p) {
  return isPunctuator(p.kind) || isKeyword(p.kind) ? std::string_view(spelling(p.kind)) : textOf(p);
}

// The same for two declarations of a template, although their parameters have other names.
Identifier *Parser::canonicalText(const Token *p, const Token *end) {
  std::string text;
  auto add_arg = [&](auto &self, const Decl *d) -> void {
    d = targetOf(const_cast<Decl *>(d));
    if (d->kind == DeclKind::Typedef)
      text += mangleType(d->type);
    else if (d->kind == DeclKind::Value && static_cast<const ValueDecl *>(d)->arg.kind == TemplateArg::Tokens)
      text += "(" + std::string(static_cast<const ValueDecl *>(d)->arg.text->name) + ")";
    else if (d->kind == DeclKind::Value)
      text += std::to_string((long long)static_cast<const ValueDecl *>(d)->arg.value);
    else if (d->kind == DeclKind::Variable)
      text += "fp" + std::to_string(static_cast<const Variable *>(d)->list_depth) + "_" +
              std::to_string(static_cast<const Variable *>(d)->local_number);
    else if (d->kind == DeclKind::Template)
      text += "TT" + std::to_string(static_cast<const Template *>(d)->index);
    else if (d->kind == DeclKind::Pack)
      for (const Decl *e : static_cast<const PackDecl *>(d)->elements)
        self(self, e), text += ',';
  };
  // X<args> up to its last "::" or as a whole: written as a type, so that aliases do not show.
  auto add_template_id = [&]() -> const Token * {
    if (!p->is(Tok::Identifier) || !(p[1].is(Tok::Less) || p[1].is(Tok::ColonColon)) || p[-1].is(Tok::Dot) ||
        p[-1].is(Tok::Arrow) || p[-1].is(Tok::ColonColon))
      return nullptr;
    Trial trial(*this);
    const Token *const outer = std::exchange(t, p);
    const bool half = std::exchange(is_half_read, false);
    QualifiedName q;
    QualType type;
    if (parseScope(q) && (q.is_parsed || q.scope_type)) {
      type = q.scope_type;
      if (q.is_parsed && q.tmpl) {
        const bool is_type = q.tmpl->template_kind == Template::Class || q.tmpl->template_kind == Template::Alias;
        type = is_type ? typeOfTemplateId(*q.tmpl, q.args, q.loc)
                       : types.templateId(q.tmpl, arena.copy(std::span<const TemplateArg>(q.args)));
      } else if (q.is_parsed) {
        type = types.dependentName(q.scope_type, q.name, q.args);
      }
    }
    const Token *after = std::exchange(t, outer);
    // Half of ">>" may only be behind all of it.
    const bool is_whole = !std::exchange(is_half_read, half) || after == end;
    if (failed() || !type || !type->is_dependent || !is_whole || after > end)
      return nullptr;
    trial.succeed();
    // The name of a function or variable is mangled as it is written.
    if (type->kind == TypeKind::TemplateId && q.tmpl && q.tmpl->template_kind != Template::Class &&
        p[1].is(Tok::ColonColon))
      text += "::";
    text += mangleType(type);
    return after;
  };
  // Names that are something else in each instance of the class around it.
  auto add_known = [&](const Token *p) {
    if (!p->is(Tok::Identifier) || p[-1].is(Tok::Dot) || p[-1].is(Tok::Arrow) || p[-1].is(Tok::ColonColon))
      return false;
    const bool outer = std::exchange(is_probing_names, true);
    const Decl *d = findUnqualified(p->ident);
    is_probing_names = outer;
    if (d && d->is_injected && isInTemplate(*targetOf(const_cast<Decl *>(d))->type->record))
      text += mangleType(targetOf(const_cast<Decl *>(d))->type) + "::";
    if (!d || !d->scope || d->is_injected)
      return false;
    if (d->scope->kind == DeclScope::Template && d->kind == DeclKind::Using) {
      text += "T" + qualifiedName(*targetOf(const_cast<Decl *>(d)));
      return true;
    }
    if (d->scope->kind == DeclScope::Template) {
      add_arg(add_arg, d);
      return true;
    }
    if (d->scope->kind == DeclScope::Class && !static_cast<const Record *>(d->scope->owner)->is_local &&
        isInTemplate(*static_cast<const Record *>(d->scope->owner)))
      text += mangleType(d->scope->owner->type) + "::";
    return false;
  };
  while (p != end) {
    text += text.empty() ? "" : " ";
    if (const Token *after = add_template_id()) {
      p = after;
      continue;
    }
    if (const Decl *d = dependentDecl(p))
      add_arg(add_arg, d);
    else if (!add_known(p))
      text += spellingOf(*p);
    ++p;
  }
  return specialName(text);
}

// T::name as if it was a type, or null if the tokens are something else.
QualType Parser::dependentMember(const Token *p, const Token *end) {
  if (!p->is(Tok::Identifier) || !end[-1].is(Tok::Identifier) || !end[-2].is(Tok::ColonColon))
    return {};
  Trial trial(*this);
  const Token *const outer = std::exchange(t, p);
  const bool half = std::exchange(is_half_read, false);
  const QualType type = parseTypeOfName(true);
  const bool is_whole = !failed() && t == end;
  t = outer, is_half_read = half;
  return trial.succeed() && is_whole && type && type->kind == TypeKind::DependentName ? type : QualType();
}

TemplateArg Parser::dependentValue(const Token *p, const Token *end) {
  if (p + 1 == end)
    if (const Decl *d = dependentDecl(p); d && d->kind == DeclKind::Value)
      return static_cast<const ValueDecl *>(d)->arg;
  TemplateArg a;
  a.kind = TemplateArg::Tokens;
  a.text = encodedText(p, end);
  a.param = 0;
  a.member = dependentMember(p, end);
  return a;
}

//===----------------------------------------------------------------------===//
// Arguments
//===----------------------------------------------------------------------===//

// Whether values of the type can be arguments of templates.
bool Parser::isStructural(QualType type) {
  while (type->isArray())
    type = type.element();
  if (!type->isRecord())
    return type->isScalar() || type->isLValueReference();
  if (!completeRecord(*type->record))
    return false;
  const Record &r = *type->record;
  if (r.is_lambda)
    return r.fields.empty();
  return r.is_literal && !r.has_mutable_field && r.virtual_bases.empty() &&
         std::all_of(r.bases.begin(), r.bases.end(),
                     [&](const BaseClass &b) { return b.access == Access::Public && isStructural(b.record->type); }) &&
         std::all_of(r.fields.begin(), r.fields.end(),
                     [&](const Field *f) { return f->access == Access::Public && isStructural(f->type); });
}

// The object with the value `e` of a class: arguments with equal values are the same variable. Returns false if the
// value is no constant.
bool Parser::objectArgument(NodeId e, TemplateArg &a) {
  const QualType type = typeOf(e).unqualified();
  const SourceLoc loc = locOf(e);
  auto has_union = [](auto &self, QualType t) -> bool {
    while (t->isArray())
      t = t.element();
    return t->isRecord() && (t->record->is_union ||
                             std::any_of(t->record->fields.begin(), t->record->fields.end(),
                                         [&](const Field *f) { return self(self, f->type); }) ||
                             std::any_of(t->record->bases.begin(), t->record->bases.end(),
                                         [&](const BaseClass &b) { return self(self, b.record->type); }));
  };
  if (has_union(has_union, type)) {
    unsupported(loc, "template argument with a union");
    return false;
  }
  const std::unique_ptr<ConstantObject> object = interpreter.evaluateObject(*body, e);
  if (!object || failed() || !interpreter.hasConstantDestruction(*object, type, loc))
    return false;
  // It stays when a trial fails.
  ++num_initializers;
  Body *const outer = std::exchange(body, &unit.globals);
  auto *v = create<Variable>(DeclKind::Variable, loc, nullptr, type.with(QualType::Const));
  v->init = objectNode(*object, type, loc);
  v->body = body;
  bool is_external = hasExternalName(type);
  for (NodeId part = v->init; part != NodeId::None; part = NodeId::None)
    for (uint32_t i = 0; i != uint32_t(node(part).c); ++i)
      if (ConstantValue x; evaluate(*body, body->inits[uint32_t(node(part).b) + i].value, x) && x.decl)
        is_external &= hasExternalName(*x.decl);
  body = outer;
  if (v->init == NodeId::None || failed())
    return false;
  std::string symbol = mangleObject(*v);
  Variable *&known = argument_objects[{type->canonical, symbol}];
  if (!known) {
    known = v;
    v->attrs.ownRare(arena).asm_name = arena.save(std::string_view(symbol));
    v->linkage = is_external ? Linkage::External : Linkage::Internal;
    v->is_constexpr = v->is_defined = v->is_inline = true;
    v->is_linkonce = is_external;
    unit.definitions.push_back(v);
  }
  a = {};
  a.kind = TemplateArg::Object, a.type = type, a.decl = known;
  return true;
}

// The value `e` of the type as an argument. Returns false if it is none.
bool Parser::argumentOf(NodeId e, QualType type, TemplateArg &a) {
  a = {};
  a.type = type.unqualified();
  if (type->isReference()) {
    // The value of the reference is the address of the object.
    ConstantValue v;
    if (!evaluate(*body, e, v) || !v.decl)
      return false;
    a.kind = TemplateArg::Address, a.decl = v.decl, a.value = v.bits;
    return true;
  }
  if (type->isInteger()) {
    a.kind = TemplateArg::Integer;
    return constantInteger(e, a.value);
  }
  if (type->kind == TypeKind::NullPtr) {
    a.kind = TemplateArg::Integer;
    return true;
  }
  if (type->isFloat()) {
    ConstantValue v;
    a.kind = TemplateArg::Integer;
    const bool is_constant = evaluate(*body, e, v);
    a.value = __int128(v.bits);
    return is_constant;
  }
  if (type->isRecord())
    return isStructural(type) && objectArgument(e, a);
  if (type->isMemberPointer()) {
    const Body *b = body;
    const Node *n = &node(e);
    while (true) {
      if (n->is(NodeKind::Cast)) {
        n = &(*b)[n->a];
        continue;
      }
      // The value of a constant.
      const Decl *d = n->is(NodeKind::Load) && (*b)[n->a].is(NodeKind::DeclRef) ? (*b)[n->a].decl : nullptr;
      if (!d || d->kind != DeclKind::Variable || !static_cast<const Variable *>(d)->is_constexpr)
        break;
      auto &v = const_cast<Variable &>(static_cast<const Variable &>(*d));
      findInitializer(v);
      if (failed() || v.init == NodeId::None || !v.body)
        return false;
      b = v.body, n = &(*b)[v.init];
    }
    if (n->is(NodeKind::MemberConstant) && n->decl) {
      // A converted constant takes no conversion to another class.
      if (b == body && n->decl->kind == DeclKind::Function && type->params[0]->isRecord() &&
          static_cast<const Function *>(n->decl)->parent != type->params[0]->record)
        return false;
      a.kind = TemplateArg::Address, a.decl = n->decl, a.value = int32_t(n->b);
      return true;
    }
    a.kind = TemplateArg::Integer;
    a.value = type.element()->isFunction() ? 0 : -1;
    return n->is(NodeKind::MemberConstant) || n->is(NodeKind::IntConst);
  }
  if (type->isPointer()) {
    ConstantValue v;
    if (!evaluate(*body, e, v) || v.literal != NodeId::None || v.minus)
      return false;
    a.kind = v.decl ? TemplateArg::Address : TemplateArg::Integer;
    a.decl = v.decl, a.value = v.bits;
    return true;
  }
  return false;
}

// The argument with the value `e`.
TemplateArg Parser::templateArgOf(const TemplateParam *p, NodeId e, SourceLoc loc) {
  TemplateArg a;
  const bool is_value = p && p->kind == TemplateParam::Value;
  QualType known = is_value ? adjustParameter(p->type) : QualType();
  // The name of a class template: the value says which class it is.
  if (is_value && known->kind == TypeKind::TemplateId && known->args.empty() && known->decl)
    deduceInitialized(known, {&e, 1}, node(e).is(NodeKind::BracedList), InitKind::Copy, loc);
  // The type of the parameter may be known: then the value gets it at once.
  if (is_value && !failed() && !known->is_dependent && !containsAuto(known)) {
    e = convertCopy(known, e, "converting a template argument to", loc);
    if (failed())
      return a;
    if (!known->isInteger()) {
      if (known->isRecord() && !isStructural(known))
        fail(loc, "a value of type '" + print(known) + "' is no template argument");
      else if (!argumentOf(e, known, a) && !failed())
        fail(loc, "non-type template argument is not a constant expression");
      return a;
    }
    // A value that the type cannot hold is no argument; convertArgument sees that.
    if (__int128 value; isIntConst(e) || constantInteger(e, value)) {
      argumentOf(e, known, a);
      return a;
    }
    fail(loc, "non-type template argument is not a constant expression");
    return a;
  }
  e = resolveName(e);
  if (failed())
    return a;
  QualType type = typeOf(e);
  // An object that is no constant can only be meant by a reference to it.
  const bool is_for_reference =
      is_value && (p->type->isReference() || (p->type->kind == TypeKind::DecltypeAuto && node(e).isLValue() &&
                                              decltypeOf(e)->isLValueReference()));
  if (type->isFunction() || (type->isArray() && !is_for_reference))
    e = rvalue(e), type = typeOf(e);
  if (type->isRecord() && !is_for_reference && isStructural(type)) {
    if (Trial trial(*this); argumentOf(convertCopy(type.unqualified(), e, "copying", loc), type, a) && trial.succeed())
      return a;
    a = {};
  }
  if (type->isRecord() || (node(e).isLValue() && (is_for_reference || !argumentOf(rvalue(e), type, a)))) {
    if (!node(e).isLValue()) {
      fail(loc, "a value of type '" + print(type) + "' is no template argument" + evaluationNote());
      return a;
    }
    type = types.referenceTo(type, false);
    e = bindReference(type, e, loc);
    if (!failed() && !argumentOf(e, type, a))
      fail(loc, "non-type template argument is not a constant expression");
    return a;
  }
  if (!failed() && !argumentOf(rvalue(e), type, a) && !failed())
    fail(loc, "non-type template argument is not a constant expression");
  return a;
}

// One argument, for the parameter `p` if that is known.
TemplateArg Parser::parseTemplateArg(const TemplateParam *p) {
  const Token *const start = t;
  const bool half = is_half_read;
  TemplateArg a;
  if (isTypeName(*t) && !failed()) {
    Trial trial(*this);
    const QualType type = parseTypeName();
    if (!failed() && (at(Tok::Comma) || at(Tok::Greater) || at(Tok::GreaterGreater) || at(Tok::Ellipsis))) {
      trial.succeed();
      // Not "Name<>".
      if (type->kind == TypeKind::TemplateId && type->args.empty() && t[-1].is(Tok::Identifier)) {
        a.kind = TemplateArg::Template;
        const auto *tmpl = static_cast<const Template *>(type->decl);
        a.decl = tmpl->target ? tmpl->target : tmpl;
        a.value = tmpl->template_kind == Template::Param;
        return a;
      }
      a.kind = TemplateArg::Type;
      a.type = type;
      return a;
    }
  }
  if (failed())
    return a;
  t = start, is_half_read = half;
  if (is_signature) {
    skipInitializer();
    const Token *end = std::exchange(t, start);
    // Behind half of ">>" the ellipsis is one of the arguments between the inner <>.
    if (!is_half_read && end[-1].is(Tok::Ellipsis))
      --end;
    if (isDependent(start, end)) {
      if (p && p->kind == TemplateParam::Template) {
        Trial trial(*this);
        QualifiedName q;
        if (parseScope(q) && q.scope_type && !q.scope && !q.is_parsed && at(Tok::Identifier) && t + 1 == end &&
            trial.succeed()) {
          a = TemplateArg::ofTemplate(dependentTemplate(types.dependentName(q.scope_type, t->ident, {})));
          a.value = 1;
          t = end;
          return a;
        }
        t = start;
      }
      a = dependentValue(start, end);
      t = end;
      return a;
    }
    is_half_read = half;
  }
  const SourceLoc loc = t->loc;
  const UnevaluatedGuard guard(*this);
  const NodeId e =
      p && p->kind == TemplateParam::Value && at(Tok::LBrace) ? parseInitializerClause() : parseConditionalExpression();
  return failed() ? a : templateArgOf(p, e, loc);
}

// Whether an element of a pack stands for more of them: it is "x..." with a pack that is not known yet.
static bool isExpansion(const Decl *d) {
  d = targetOf(const_cast<Decl *>(d));
  return d->kind == DeclKind::Typedef
             ? d->type->kind == TypeKind::PackExpansion
             : d->kind == DeclKind::Value && static_cast<const ValueDecl *>(d)->arg.is_expansion;
}

// The elements of an expansion with the pattern that is at the parser, if its packs all have some.
bool Parser::expandKnown(const Token *dots, std::vector<TemplateArg> &args) {
  const Token *const start = t;
  std::vector<const PackDecl *> known;
  findPacks(start, dots, known);
  if (known.empty())
    return false;
  const size_t size = known[0]->elements.size();
  for (const PackDecl *pack : known) {
    if (pack->elements.size() != size)
      return false;
    for (size_t i = 0; i != size; ++i)
      if (targetOf(pack->elements[i])->kind == DeclKind::Template ||
          isExpansion(pack->elements[i]) != isExpansion(known[0]->elements[i]))
        return false;
  }
  for (const Token *p = start; p != dots; ++p)
    if (const Decl *d = dependentDecl(p); d && d->kind != DeclKind::Pack)
      if (d->kind == DeclKind::Typedef ? d->type->kind == TypeKind::TemplateParam && d->type->is_variadic
                                       : d->kind != DeclKind::Value || static_cast<const ValueDecl *>(d)->arg.count)
        return false;
  for (size_t i = 0; i != size && !failed(); ++i) {
    const PackIndexGuard guard(*this, i);
    t = start;
    TemplateArg a = parseTemplateArg(nullptr);
    if (!failed() && t != dots)
      fail(t->loc, "expected '...'");
    if (isExpansion(known[0]->elements[i])) {
      a.is_expansion = true;
      if (a.kind == TemplateArg::Type)
        a.type = types.packExpansion(a.type);
    }
    args.push_back(a);
  }
  if (!failed())
    t = dots + 1;
  return true;
}

// From "<" to ">". Returns false after an error.
bool Parser::parseTemplateArgs(std::vector<TemplateArg> &args, const Template *tmpl) {
  next();
  const bool outer_end = std::exchange(is_greater_end, true), outer_arg = std::exchange(is_template_arg, true);
  const bool outer_prototype = std::exchange(is_in_prototype, false);
  const bool outer_operand = std::exchange(is_address_operand, false);
  MemberName *const outer_member = std::exchange(member_name, nullptr);
  TemplateParam known_param;
  auto param = [&]() -> const TemplateParam * {
    if (!tmpl || tmpl->params.empty())
      return nullptr;
    size_t index = args.size(), i = 0;
    for (; i != tmpl->params.size() && index; ++i) {
      const TemplateParam &p = tmpl->params[i];
      if (p.is_fixed && index < p.elements.size())
        return &p.elements[index];
      index -= p.is_fixed ? p.elements.size() : 1;
    }
    while (i != tmpl->params.size() && tmpl->params[i].is_fixed && tmpl->params[i].elements.empty())
      ++i;
    if (i < tmpl->params.size()) {
      const TemplateParam &p = tmpl->params[i].is_fixed ? tmpl->params[i].elements[0] : tmpl->params[i];
      // template <class T, T V>: the first argument is the type of the second.
      if (p.kind != TemplateParam::Value || !p.type->is_dependent || p.is_pack || is_signature ||
          (p.type->kind == TypeKind::TemplateId && p.type->args.empty()) ||
          (!p.type->isMemberPointer() &&
           std::any_of(args.begin(), args.end(), [](const TemplateArg &a) { return a.kind != TemplateArg::Type; })))
        return &p;
      known_param = p;
      known_param.type = p.type->kind == TypeKind::TemplateParam && p.type->count < args.size()
                             ? args[p.type->count].type
                             : typeOfValueParam(p, bindArguments(tmpl->outer, tmpl->params, args));
      return &known_param;
    }
    return tmpl->params.back().is_pack ? &tmpl->params.back() : nullptr;
  };
  if (!at(Tok::Greater) && !at(Tok::GreaterGreater)) {
    do {
      const Token *const start = t, *const dots = ellipsisAfter(t);
      if (!dots) {
        args.push_back(parseTemplateArg(param()));
        continue;
      }
      if (!isDependent(start, dots)) {
        forEachExpansion(start, [&] { args.push_back(parseTemplateArg(param())); });
        continue;
      }
      if (expandKnown(dots, args))
        continue;
      // Packs that are known are read with the others, when all are.
      std::vector<const PackDecl *> known;
      findPacks(start, dots, known);
      TemplateArg a;
      if (known.empty()) {
        a = parseTemplateArg(nullptr);
        if (!failed() && t != dots)
          fail(t->loc, "expected '...'");
      } else {
        a.kind = TemplateArg::Tokens;
        a.text = encodedText(start, dots);
        a.param = 0;
        t = dots;
      }
      a.is_expansion = true;
      if (a.kind == TemplateArg::Type)
        a.type = types.packExpansion(a.type);
      args.push_back(a);
      if (!failed())
        next();
    } while (!failed() && accept(Tok::Comma));
  }
  is_greater_end = outer_end, is_template_arg = outer_arg;
  is_in_prototype = outer_prototype, is_address_operand = outer_operand;
  member_name = outer_member;
  if (!failed())
    expectGreater();
  return !failed();
}

void Parser::expectGreater() {
  if (at(Tok::GreaterGreater) && !is_half_read) {
    is_half_read = true;
    return;
  }
  if (!at(Tok::Greater) && !at(Tok::GreaterGreater))
    return expect(Tok::Greater);
  is_half_read = false;
  next();
}

// The type of a parameter that depends on those before it, whose names `scope` has.
static bool namesPack(QualType type) {
  while (type.element() && type->kind != TypeKind::PackExpansion)
    type = type.element();
  return type->kind == TypeKind::TemplateParam && type->is_variadic;
}

// `element`: the index if its type names a pack, or -1.
QualType Parser::typeOfValueParam(const TemplateParam &p, DeclScope *scope, int64_t element) {
  const bool outer_signature = is_signature;
  InstantiationGuard guard(*this, p.declaration, scope, /*is_immediate=*/true);
  is_signature = outer_signature, is_greater_end = true;
  if (element >= 0)
    pack_index = element;
  DeclSpec spec;
  parseSpecifiers(spec);
  Declarator d;
  d.loc = t->loc;
  if (!failed())
    parseDeclarator(spec.type, d, /*is_abstract_allowed=*/true);
  return failed() ? types.intType() : adjustParameter(d.type).unqualified();
}

// Makes `a` an argument for the parameter, whose type is `type` if it is a value. Returns false if it cannot be one.
bool Parser::convertArgument(const TemplateParam &p, QualType type, TemplateArg &a) {
  if (a.kind == TemplateArg::Tokens && a.is_expansion)
    return true;
  if (p.kind == TemplateParam::Type)
    return a.kind == TemplateArg::Type;
  if (p.kind == TemplateParam::Template) {
    // The name of a class inside of it is a template, too.
    if (a.kind == TemplateArg::Type && a.type->isRecord() && a.type->record->instance &&
        a.type->record->instance->from) {
      const Decl *from = a.type->record->instance->from;
      a = TemplateArg::ofTemplate(from);
    }
    return a.kind == TemplateArg::Template;
  }
  if (a.kind == TemplateArg::Tokens) {
    if (!a.type)
      a.type = type;
    return true;
  }
  const bool is_value =
      a.kind == TemplateArg::Integer || a.kind == TemplateArg::Address || a.kind == TemplateArg::Object;
  if (!is_value || type->is_dependent)
    return is_value;
  if (containsAuto(type))
    return type->isAuto() || type->kind == a.type->kind;
  if (a.kind == TemplateArg::Object && !type->isRecord() && type->kind != TypeKind::TemplateId) {
    // A constant of a class whose conversion function gives the value.
    Trial trial(*this);
    const UnevaluatedGuard guard(*this);
    const NodeId object = reference(static_cast<const Variable *>(a.decl), 0);
    TemplateArg converted;
    if (argumentOf(convertCopy(type, object, "converting a template argument to", 0), type, converted) &&
        trial.succeed())
      a = converted;
    return a.kind != TemplateArg::Object;
  }
  if (a.kind == TemplateArg::Object)
    return a.type->canonical == type->canonical || (type->kind == TypeKind::TemplateId && a.type->record->instance &&
                                                    a.type->record->instance->from == type->decl);
  if (a.kind == TemplateArg::Address) {
    if (type->isReference() ? !a.type->isReference() || !isSimilar(type.element(), a.type.element())
                            : !isSimilar(type, a.type))
      return false;
    a.type = type;
    return true;
  }
  if (a.type->canonical == type->canonical)
    return true;
  if (type->isPointer() || type->isMemberPointer() || type->kind == TypeKind::NullPtr) {
    if (a.type->kind != TypeKind::NullPtr)
      return false;
    a.value = type->isMemberPointer() && !type.element()->isFunction() ? -1 : 0;
    a.type = type;
    return true;
  }
  if (!type->isInteger() || !a.type->isInteger() || type->isEnum() ||
      (a.type->isEnum() && a.type->enumeration->is_scoped))
    return false;
  const __int128 value = __int128(wrap(a.value, type));
  if (value != a.value)
    return false;
  a.type = type.unqualified();
  return true;
}

// `before`: the arguments of the parameters in front of it.
TemplateArg Parser::defaultTemplateArg(const Template &tmpl, const TemplateParam &p, QualType type,
                                       std::span<const TemplateArg> before) {
  DeclScope *scope = bindArguments(tmpl.outer, p.default_names, before);
  const bool has_dependent = std::any_of(before.begin(), before.end(), [](auto &a) { return a.isDependent(); });
  InstantiationGuard guard(*this, p.default_token, scope, /*is_immediate=*/true);
  is_signature = has_dependent, is_greater_end = true;
  TemplateParam known = p;
  known.type = type;
  return parseTemplateArg(&known);
}

static const char *kindOf(const Template &tmpl) {
  static const char *const names[] = {"class template",    "function template", "alias template",
                                      "variable template", "concept",           "template template parameter"};
  return names[tmpl.template_kind];
}

static bool hasConstraint(TemplateParams params) {
  return std::any_of(params.begin(), params.end(), [](const TemplateParam &p) { return p.has_constraint; });
}

// [temp.arg.template]: what `p` can be given, `a` can be. `outer`: where `p` is declared.
bool Parser::checkTemplateArgument(const TemplateParam &p, const Template &a, DeclScope *outer, SourceLoc loc) {
  if (a.template_kind == Template::Param || a.params.empty() || p.params.empty())
    return true;
  auto wrong_number = [&](const char *what) {
    return failTo(loc, std::string("too ") + what + " template arguments for " + kindOf(a) + " '" +
                           std::string(a.name->name) + "'");
  };
  auto check_value = [&](const TemplateParam &given, QualType to) {
    const QualType from = given.type;
    if (from->is_dependent || to->is_dependent || containsAuto(from) || containsAuto(to) || isSame(from, to) ||
        from->isRecord() || to->isRecord())
      return true;
    const bool to_bool = to->isBool(), from_scoped = from->isEnum() && from->enumeration->is_scoped;
    const bool fits =
        to->isInteger() && from->isInteger() &&
        (isSigned(from) == isSigned(to) ? widthOf(from) <= widthOf(to) : isSigned(to) && widthOf(from) < widthOf(to));
    const std::string types_text = "'" + print(from) + "' to '" + print(to) + "'";
    if (to->isInteger() && !to->isEnum() && from->isInteger() && !from_scoped) {
      if (!from->isBool() && !from->isEnum() && (to_bool || !fits))
        return failTo(given.loc,
                      "non-type parameter of template template parameter cannot be narrowed from type " + types_text);
      return true;
    }
    if ((to->isPointer() && from->isInteger() && !from->isEnum()) || (to_bool && from->isPointer()))
      return failTo(given.loc, "conversion from " + types_text + " is not allowed in a converted constant expression");
    const QualType object = from->isReference() ? from.element() : from;
    if (to->isReference() ? from->isReference() && isSimilar(to.element(), object) : isSimilar(to, object))
      return true;
    return failTo(given.loc,
                  "value of type '" + print(from) + "' is not implicitly convertible to '" + print(to) + "'");
  };
  auto check_one = [&](const TemplateParam &given, const TemplateParam &to) {
    if (given.kind == TemplateParam::Template && to.kind == TemplateParam::Template) {
      Template inner;
      inner.name = given.name, inner.template_kind = Template::Class, inner.params = given.params;
      inner.requires_token = given.declaration, inner.outer = outer;
      inner.has_constraint = hasConstraint(given.params);
      return checkTemplateArgument(to, inner, outer, given.loc);
    }
    if (given.kind == to.kind)
      return to.kind == TemplateParam::Type || check_value(given, to.type);
    if (to.kind == TemplateParam::Type && given.kind == TemplateParam::Template)
      return failTo(given.loc, "use of template template parameter '" +
                                   std::string(given.name ? given.name->name : "template-parameter-0-0") +
                                   "' requires template arguments");
    return failTo(given.loc,
                  to.kind == TemplateParam::Type ? "template argument for template type parameter must be a type"
                  : to.kind == TemplateParam::Value
                      ? "template argument for non-type template parameter must be an expression"
                      : "template argument for template template parameter must be a class template or type alias "
                        "template");
  };
  size_t next = 0;
  for (const TemplateParam &given : p.params) {
    if (next == a.params.size() && !given.is_pack)
      return wrong_number("many");
    // A pack can be for any number of them.
    do {
      if (next < a.params.size() && !check_one(given, a.params[next]))
        return false;
      if (next < a.params.size() && a.params[next].is_pack)
        break;
      ++next;
    } while (given.is_pack && next < a.params.size());
    next = std::min(next, a.params.size());
  }
  if (next < a.params.size() && !a.params[next].is_pack && !a.params[next].default_token)
    return wrong_number("few");
  // Nothing is demanded of the argument if the parameter has no constraints.
  Template own;
  own.params = p.params, own.requires_token = p.declaration, own.outer = outer;
  own.has_constraint = hasConstraint(p.params);
  if ((!own.has_constraint && !own.requires_token) || (!a.has_constraint && !a.requires_token))
    return true;
  const NormalForm have = normalFormOf(&own, nullptr), wanted = normalFormOf(&a, nullptr);
  if (subsumes({&have}, {}, wanted))
    return true;
  return failTo(loc, "template template argument '" + std::string(a.name->name) +
                         "' is more constrained than template template parameter '" +
                         std::string(p.name ? p.name->name : "") + "'");
}

// One argument for each parameter, with those that are not given. None in `given`: not known.
bool Parser::completeArgs(const Template &tmpl, std::span<const TemplateArg> given, std::vector<TemplateArg> &out,
                          SourceLoc loc) {
  const TemplateParams params = tmpl.params;
  auto invalid = [&](const TemplateParam &p, QualType type, const TemplateArg &a) {
    if (failed())
      return false;
    if (p.kind == TemplateParam::Type)
      fail(loc, "template argument for template type parameter must be a type");
    else if (p.kind == TemplateParam::Template)
      fail(loc, "template argument for template template parameter must be a class template or type alias template");
    else if (a.kind == TemplateArg::Type || a.kind == TemplateArg::Template)
      fail(loc, "template argument for non-type template parameter must be an expression");
    else if (a.kind == TemplateArg::Integer && type->isBuiltinInteger() && a.type->isInteger())
      fail(loc, "non-type template argument evaluates to " + std::to_string((long long)a.value) +
                    ", which cannot be narrowed to type '" + print(type) + "'");
    else
      fail(loc, "value of type '" + print(a.type) + "' is not implicitly convertible to '" + print(type) + "'");
    return false;
  };
  auto is_match = [&](const TemplateParam &p, const TemplateArg &a) {
    return p.kind != TemplateParam::Template || a.kind != TemplateArg::Template ||
           checkTemplateArgument(p, static_cast<const Template &>(*a.decl), tmpl.outer, loc);
  };
  size_t next_given = 0;
  for (const TemplateParam &p : params) {
    QualType type = p.type;
    // template <class... T, T... N>: each element has its own type.
    const bool has_types = p.is_pack && !p.is_fixed && p.kind == TemplateParam::Value && namesPack(type);
    if (p.kind == TemplateParam::Value && !p.is_fixed && type->is_dependent && !has_types) {
      type = typeOfValueParam(p, bindArguments(tmpl.outer, params, out));
      if (failed())
        return false;
    }
    if (p.is_pack) {
      std::vector<TemplateArg> elements;
      if (next_given < given.size() && given[next_given].kind == TemplateArg::Pack) {
        const auto known = given[next_given++].elements();
        elements.assign(known.begin(), known.end());
      } else {
        for (; next_given < given.size() && !(p.is_fixed && elements.size() == p.elements.size()); ++next_given)
          if (given[next_given].kind != TemplateArg::None)
            elements.push_back(given[next_given]);
      }
      if (p.is_fixed && elements.size() != p.elements.size()) {
        fail(loc, "too " + std::string(elements.size() < p.elements.size() ? "few" : "many") +
                      " template arguments for " + kindOf(tmpl) + " '" + std::string(tmpl.name->name) + "'");
        return false;
      }
      for (TemplateArg &e : elements) {
        const TemplateParam &own = p.is_fixed ? p.elements[&e - elements.data()] : p;
        if (p.is_fixed)
          type = own.type;
        if (has_types)
          type = typeOfValueParam(p, bindArguments(tmpl.outer, params, out), &e - elements.data());
        if (failed())
          return false;
        if (!convertArgument(own, type, e))
          return invalid(own, type, e);
        if (!is_match(own, e))
          return false;
      }
      out.push_back(packOf(elements));
      continue;
    }
    const size_t index = next_given++;
    TemplateArg a;
    const bool is_given = index < given.size() && given[index].kind != TemplateArg::None;
    if (is_given) {
      a = given[index];
    } else if (p.default_token) {
      a = defaultTemplateArg(tmpl, p, type, out);
    } else {
      fail(loc,
           std::string("too few template arguments for ") + kindOf(tmpl) + " '" + std::string(tmpl.name->name) + "'");
      return false;
    }
    if (failed() || !convertArgument(p, type, a))
      return invalid(p, type, a);
    if (!is_match(p, a))
      return false;
    a.is_defaulted = !is_given;
    out.push_back(a);
  }
  if (next_given < given.size()) {
    fail(loc,
         std::string("too many template arguments for ") + kindOf(tmpl) + " '" + std::string(tmpl.name->name) + "'");
    return false;
  }
  return true;
}

// The expression that a parameter stands for.
NodeId Parser::valueOfArgument(const TemplateArg &a, SourceLoc loc) {
  if (a.kind == TemplateArg::Object)
    return reference(a.decl, loc);
  if (a.kind == TemplateArg::Integer) {
    if (a.type->isInteger())
      return constant(a.value, a.type, loc);
    if (a.type->isFloat())
      return floatConstant((unsigned __int128)a.value, a.type, loc);
    return zeroValue(a.type, loc);
  }
  if (a.kind != TemplateArg::Address) {
    fail(loc, "a value that depends on a parameter is used");
    return errorNode(loc);
  }
  Decl *d = const_cast<Decl *>(a.decl);
  if (a.type->isMemberPointer()) {
    NodeId n = add(NodeKind::MemberConstant, a.type, loc, NodeId::None, NodeId(int32_t(a.value)));
    node(n).decl = d;
    return n;
  }
  if (d->kind == DeclKind::Function) {
    // Whoever wrote the argument had access.
    Function &function = static_cast<Function &>(*d);
    deduceResult(function);
    if (!is_unevaluated && !failed())
      isNoexcept(function);
    NodeId f = failed() ? errorNode(loc) : reference(&function, loc);
    return a.type->isReference() || failed() ? f : rvalue(f);
  }
  NodeId object = nameVariable(static_cast<Variable &>(*d), loc);
  if (failed())
    return object;
  if (a.type->isReference() && !a.value)
    return object;
  const QualType target = a.type.element();
  NodeId pointer = addressOfObject(object, loc);
  if (a.value) {
    pointer = cast(pointer, types.pointerTo(types.charType()), false);
    pointer = pointerAdd(pointer, constant(a.value, types.get(TypeKind::Long), loc), false, loc);
  }
  pointer = cast(pointer, types.pointerTo(target), false);
  return a.type->isReference() ? dereference(pointer, loc) : pointer;
}

//===----------------------------------------------------------------------===//
// Instances of classes, aliases and variables
//===----------------------------------------------------------------------===//

Instance *Parser::createInstance(const Template *from, std::span<const TemplateArg> args) {
  auto *i = arena.create<Instance>();
  i->from = from;
  i->args = args;
  i->depth = instantiation_depth + 1;
  return i;
}

QualType Parser::typeOfTemplateId(Template &tmpl, std::span<const TemplateArg> args, SourceLoc loc) {
  if (failed())
    return types.intType();
  if (tmpl.template_kind == Template::Param)
    return types.templateId(&tmpl, args);
  // An expansion for a parameter that is no pack: it is not known which one has what.
  for (size_t i = 0; i != args.size(); ++i)
    if (args[i].is_expansion && (i >= tmpl.params.size() || !tmpl.params[i].is_pack) &&
        !(i >= tmpl.params.size() && !tmpl.params.empty() && tmpl.params.back().is_pack))
      return types.templateId(&tmpl, args);
  std::vector<TemplateArg> all;
  if (!completeArgs(tmpl, args, all, loc))
    return types.intType();
  if (tmpl.target)
    return typeOfTemplateId(*tmpl.target, all, loc);
  const bool is_dependent = std::any_of(all.begin(), all.end(), [](const TemplateArg &a) { return a.isDependent(); });
  if (tmpl.builtin)
    return is_dependent ? types.templateId(&tmpl, all) : typeOfBuiltinTemplate(tmpl, all, loc);
  if (!is_dependent && (tmpl.requires_token || tmpl.has_constraint)) {
    if (!satisfiesParams(tmpl, all, bindArguments(tmpl.outer, tmpl.params, all)) && !failed())
      fail(loc, "constraints not satisfied for '" + std::string(tmpl.name->name) + print(all) + "'");
    if (failed())
      return types.intType();
  }
  if (tmpl.template_kind == Template::Class)
    return is_dependent ? types.templateId(&tmpl, all) : classInstance(tmpl, all, loc)->type;
  const InstanceKey key{&tmpl, all};
  if (auto it = instances.find(key); it != instances.end())
    return {reinterpret_cast<const Type *>(it->second & ~uintptr_t(QualType::Mask)),
            unsigned(it->second & QualType::Mask)};
  QualType type;
  {
    InstantiationGuard guard(*this, tmpl.first_token, bindArguments(tmpl.outer, tmpl.params, all), true);
    is_signature = is_dependent;
    Attributes attrs;
    if (tmpl.has_type_attributes) {
      parseAttributes(attrs);
      expect(Tok::Equal);
    }
    type = applyTypeAttributes(parseTypeName("a type alias template"), attrs, loc);
  }
  if (failed())
    return types.intType();
  // Whether the arguments exist is part of the declaration although the type does not show them.
  if (is_dependent && !type->is_dependent)
    type = types.templateId(&tmpl, all);
  instances[{&tmpl, arena.copy(std::span<const TemplateArg>(all))}] = type.opaque();
  return type;
}

Record *Parser::classInstance(Template &tmpl, std::span<const TemplateArg> args, SourceLoc) {
  // Specializations may wait for the name.
  if (tmpl.scope->pending)
    readPending(*tmpl.scope, tmpl.name);
  if (auto it = instances.find({&tmpl, args}); it != instances.end())
    return reinterpret_cast<Record *>(it->second);
  const std::span<const TemplateArg> own = arena.copy(args);
  Record *r;
  {
    NamesGuard guard(*this, tmpl.scope);
    r = createRecord(tmpl.name, tmpl.is_union, tmpl.loc, tmpl.scope);
  }
  r->instance = createInstance(&tmpl, own);
  r->access = tmpl.access;
  r->abi_tags = tmpl.abi_tags;
  if (tmpl.visibility)
    r->visibility = tmpl.visibility;
  if (!hasExternalName(*r))
    r->linkage = Linkage::Internal;
  instances[{&tmpl, own}] = reinterpret_cast<uintptr_t>(r);
  if (read_limit != ~0u && tmpl.scope->pending)
    limited_templates.push_back(&tmpl);
  return r;
}

// The template or its partial specialization that the arguments choose. `pattern_args`: those of its parameters.
const Template *Parser::choosePattern(const Template &primary, std::span<const TemplateArg> args,
                                      std::vector<TemplateArg> &pattern_args, SourceLoc loc) {
  const Template *best = nullptr;
  std::vector<std::pair<const Template *, std::vector<TemplateArg>>> matches;
  for (const Template *p = primary.next_partial; p && !failed(); p = p->next_partial)
    // Not one that a later declaration has already read.
    if (std::vector<TemplateArg> own; p->first_token < read_limit && deducePattern(*p, args, own))
      matches.push_back({p, std::move(own)});
  if (failed())
    return nullptr;
  if (matches.empty()) {
    pattern_args.assign(args.begin(), args.end());
    return &primary;
  }
  for (auto &[p, own] : matches)
    if (!best || (isMoreSpecializedPattern(*p, *best) && !isMoreSpecializedPattern(*best, *p)))
      best = p, pattern_args = own;
  for (auto &[p, own] : matches)
    if (p != best && !(isMoreSpecializedPattern(*best, *p) && !isMoreSpecializedPattern(*p, *best)) && !failed()) {
      fail(loc, "ambiguous partial specializations of '" + std::string(primary.name->name) + print(args) + "'");
      return nullptr;
    }
  return best;
}

// Whether the definition names `pattern`, a member template or a partial specialization of it, in its scope.
bool Parser::isMemberOfPattern(const MemberDefinition &d, TemplateParams params, const Template &pattern) {
  const Token *p = &tokens[d.first_token];
  while (!p->is(Tok::LParen) && !p->is(Tok::Semi) && !p->is(Tok::Equal) && !p->is(Tok::Eof) &&
         !(p->is(Tok::ColonColon) && p[1].is(Tok::Identifier) && p[1].ident == pattern.name && p[2].is(Tok::Less)))
    ++p;
  const Token *const end = p->is(Tok::ColonColon) ? afterTemplateArgs(p + 2) : nullptr;
  if (!end)
    return true;
  const std::string text = textWithNumbers(p + 2, end, params);
  if (pattern.primary) {
    const Token *const open = &tokens[pattern.pattern_token];
    return text == textWithNumbers(open, afterTemplateArgs(open), pattern.params);
  }
  std::string all = "< ";
  for (size_t i = 0; i != pattern.params.size(); ++i)
    all += (i ? ", #" : "#") + std::to_string(i) + (pattern.params[i].is_pack ? " ... " : " ");
  return text == all + "> ";
}

// Calls `fn` for the definitions of the member that are outside of the class templates around it, until it returns
// true. Its arguments: the definition, the names of its parameters except those of the member, and how many lists
// these are.
template <class Fn> bool Parser::forEachDefinition(Record &owner, Identifier *name, Fn fn) {
  readDefinitionsOf(owner.scope, owner.name);
  std::vector<Identifier *> path{name};
  std::vector<const Instance *> levels;
  for (Record *r = &owner; r && !failed();) {
    if (r->instance && r->instance->pattern && !r->instance->is_explicit_specialization) {
      levels.insert(levels.begin(), r->instance);
      for (const MemberDefinition *d = r->instance->pattern->definitions; d && !failed(); d = d->next) {
        if (d->lists.size() < levels.size() || !std::equal(d->path.begin(), d->path.end(), path.begin(), path.end()))
          continue;
        bool is_same = true;
        for (size_t i = 1; i < levels.size(); ++i)
          is_same &= isMemberOfPattern(*d, d->lists[i], *levels[i]->pattern);
        if (!is_same)
          continue;
        DeclScope *scope = createScope(&owner.members);
        scope->replaces_parameters = true;
        for (size_t i = 0; i != levels.size(); ++i)
          for (size_t j = 0; j != std::min(d->lists[i].size(), levels[i]->pattern_args.size()); ++j)
            bindArgument(*scope, d->lists[i][j], levels[i]->pattern_args[j]);
        if (fn(*d, scope, levels.size()))
          return true;
      }
    }
    path.insert(path.begin(), r->name);
    const DeclScope *s = r->scope;
    while (s && s->kind == DeclScope::Template)
      s = s->parent;
    r = s && s->kind == DeclScope::Class ? static_cast<Record *>(s->owner) : nullptr;
  }
  return false;
}

// Partial specializations of a member template that are outside of the class templates around it.
void Parser::addOuterPartials(Template &tmpl) {
  if (std::exchange(tmpl.has_outer_partials, true) || tmpl.scope->kind != DeclScope::Class)
    return;
  forEachDefinition(
      *static_cast<Record *>(tmpl.scope->owner), tmpl.name,
      [&](const MemberDefinition &m, DeclScope *scope, size_t num_levels) {
        if (!m.pattern_token || m.lists.size() != num_levels + 1)
          return false;
        std::vector<TemplateArg> args, given, pattern;
        for (const TemplateParam &p : m.lists.back())
          args.push_back(dependentArg(p, 0, args.size()));
        InstantiationGuard guard(*this, m.pattern_token, bindArguments(scope, m.lists.back(), args), true);
        is_signature = true;
        if (!parseTemplateArgs(given, &tmpl) || !completeArgs(tmpl, given, pattern, t->loc))
          return false;
        ParamLists l{.loc = t->loc, .outer = scope};
        l.lists.push_back(m.lists.back());
        l.requires_token = m.requires_token;
        Template *partial = tmpl.next_partial;
        while (partial && !std::equal(pattern.begin(), pattern.end(), partial->pattern.begin(), partial->pattern.end()))
          partial = partial->next_partial;
        if (partial && partial->is_defined)
          return false;
        if (!partial) {
          partial = createTemplate(tmpl.template_kind, tmpl.name, tmpl.loc, l, tmpl.scope);
          addPartial(tmpl, *partial, pattern, m.pattern_token);
        }
        partial->params = l.lists[0], partial->outer = scope;
        partial->first_token = m.first_token, partial->body_token = m.body_token;
        return !(partial->is_defined = true);
      });
}

// Reads the members. `key`: "class" or the like, `body_token`: what follows the name, or 0 if that is one word.
void Parser::readClass(Record &r, uint32_t key, uint32_t body_token, DeclScope *scope) {
  InstantiationGuard guard(*this, key, scope, /*is_immediate=*/false);
  readClassHere(r, body_token, /*is_instance=*/true);
}

void Parser::readClassHere(Record &r, uint32_t body_token, bool is_instance) {
  r.is_class_keyword = at(Tok::Class);
  next();
  Attributes attrs;
  const bool has_attributes = atAttribute() || at(Tok::Alignas);
  while (atAttribute() || at(Tok::Alignas))
    if (at(Tok::Alignas))
      parseAlignas(attrs);
    else
      parseAttributes(attrs);
  if (body_token)
    t = &tokens[body_token];
  else
    next();
  if (at(Tok::Identifier)) {
    r.is_final = true;
    next();
  }
  defineRecord(r, attrs, is_instance, is_instance && !has_attributes && !r.is_local);
}

// Defines the class if its template is defined.
void Parser::instantiateClass(Record &r) {
  auto outer_record = [&]() -> Record & {
    const DeclScope *s = r.scope;
    while (s->kind == DeclScope::Template)
      s = s->parent;
    return *static_cast<Record *>(s->owner);
  };
  if (r.member_of) {
    if (r.definition_token)
      return readClass(r, std::exchange(r.definition_token, 0), 0, r.members.parent);
    if (!r.scope)
      return;
    forEachDefinition(outer_record(), r.name, [&](const MemberDefinition &d, DeclScope *scope, size_t num_levels) {
      if (!d.is_class || d.pattern_token || d.lists.size() != num_levels)
        return false;
      r.members.parent = scope;
      readClass(r, d.first_token, d.body_token, scope);
      return true;
    });
    return;
  }
  if (r.instance->is_explicit_specialization || !r.instance->from)
    return;
  Template &tmpl = const_cast<Template &>(*r.instance->from);
  if (!tmpl.is_defined && tmpl.scope->kind == DeclScope::Class)
    forEachDefinition(outer_record(), r.name, [&](const MemberDefinition &d, DeclScope *scope, size_t num_levels) {
      if (!d.is_class || d.pattern_token || d.lists.size() != num_levels + 1)
        return false;
      tmpl.params = d.lists.back();
      tmpl.outer = scope;
      tmpl.first_token = d.first_token, tmpl.body_token = d.body_token;
      return tmpl.is_defined = true;
    });
  std::vector<TemplateArg> args;
  addOuterPartials(tmpl);
  const Template *pattern = choosePattern(tmpl, r.instance->args, args, r.loc);
  if (failed() || !pattern->is_defined)
    return;
  Instance &i = const_cast<Instance &>(*r.instance);
  i.pattern = pattern;
  i.pattern_args = arena.copy(std::span<const TemplateArg>(args));
  i.scope = bindArguments(pattern->outer, pattern->params, args);
  r.members.parent = i.scope;
  readClass(r, pattern->first_token, pattern->body_token, i.scope);
  if (!i.is_explicit_instantiation || failed() || !(i.is_extern ? readNames(r) : completeRecord(r)))
    return;
  instantiateMembers(r, i.is_extern);
}

Variable *Parser::variableOfTemplate(Template &tmpl, std::span<const TemplateArg> args, SourceLoc loc) {
  std::vector<TemplateArg> all, own;
  if (!completeArgs(tmpl, args, all, loc))
    return nullptr;
  if (auto it = instances.find({&tmpl, all}); it != instances.end())
    return reinterpret_cast<Variable *>(it->second);
  if (tmpl.requires_token || tmpl.has_constraint)
    if (!satisfiesParams(tmpl, all, bindArguments(tmpl.outer, tmpl.params, all)) && !failed())
      fail(loc, "constraints not satisfied for '" + std::string(tmpl.name->name) + print(all) + "'");
  if (!failed())
    addOuterPartials(tmpl);
  const Template *pattern = failed() ? nullptr : choosePattern(tmpl, all, own, loc);
  if (!pattern)
    return nullptr;
  DeclScope *scope = bindArguments(pattern->outer, pattern->params, own);
  InstantiationGuard guard(*this, pattern->first_token, scope, /*is_immediate=*/false);
  DeclSpec spec;
  parseSpecifiers(spec);
  Declarator d;
  d.loc = t->loc;
  if (!failed())
    parseDeclarator(spec.type, d);
  if (failed())
    return nullptr;
  Variable *v = createVariableInstance(tmpl, all, spec, d);
  Instance &i = const_cast<Instance &>(*v->instance);
  i.pattern = pattern, i.scope = scope;
  v->init_token = indexOf(t);
  v->init_scope = names;
  return v;
}

Variable *Parser::createVariableInstance(Template &tmpl, std::span<const TemplateArg> args, DeclSpec &spec,
                                         Declarator &d) {
  QualType type = applyTypeAttributes(d.type, d.attrs, d.loc);
  if (spec.is_constexpr)
    type = types.qualified(type, QualType::Const);
  Variable *v = create<Variable>(DeclKind::Variable, tmpl.loc, tmpl.name, type);
  const std::span<const TemplateArg> own = arena.copy(args);
  v->instance = createInstance(&tmpl, own);
  v->scope = tmpl.scope;
  v->access = tmpl.access;
  v->storage = spec.storage;
  v->is_static_member = tmpl.scope->kind == DeclScope::Class;
  v->is_constexpr = spec.is_constexpr;
  v->is_inline = spec.is_inline || spec.is_constexpr;
  const bool is_internal = (!v->is_static_member && spec.storage == Storage::Static) || isInternalScope(tmpl.scope);
  v->linkage = is_internal || !hasExternalName(*v) ? Linkage::Internal : Linkage::External;
  v->is_linkonce = v->linkage == Linkage::External;
  setThread(*v, spec);
  mergeAttributes(*v, spec.attrs), mergeAttributes(*v, d.attrs);
  instances[{&tmpl, own}] = reinterpret_cast<uintptr_t>(v);
  return v;
}

// Finds the definition of a static member outside of its class template.
bool Parser::instantiateVariable(Variable &v) {
  if (v.instance && v.instance->from)
    return !v.instance->is_extern;
  if (v.is_defined || !v.scope || v.scope->kind != DeclScope::Class || (v.instance && v.instance->is_extern))
    return v.is_inline;
  Record &owner = *static_cast<Record *>(v.scope->owner);
  if (!isInTemplate(owner) || (v.instance && v.instance->is_explicit_specialization))
    return v.is_inline;
  return forEachDefinition(owner, v.name,
                           [&](const MemberDefinition &m, DeclScope *scope, size_t num_levels) {
                             if (m.is_class || m.lists.size() != num_levels)
                               return false;
                             InstantiationGuard guard(*this, m.first_token, scope, /*is_immediate=*/false);
                             DeclSpec spec;
                             parseSpecifiers(spec);
                             Declarator d;
                             d.loc = t->loc;
                             if (!failed())
                               parseDeclarator(spec.type, d);
                             if (failed() || d.type->isFunction())
                               return false;
                             if (!containsAuto(d.type))
                               if (QualType type = types.composite(v.type, d.type))
                                 v.type = type;
                             if (!at(Tok::Semi) || (!v.init_token && v.init == NodeId::None))
                               v.init_token = indexOf(t), v.init_scope = names;
                             v.is_linkonce = v.linkage == Linkage::External;
                             return true;
                           }) ||
         v.is_inline;
}

//===----------------------------------------------------------------------===//
// Instances of functions
//===----------------------------------------------------------------------===//

// The function that the template makes of all its arguments, or null if its declaration makes no sense with them.
Function *Parser::instantiateFunction(Template &tmpl, std::span<const TemplateArg> args) {
  if (tmpl.scope->pending)
    readPending(*tmpl.scope, tmpl.name);
  if (auto it = instances.find({&tmpl, args}); it != instances.end())
    return reinterpret_cast<Function *>(it->second);
  const std::span<const TemplateArg> own = arena.copy(args);
  instances[{&tmpl, own}] = 0;
  Function *f = nullptr;
  if (tmpl.inherited) {
    if (Function *g = instantiateFunction(*tmpl.inherited, own)) {
      f = inheritConstructor(*static_cast<Record *>(tmpl.scope->owner), *g, tmpl.loc);
      f->instance = createInstance(&tmpl, own);
    }
  } else {
    Trial trial(*this);
    DeclScope *scope = bindArguments(tmpl.outer, tmpl.params, own);
    {
      InstantiationGuard guard(*this, tmpl.first_token, scope, /*is_immediate=*/true);
      substituted = &tmpl;
      auto_args = own;
      while (num_autos != tmpl.params.size() && !tmpl.params[num_autos].is_invented)
        ++num_autos;
      if ((tmpl.requires_token || tmpl.has_constraint) && !satisfiesParams(tmpl, own, scope) && !failed())
        fail(t->loc, "constraints not satisfied");
      DeclSpec spec;
      Declarator d;
      if (!failed() && tmpl.is_guide)
        parseGuideDeclaration(spec, d);
      else if (!failed() && tmpl.is_lambda)
        parseLambdaDeclarator(lambdaOf(*static_cast<Record *>(tmpl.scope->owner)), spec, d);
      else if (!failed())
        parseDeclaration(spec, d);
      if (!failed() && !d.type->isFunction())
        fail(d.loc, "a function template declares no function with these arguments");
      if (!failed()) {
        f = createFunction(spec, d, *tmpl.scope);
        // A guide in a class is no member function.
        if (tmpl.is_guide)
          f->parent = nullptr;
        f->access = tmpl.access;
        f->order = tmpl.order;
        Instance *i = createInstance(&tmpl, own);
        // The guard has counted it.
        i->scope = names, i->depth = instantiation_depth;
        f->instance = i;
        f->special = SpecialMember::None;
        f->is_extern_c = false;
        const Function &g = *tmpl.function;
        f->first_loc = g.first_loc, f->has_inline_keyword = g.has_inline_keyword;
        f->is_inline = g.is_inline, f->is_constexpr = g.is_constexpr, f->is_consteval = g.is_consteval;
        f->is_explicit = spec.is_explicit;
        f->is_deleted = g.is_deleted, f->is_defaulted = g.is_defaulted;
        f->is_defined = g.is_defined;
        mergeAttributes(*f, spec.attrs), mergeAttributes(*f, d.attrs);
        f->attrs.is_noreturn |= g.attrs.is_noreturn;
        if (!hasExternalName(*f))
          f->linkage = Linkage::Internal;
        f->is_linkonce = f->linkage == Linkage::External;
        f->body_token = tmpl.body_token;
        f->body_scope = names;
        f->body_loc = tokens[tmpl.body_token].loc;
        if (spec.explicit_token)
          f->is_explicit = evaluateAt(spec.explicit_token, names);
      }
    }
    if (!trial.succeed())
      f = nullptr;
  }
  if (is_fatal)
    return nullptr;
  instances[{&tmpl, own}] = reinterpret_cast<uintptr_t>(f);
  return f;
}

// Specifiers and one declarator.
void Parser::parseDeclaration(DeclSpec &spec, Declarator &d) {
  MemberName *const member = std::exchange(member_name, nullptr);
  parseSpecifiers(spec);
  member_name = member;
  if (failed())
    return;
  d.loc = t->loc;
  d.has_no_type = spec.is_implicit_int;
  parseDeclarator(spec.type, d);
  if (!failed())
    checkResult(d);
}

// Reads the declaration at `token`, which is outside of the class. If it is that of `f` its body becomes that of f.
bool Parser::readDefinition(Function &f, uint32_t token, DeclScope *scope) {
  InstantiationGuard guard(*this, token, scope, /*is_immediate=*/false);
  if (f.instance && f.instance->from) {
    auto_args = f.instance->args;
    const TemplateParams params = f.instance->from->params;
    while (num_autos != params.size() && !params[num_autos].is_invented)
      ++num_autos;
  }
  DeclSpec spec;
  Declarator d;
  parseDeclaration(spec, d);
  // That of a member of an instance can have the arguments in its constraints.
  const bool is_specialized = f.instance && f.instance->from && f.instance->from->is_member_specialization;
  // Each reading of a lambda in the type makes another class.
  const bool is_same = f.instance && f.instance->from && f.instance->from->first_token == token;
  if (failed() || !d.type->isFunction() ||
      !(is_same || isSameFunction(f, d.type, is_specialized ? f.requires_token : d.requires_token)))
    return false;
  if (!checkExceptions(f, d) || !checkConstexpr(f, spec, d))
    return false;
  mergeParameters(f, d, /*is_definition=*/true);
  mergeAttributes(f, spec.attrs), mergeAttributes(f, d.attrs);
  f.is_inline |= spec.is_inline || spec.is_constexpr;
  f.has_inline_keyword |= spec.is_inline;
  f.loc = d.loc;
  f.body_scope = names;
  f.body_loc = t->loc;
  f.is_defined = true;
  f.is_linkonce = f.linkage == Linkage::External;
  if (at(Tok::Equal)) {
    if (peek().is(Tok::Default)) {
      f.is_defaulted = true;
      finishDefaultedLater(f, d.loc);
    }
    f.is_deleted |= peek().is(Tok::Delete);
    return true;
  }
  if (!at(Tok::LBrace) && !at(Tok::Colon) && !at(Tok::Try)) {
    f.is_defined = false;
    return false;
  }
  f.body_token = indexOf(t);
  return true;
}

// Whether a declaration with the type is one of `f`, except for the result.
bool Parser::isSameFunction(const Function &f, QualType type, uint32_t requires_token) {
  const QualType own = f.type;
  return own->params.size() == type->params.size() && own->is_variadic == type->is_variadic &&
         (!f.parent || f.is_static_member ||
          (own->method_quals == type->method_quals && own->ref_qualifier == type->ref_qualifier)) &&
         std::equal(own->params.begin(), own->params.end(), type->params.begin(),
                    [](QualType a, QualType b) { return a->canonical == b->canonical; }) &&
         (f.function_kind != FunctionKind::Conversion || isSame(own.element(), type.element())) &&
         isSameConstraint(f.requires_token, requires_token);
}

// The declaration of the template that has the body, or null.
const Template *Parser::definitionOf(Template &tmpl) {
  if (!tmpl.body_token && !tmpl.definition)
    readDefinitionsOf(tmpl.scope, tmpl.name);
  if (tmpl.body_token || tmpl.definition)
    return tmpl.definition ? tmpl.definition : &tmpl;
  if (tmpl.scope->kind != DeclScope::Class || !tmpl.function)
    return nullptr;
  forEachDefinition(*static_cast<Record *>(tmpl.scope->owner), tmpl.name,
                    [&](const MemberDefinition &m, DeclScope *scope, size_t num_levels) {
                      // A template whose parameters all are "auto" has no list of its own.
                      const bool has_list = m.lists.size() == num_levels + 1;
                      const TemplateParams own = has_list ? m.lists.back() : TemplateParams();
                      if (m.is_class || m.pattern_token || own.size() > tmpl.params.size() ||
                          (!has_list && (m.lists.size() != num_levels || !tmpl.params[0].is_invented)))
                        return false;
                      // The declaration with parameters instead of arguments has the same type.
                      std::vector<TemplateParam> params(own.begin(), own.end());
                      std::vector<TemplateArg> args;
                      for (const TemplateParam &p : params)
                        args.push_back(dependentArg(p, 0, args.size()));
                      InstantiationGuard guard(*this, m.first_token, bindArguments(scope, params, args), false);
                      is_signature = true;
                      invented = &params;
                      DeclSpec spec;
                      Declarator d;
                      parseDeclaration(spec, d);
                      if (failed() || !d.type->isFunction() || params.size() != tmpl.params.size() ||
                          (!has_list && !isSameParams(tmpl.params, params)) ||
                          !isSameFunction(*tmpl.function, d.type, d.requires_token) ||
                          !isSame(tmpl.function->type.element(), d.type.element()))
                        return false;
                      Template *def = create<Template>(DeclKind::Template, d.loc, tmpl.name, {});
                      def->template_kind = Template::Function;
                      def->params = copyParams(params);
                      def->outer = scope;
                      def->first_token = m.first_token;
                      def->body_token = indexOf(t);
                      tmpl.definition = def;
                      return true;
                    });
  return tmpl.definition;
}

// Finds the body of a function that was made from a template or is a member of a class that was.
void Parser::instantiateDefinition(Function &f) {
  if (f.is_deleted || f.is_defaulted || (f.instance && (f.instance->is_explicit_specialization)))
    return;
  if (f.instance && f.instance->from) {
    if (f.instance->from->is_lambda)
      return;
    if (const Template *d = definitionOf(const_cast<Template &>(*f.instance->from)); d && !failed())
      if (!readDefinition(f, d->first_token, bindArguments(d->outer, d->params, f.instance->args)) && !failed())
        fail(d->loc, "the definition of '" + nameOf(f) + "' does not match its declaration");
    return;
  }
  if (!f.parent || !isInTemplate(*f.parent))
    return;
  forEachDefinition(*f.parent, f.name, [&](const MemberDefinition &d, DeclScope *scope, size_t num_levels) {
    return !d.is_class && d.lists.size() == num_levels && readDefinition(f, d.first_token, scope);
  });
}

//===----------------------------------------------------------------------===//
// Declarations of templates
//===----------------------------------------------------------------------===//

// template <...> or, without "<", an explicit instantiation.
void Parser::parseTemplate(ClassState *c) {
  const SourceLoc loc = t->loc;
  const bool is_extern = accept(Tok::Extern);
  if (!peek().is(Tok::Less)) {
    next();
    return parseExplicitInstantiation(is_extern, loc);
  }
  const AccessGuard access_guard(*this, /*is_known=*/c);
  NamesGuard guard(*this);
  ParamLists l{.loc = loc, .outer = names};
  const bool outer_signature = std::exchange(is_signature, true);
  bool is_full = true;
  while (at(Tok::Template) && peek().is(Tok::Less) && !failed()) {
    next(), next();
    names = createScope(names), names_depth = depth();
    std::vector<TemplateParam> params;
    parseTemplateParams(is_full ? 0 : l.lists.size(), params);
    is_full &= params.empty();
    l.lists.push_back(copyParams(params));
    l.requires_token = 0;
    if (accept(Tok::Requires)) {
      l.requires_token = indexOf(t);
      skipConstraint();
    }
  }
  is_signature = outer_signature;
  if (failed() || (is_extern_c && !complain(loc, "templates must have C++ linkage")))
    return;
  if (is_full && at(Tok::Concept))
    return fail(t->loc, "concept template parameter list must have at least one parameter; explicit specialization of "
                        "concepts is not allowed");
  if (is_full && at(Tok::Using))
    return fail(t->loc, "explicit specialization of alias templates is not permitted");
  if (is_full) {
    names = l.outer;
    is_specialization = true;
    parseSimpleDeclaration(nullptr);
    is_specialization = false;
    return;
  }
  parseTemplateDeclaration(c, l);
}

Template *Parser::createTemplate(Template::Kind kind, Identifier *name, SourceLoc loc, const ParamLists &l,
                                 DeclScope *scope) {
  Template *tmpl = create<Template>(DeclKind::Template, loc, name, {});
  tmpl->template_kind = kind;
  if (!l.lists.empty())
    tmpl->params = l.lists.back();
  tmpl->outer = l.outer;
  tmpl->scope = scope;
  tmpl->first_token = indexOf(t);
  tmpl->requires_token = l.requires_token;
  tmpl->visibility = visibility;
  for (const TemplateParam &p : tmpl->params)
    tmpl->has_constraint |= p.has_constraint;
  return tmpl;
}

// Up to the end of a definition outside of the class, from behind its name on.
void Parser::skipDeclaration() {
  while (!failed()) {
    switch (t->kind) {
    case Tok::Eof:
      return fail(t->loc, "expected ';'");
    case Tok::Semi:
      return next();
    case Tok::LParen:
    case Tok::LBracket:
      t = afterBracket(t);
      break;
    case Tok::LBrace:
    case Tok::Colon:
    case Tok::Try:
      t = afterBody(t);
      return;
    case Tok::Requires:
      next();
      skipConstraint();
      break;
    case Tok::Equal:
      while (!at(Tok::Semi) && !at(Tok::Eof))
        t = at(Tok::LParen) || at(Tok::LBracket) || at(Tok::LBrace) ? afterBracket(t) : t + 1;
      break;
    default:
      next();
    }
  }
}

// Notes a definition for the class template that `scope` names, a type that depends on the parameters.
void Parser::addDefinition(ParamLists &l, QualType scope, Identifier *name, bool is_class, uint32_t first_token,
                           uint32_t body_token, uint32_t pattern_token) {
  std::vector<Identifier *> path{name};
  for (; scope->kind == TypeKind::DependentName; scope = scope.element())
    path.insert(path.begin(), scope->name);
  if (scope->kind != TypeKind::TemplateId ||
      static_cast<const Template *>(scope->decl)->template_kind != Template::Class)
    return unsupported(l.loc, "definition of a member of this type");
  Template *owner = &static_cast<Template &>(*const_cast<Decl *>(scope->decl));
  // template <> template <class U> void A<int>::B<U>::f(): B is a template of the instance.
  const bool is_of_instance = l.lists.size() > 1 && l.lists[0].empty();
  while (l.lists.size() > 1 && l.lists[0].empty())
    l.lists.erase(l.lists.begin());
  if (is_of_instance && !owner->is_member_specialization)
    return fail(l.loc, "out-of-line definition of '" + std::string(name->name) + "' from a class template '" +
                           std::string(owner->name->name) + "' without definition");
  // The arguments are the parameters, or those of a partial specialization, which can differ only in constraints.
  const bool is_primary = isOwnPattern(scope->args, l.lists[0]);
  auto has_same_head = [&](const Template &x) {
    return isSameParams(x.params, l.lists[0]) &&
           (l.lists.size() == 1 ? isSameConstraint(x.requires_token, l.requires_token, x.params, l.lists[0])
                                : !x.requires_token);
  };
  Template *partial = nullptr;
  for (Template *p = owner->next_partial; p; p = p->next_partial)
    if (std::equal(p->pattern.begin(), p->pattern.end(), scope->args.begin(), scope->args.end())) {
      const bool is_same = has_same_head(*p);
      if (is_same || (!partial && !is_primary))
        partial = p;
      if (is_same)
        break;
    }
  if (!partial && !is_primary)
    return fail(l.loc, "nested name specifier '" + print(scope) +
                           "' for declaration does not refer into a class, class template or class template partial "
                           "specialization");
  if (partial)
    owner = partial;
  auto *d = arena.create<MemberDefinition>();
  d->next = owner->definitions;
  owner->definitions = d;
  d->lists = arena.copy(std::span<const TemplateParams>(l.lists));
  d->path = arena.copy(std::span<Identifier *const>(path));
  d->is_class = is_class;
  d->first_token = first_token, d->body_token = body_token, d->requires_token = l.requires_token;
  d->pattern_token = pattern_token;
  d->outer = l.outer;
}

// Whether the tokens declare a class template, and nothing with a class in its type.
bool Parser::isClassTemplate(const Token *p) {
  if (!p->is(Tok::Class) && !p->is(Tok::Struct) && !p->is(Tok::Union))
    return false;
  ++p;
  for (;;) {
    if (p->is(Tok::Attribute) || p->is(Tok::Alignas))
      p = afterBracket(p + 1);
    else if (p->is(Tok::LBracket))
      p = afterBracket(p);
    else
      break;
  }
  if (p->is(Tok::ColonColon))
    ++p;
  while (p->is(Tok::Identifier)) {
    ++p;
    if (p->is(Tok::Less)) {
      p = afterTemplateArgs(p);
      if (!p)
        return false;
    }
    if (!p->is(Tok::ColonColon))
      break;
    ++p;
    if (p->is(Tok::Template))
      ++p;
  }
  if (p->is(Tok::Identifier) && p->ident->name == "final")
    ++p;
  return p->is(Tok::Semi) || p->is(Tok::LBrace) || p->is(Tok::Colon);
}

// Later declarations may add default arguments, and have other names.
TemplateParams Parser::mergeParams(TemplateParams old, TemplateParams own, bool is_definition) {
  if (!checkSameParams(old, own, t->loc, false))
    return old;
  const std::span<TemplateParam> result = arena.copy(is_definition ? own : old);
  const TemplateParams other = is_definition ? old : own;
  for (size_t i = 0; i != result.size(); ++i)
    if (!result[i].default_token && other[i].default_token)
      result[i].default_token = other[i].default_token, result[i].default_names = other[i].default_names;
  return result;
}

// A definition in the scope of an instance is for that instance alone, without what the class template has.
void Parser::specializeMember(Template &tmpl, const DeclScope *scope) {
  if (!scope || scope->kind != DeclScope::Class || tmpl.primary || tmpl.is_member_specialization ||
      !static_cast<const Record *>(scope->owner)->instance)
    return;
  tmpl.is_member_specialization = tmpl.has_outer_partials = true;
  tmpl.is_defined = false, tmpl.next_partial = nullptr, tmpl.definitions = nullptr;
}

void Parser::parseClassTemplate(ClassState *c, ParamLists &l, bool is_friend) {
  const uint32_t key = indexOf(t);
  const bool is_union = at(Tok::Union);
  const SourceLoc loc = t->loc;
  next();
  Attributes attrs;
  const bool outer_signature = std::exchange(is_signature, true);
  while (atAttribute() || at(Tok::Alignas))
    if (at(Tok::Alignas))
      t = afterBracket(t + 1);
    else
      parseAttributes(attrs, AttributePlaces::OnClass);
  QualifiedName q;
  const bool outer_access = std::exchange(ignores_access, true);
  const bool is_valid = parseScope(q);
  ignores_access = outer_access;
  if (!is_valid)
    return;
  if (!q.is_parsed) {
    if (!at(Tok::Identifier))
      return fail(t->loc, "cannot declare a class template with no name");
    q.name = t->ident;
    next();
  }
  uint32_t body_token = indexOf(t);
  const bool is_dependent = q.scope_type && !q.scope;
  uint32_t pattern_token = q.has_args ? q.args_token : 0;
  if (is_dependent && !q.has_args && at(Tok::Less)) {
    pattern_token = body_token;
    if (const Token *after = afterTemplateArgs(t))
      t = after, body_token = indexOf(t);
  }
  const bool is_definition = !at(Tok::Semi);
  Template *tmpl = nullptr;
  if (is_friend && !checkNoDefaults(l.lists.back(), "default template argument not permitted on a friend template"))
    return;
  if (is_friend && (q.has_args || pattern_token))
    return fail(loc, "partial specialization cannot be declared as a friend");
  // The arguments of a specialization can name everything.
  if ((is_dependent || q.has_args || l.lists[0].empty()) && named_types)
    named_types->clear();
  if (is_dependent) {
    if (is_definition)
      addDefinition(l, q.scope_type, q.name, /*is_class=*/true, key, body_token, pattern_token);
  } else if (q.has_args) {
    // A partial specialization.
    std::vector<TemplateArg> pattern;
    if (!q.tmpl || q.tmpl->template_kind != Template::Class || !completeArgs(*q.tmpl, q.args, pattern, loc))
      return failed() ? void() : fail(loc, "expected the name of a class template");
    for (tmpl = q.tmpl->next_partial; tmpl; tmpl = tmpl->next_partial)
      if (std::equal(pattern.begin(), pattern.end(), tmpl->pattern.begin(), tmpl->pattern.end()) &&
          isSameConstraint(tmpl->requires_token, l.requires_token, tmpl->params, l.lists.back()) &&
          !tmpl->has_constraint)
        break;
    if (!tmpl) {
      tmpl = createTemplate(Template::Class, q.name, loc, l, q.tmpl->scope);
      addPartial(*q.tmpl, *tmpl, pattern, q.args_token);
      tmpl->is_defined = is_definition;
      if (l.lists.size() == 1 && !checkPartial(*q.tmpl, *tmpl, loc)) {
        q.tmpl->next_partial = tmpl->next_partial;
        return;
      }
      tmpl->is_defined = false;
    }
  } else {
    DeclScope *outer = names;
    names = l.outer;
    DeclScope *scope = q.scope ? q.scope : is_friend ? &enclosingNamespace() : l.outer;
    names = outer;
    // A friend may be a template of a class around this one.
    for (DeclScope *s = l.outer; is_friend && !q.scope && !tmpl && s != scope; s = s->parent)
      for (Decl *d = find(*s, q.name); d; d = d->next)
        if (Decl *x = targetOf(d); x->kind == DeclKind::Template)
          tmpl = static_cast<Template *>(x);
    // A qualified name may be that of an inline namespace.
    for (Decl *d = q.scope ? lookupInScopeOf(*scope, q.name) : find(*scope, q.name); d && !tmpl; d = d->next)
      if (Decl *x = targetOf(d); x->kind == DeclKind::Template)
        tmpl = static_cast<Template *>(x);
    if (!q.scope && (!checkOwnParams(q.name, loc, l.lists.back()) || (!is_friend && !checkNameOfClass(q.name, loc))))
      return;
    if (!tmpl && q.scope)
      return fail(loc, "out-of-line definition of '" + std::string(q.name->name) +
                           "' does not match any declaration in " + print(*scope));
    if (!tmpl && !is_friend && !checkNameOfTemplate(*scope, q.name, Template::Class, loc))
      return;
    if (!tmpl) {
      tmpl = createTemplate(Template::Class, q.name, loc, l, scope);
      tmpl->is_hidden = is_friend;
      declare(tmpl, *scope);
    } else {
      if (tmpl->template_kind != Template::Class)
        return fail(loc, "redefinition of '" + std::string(q.name->name) + "' as different kind of symbol");
      if (tmpl->is_hidden && !is_friend)
        tmpl->is_hidden = false, tmpl->order = position();
      if (!is_friend)
        tmpl->params = mergeParams(tmpl->params, l.lists.back(), is_definition && !tmpl->is_defined);
      if (is_union != tmpl->is_union && !failed())
        return fail(loc, "use of '" + std::string(q.name->name) +
                             "' with tag type that does not match previous declaration");
      if (!failed() && !isSameConstraint(tmpl->requires_token, l.requires_token, tmpl->params, l.lists.back()))
        return fail(l.loc, "requires clause differs in template redeclaration");
    }
    if (!is_friend && !failed() && !checkParamList(tmpl->params))
      return;
  }
  checkNamedTypes(tmpl);
  if (tmpl && !failed()) {
    // Only partial specializations may have a definition.
    tmpl->is_union = is_union;
    if (!attrs.abi_tags.empty())
      tmpl->abi_tags = attrs.abi_tags;
    if (attrs.own_visibility && tmpl->own_visibility && attrs.own_visibility != tmpl->own_visibility &&
        !complain(exclusive_loc, "visibility does not match previous declaration"))
      return;
    if (attrs.visibility)
      tmpl->visibility = tmpl->own_visibility = attrs.visibility;
    if (is_definition) {
      specializeMember(*tmpl, q.scope);
      if (tmpl->primary && l.lists[0].empty() && !std::exchange(tmpl->is_member_specialization, true))
        tmpl->is_defined = false;
      if (tmpl->is_defined)
        return fail(loc, "redefinition of '" + std::string(q.name->name) + "'");
      tmpl->is_defined = true;
      tmpl->first_token = key, tmpl->body_token = body_token;
      tmpl->outer = q.scope ? q.scope : l.outer;
      tmpl->loc = loc;
      if (tmpl->primary)
        tmpl->params = l.lists.back();
      noteTemplateBody(*tmpl, *tmpl, *l.outer);
    }
    if (is_friend && c)
      addFriend(*c, tmpl->primary ? tmpl->primary : tmpl);
  }
  is_signature = outer_signature;
  if (is_definition) {
    const Token *begin = t;
    skipClassBody();
    if (l.outer->kind == DeclScope::Namespace && !failed())
      declareElaborated(begin, t);
  }
  expect(Tok::Semi);
}

// "class X &" in the skipped body of a template declares X in the namespace around it.
void Parser::declareElaborated(const Token *begin, const Token *end) {
  for (const Token *p = begin; p != end; ++p) {
    if ((!p->is(Tok::Class) && !p->is(Tok::Struct) && !p->is(Tok::Union)) || !p[1].is(Tok::Identifier) ||
        (!p[2].is(Tok::Star) && !p[2].is(Tok::Amp) && !p[2].is(Tok::AmpAmp)) || lookupUnqualified(p[1].ident))
      continue;
    const bool is_member = std::any_of(begin, p, [&](const Token &o) {
      return (o.is(Tok::Class) || o.is(Tok::Struct) || o.is(Tok::Union)) && (&o)[1].is(Tok::Identifier) &&
             (&o)[1].ident == p[1].ident;
    });
    if (is_member)
      continue;
    DeclScope &home = enclosingNamespace();
    declare(createRecord(p[1].ident, p->is(Tok::Union), p->loc, &home), home);
  }
}

void Parser::addPartial(Template &primary, Template &partial, std::span<const TemplateArg> pattern, uint32_t token) {
  partial.primary = &primary;
  partial.pattern = arena.copy(pattern);
  partial.pattern_token = token;
  partial.is_simple = std::all_of(pattern.begin(), pattern.end(), [&](const TemplateArg &a) { return isPattern(a); });
  // The arguments of an alias may have to exist without being a part of the type.
  for (const Token *p = &tokens[token], *end = afterTemplateArgs(p); partial.is_simple && end && p != end; ++p)
    if (p->is(Tok::Identifier) && p[1].is(Tok::Less))
      if (const Template *alias = templateAmong(lookupUnqualified(p->ident)))
        partial.is_simple = alias->template_kind != Template::Alias;
  partial.next_partial = primary.next_partial;
  primary.next_partial = &partial;
}

// explicit Name(parameters) -> Type
void Parser::parseGuideDeclaration(DeclSpec &spec, Declarator &d) {
  spec.is_explicit = at(Tok::Explicit) && !peek().is(Tok::LParen);
  spec.explicit_token = at(Tok::Explicit) && peek().is(Tok::LParen) ? indexOf(t + 2) : 0;
  while (!at(Tok::Identifier) && !at(Tok::Eof))
    t = at(Tok::LParen) || at(Tok::LBracket) ? afterBracket(t) : t + 1;
  d.name = specialName("{guide}");
  d.loc = t->loc;
  next();
  if (!at(Tok::LParen))
    return expect(Tok::LParen);
  d.type = parseParametersCXX(types.get(TypeKind::Auto), d, /*is_direct=*/true);
}

// Whether a deduction guide begins at the parser: a name of a class template before a parenthesis.
bool Parser::isGuide() {
  const Token *p = t;
  while (p->is(Tok::LBracket) && p[1].is(Tok::LBracket))
    p = afterBracket(p);
  if (p->is(Tok::Explicit))
    p = p[1].is(Tok::LParen) ? afterBracket(p + 1) : p + 1;
  if (!p->is(Tok::Identifier) || !p[1].is(Tok::LParen) || !afterBracket(p + 1)->is(Tok::Arrow))
    return false;
  const Template *tmpl = templateAmong(lookupUnqualified(p->ident));
  return tmpl && tmpl->template_kind == Template::Class;
}

void Parser::parseGuide(ParamLists &l) {
  Template *guide = createTemplate(Template::Function, specialName("{guide}"), t->loc, l, l.outer);
  const Token *p = t;
  while (!p->is(Tok::Identifier))
    p = p->is(Tok::LParen) || p->is(Tok::LBracket) ? afterBracket(p) : p + 1;
  Template *tmpl = templateAmong(lookupUnqualified(p->ident));
  std::vector<TemplateParam> params(guide->params.begin(), guide->params.end());
  const bool outer_signature = std::exchange(is_signature, true);
  auto *const outer_invented = std::exchange(invented, &params);
  DeclSpec spec;
  Declarator d;
  parseGuideDeclaration(spec, d);
  is_signature = outer_signature, invented = outer_invented;
  if (failed())
    return;
  guide->params = copyParams(params);
  guide->is_guide = true;
  guide->function = createFunction(spec, d, *l.outer);
  guide->function->is_explicit = spec.is_explicit;
  guide->function->parent = nullptr;
  guide->next = tmpl->guides;
  tmpl->guides = guide;
  expect(Tok::Semi);
}

// A deduction guide that is no template.
void Parser::parseGuideHere() {
  NamesGuard guard(*this);
  ParamLists l{.loc = t->loc, .outer = names};
  names = createScope(names), names_depth = depth();
  parseGuide(l);
}

bool Parser::isSameParams(TemplateParams a, TemplateParams b) {
  return std::equal(a.begin(), a.end(), b.begin(), b.end(), [&](const TemplateParam &x, const TemplateParam &y) {
    if (x.kind != y.kind || x.is_pack != y.is_pack || x.has_constraint != y.has_constraint ||
        (x.kind == TemplateParam::Value && x.type->canonical != y.type->canonical) ||
        (x.kind == TemplateParam::Template && !isSameParams(x.params, y.params)))
      return false;
    if (!x.has_constraint || x.declaration == y.declaration)
      return true;
    const Token *const p = &tokens[x.declaration], *const q = &tokens[y.declaration], *p_end = p, *q_end = q;
    return conceptAt(p, p_end) && conceptAt(q, q_end) && textWithNumbers(p, p_end, a) == textWithNumbers(q, q_end, b);
  });
}

// The parser is behind the parameters.
void Parser::parseTemplateDeclaration(ClassState *c, ParamLists &l) {
  std::optional<AccessGuard> access_guard;
  if (c)
    access_guard.emplace(*this);
  while (accept(Tok::Extension))
    ;
  if (at(Tok::Using) || at(Tok::Concept)) {
    const bool is_alias = at(Tok::Using);
    next();
    if (!at(Tok::Identifier))
      return fail(t->loc, "expected a name");
    Identifier *name = t->ident;
    const SourceLoc loc = t->loc;
    next();
    const uint32_t first_token = t - tokens.begin();
    Attributes attrs;
    const bool outer_signature = std::exchange(is_signature, true);
    parseAttributes(attrs);
    is_signature = outer_signature;
    expect(Tok::Equal);
    if (failed())
      return;
    Template *tmpl = createTemplate(is_alias ? Template::Alias : Template::Concept, name, loc, l, l.outer);
    if (attrs.vector_size || attrs.vector_count || !attrs.mode.empty())
      tmpl->has_type_attributes = true, tmpl->first_token = first_token;
    auto is_key = [](const Token &o) {
      return o.is(Tok::Struct) || o.is(Tok::Class) || o.is(Tok::Union) || o.is(Tok::Enum);
    };
    while (!at(Tok::Semi) && !at(Tok::Eof)) {
      if (is_alias && at(Tok::LBrace) && is_key(t[-1].is(Tok::Identifier) ? t[-2] : t[-1]) &&
          !complain(loc, "'" + (t[-1].is(Tok::Identifier) ? std::string(t[-1].ident->name) : "(unnamed)") +
                             "' cannot be defined in a type alias template"))
        return;
      t = at(Tok::LParen) || at(Tok::LBracket) || at(Tok::LBrace) ? afterBracket(t) : t + 1;
    }
    if (!is_alias && l.requires_token && !complain(loc, "concept cannot have associated constraints"))
      return;
    if (!is_alias && l.outer->kind != DeclScope::Namespace)
      return fail(loc, "concept declarations may only appear in global or namespace scope");
    if (!checkOwnParams(name, loc, tmpl->params) || !checkNameOfTemplate(*l.outer, name, tmpl->template_kind, loc) ||
        !checkNameOfClass(name, loc))
      return;
    Decl *known = l.outer->findKnown(name);
    while (known && known->kind != DeclKind::Template)
      known = known->next;
    if (known && !checkRedefinition(static_cast<const Template &>(*known), *tmpl, loc))
      return;
    if (known)
      tmpl = static_cast<Template *>(known), tmpl->params = mergeParams(tmpl->params, l.lists.back(), false);
    else
      declare(tmpl, *l.outer);
    if (failed() || !checkParamList(tmpl->params))
      return;
    return expect(Tok::Semi);
  }
  if (isClassTemplate(at(Tok::Friend) ? t + 1 : t)) {
    const bool is_friend = accept(Tok::Friend);
    return parseClassTemplate(c, l, is_friend);
  }
  if (isGuide())
    return parseGuide(l);
  if (failed())
    return;

  const Token *const start = t;
  std::vector<TemplateParam> params;
  if (!l.lists.empty())
    params.assign(l.lists.back().begin(), l.lists.back().end());
  const size_t num_params = params.size();
  MemberName member;
  DeclSpec spec;
  Declarator d;
  const bool outer_signature = std::exchange(is_signature, true);
  auto *const outer_invented = std::exchange(invented, &params);
  auto *const outer_member = std::exchange(member_name, &member);
  {
    NamesGuard guard(*this);
    Trial trial(*this);
    parseDeclaration(spec, d);
    if (!trial.succeed() && !is_fatal && !member.scope) {
      // Once more for the message.
      DeclSpec other_spec;
      Declarator other;
      params.resize(num_params);
      const unsigned num_earlier = diags.num_earlier;
      parseDeclaration(other_spec, other);
      if (!failed() && diags.num_earlier == num_earlier)
        fail(t->loc, "invalid declaration of a template");
      spec = std::move(other_spec), d = std::move(other);
    }
  }
  is_signature = outer_signature, invented = outer_invented, member_name = outer_member;
  if (failed())
    return;
  if (member.scope && c && (spec.is_friend || start->is(Tok::Friend))) {
    if (!checkFriendMember(member.scope, l, member.after[-1].loc))
      return;
    // A member of all instances of a class template.
    auto *f = create<UsingDecl>(DeclKind::Using, l.loc, member.name, {});
    f->target = const_cast<Decl *>(member.scope->decl);
    if (member.scope->kind == TypeKind::TemplateId)
      addFriend(*c, f);
    t = member.after;
    return skipDeclaration();
  }
  if (member.scope) {
    if (named_types)
      named_types->clear();
    addDefinition(l, member.scope, member.name, /*is_class=*/false, indexOf(start), 0,
                  member.after->is(Tok::Less) ? indexOf(member.after) : 0);
    t = member.after;
    return skipDeclaration();
  }
  const bool is_member = c && !spec.is_friend;
  if (spec.storage == Storage::Typedef)
    return fail(d.loc, "a typedef cannot be a template");
  // One with "auto" in its parameters has no list.
  const TemplateParams last_list = l.lists.empty() ? TemplateParams() : l.lists.back();
  if (d.type->isFunction() && !checkFunction(spec, d, &last_list))
    return;
  if (d.type->isFunction() && d.id && d.id->has_args)
    return fail(d.loc, "function template partial specialization is not allowed");
  if (d.id && d.id->function_kind == FunctionKind::Destructor)
    return fail(d.loc, "destructor cannot be declared as a template");
  if (!d.type->isFunction() && is_member && spec.storage != Storage::Static)
    return fail(d.loc, "non-static data member '" + std::string(d.name->name) + "' cannot be declared as a template");
  if (at(Tok::Comma))
    return fail(l.loc, "a template declaration can only declare a single entity");
  if (spec.is_friend && !at(Tok::LBrace) &&
      !checkNoDefaults(last_list, "default template argument not permitted on a friend template"))
    return;
  const Token *const after = std::exchange(t, start);
  const bool is_qualified = d.id && d.id->is_qualified;
  DeclScope *const inner = std::exchange(names, l.outer);
  DeclScope *scope = is_qualified ? d.id->scope : spec.is_friend ? &enclosingNamespace() : l.outer;
  names = inner;
  // template <> template <class U> void A<int>::f(U)
  if (is_qualified && scope->kind == DeclScope::Class)
    completeRecord(*static_cast<Record *>(scope->owner));
  if (failed())
    return;
  Template *tmpl =
      createTemplate(d.type->isFunction() ? Template::Function : Template::Variable, d.name, d.loc, l, scope);
  t = after;
  if (!is_qualified &&
      (!checkOwnParams(d.name, d.loc, params) || (!d.type->isFunction() && !checkNameOfClass(d.name, d.loc))))
    return;
  // It is declared from here on, also in its body.
  tmpl->order = position();
  tmpl->params = copyParams(params);
  for (const TemplateParam &p : tmpl->params)
    tmpl->has_constraint |= p.has_constraint;
  Template *known = nullptr;
  // Of a member of an instance; its constraints can have the arguments instead of the parameters.
  const bool is_member_specialization = !l.lists.empty() && l.lists[0].empty();
  std::vector<Template *> similar;
  if (!d.type->isFunction()) {
    checkNamedTypes(tmpl);
    if (d.id && d.id->has_args) {
      std::vector<TemplateArg> pattern;
      const bool was_signature = std::exchange(is_signature, true);
      const bool is_valid = d.id->tmpl && completeArgs(*d.id->tmpl, d.id->args, pattern, d.loc);
      is_signature = was_signature;
      if (!is_valid)
        return failed() ? void() : fail(d.loc, "expected the name of a variable template");
      tmpl->name = d.id->tmpl->name;
      if (is_qualified)
        // The definition of one that is declared in the class.
        for (Template *p = d.id->tmpl->next_partial; p; p = p->next_partial)
          if (std::equal(pattern.begin(), pattern.end(), p->pattern.begin(), p->pattern.end())) {
            p->first_token = tmpl->first_token, p->params = tmpl->params, p->outer = tmpl->outer;
            return skipDeclaration();
          }
      addPartial(*d.id->tmpl, *tmpl, pattern, d.id->args_token);
      if (l.lists.size() == 1 && !checkPartial(*d.id->tmpl, *tmpl, d.loc))
        return;
    } else {
      for (Decl *o = find(*scope, d.name); o; o = o->next)
        if (o->kind == DeclKind::Template)
          known = static_cast<Template *>(o);
      if (known) {
        if (!checkSameParams(known->params, tmpl->params, d.loc, false) ||
            (!isSameConstraint(known->requires_token, tmpl->requires_token, known->params, tmpl->params) &&
             !complain(l.loc, "requires clause differs in template redeclaration")))
          return;
        if (is_member_specialization)
          specializeMember(*known, scope);
        known->params = mergeParams(known->params, tmpl->params, true);
        // "template <class T> constexpr T S::v;" says nothing that the class does not.
        const Token *p = &tokens[known->first_token];
        while (!p->is(Tok::Semi) && !p->is(Tok::Equal) && !p->is(Tok::LBrace))
          p = p->is(Tok::LParen) || p->is(Tok::LBracket) ? afterBracket(p) : p + 1;
        if (!is_qualified || !at(Tok::Semi) || p->is(Tok::Semi))
          known->first_token = tmpl->first_token, known->outer = is_qualified ? scope : l.outer;
      } else {
        if (!checkNameOfTemplate(*scope, d.name, Template::Variable, d.loc))
          return;
        declare(tmpl, *scope);
      }
      if (!failed() && !checkParamList(known ? known->params : tmpl->params))
        return;
    }
    return skipDeclaration();
  }

  // Members see their class.
  if (is_qualified)
    tmpl->outer = scope;
  Function *f = tmpl->function = createFunction(spec, d, *scope);
  f->special = SpecialMember::None;
  f->is_extern_c = false;
  f->is_inline = spec.is_inline || spec.is_constexpr || spec.is_consteval;
  f->is_constexpr = spec.is_constexpr || spec.is_consteval;
  f->is_consteval = spec.is_consteval;
  f->is_explicit = spec.is_explicit && !spec.explicit_token;
  mergeAttributes(*f, spec.attrs), mergeAttributes(*f, d.attrs);
  for (Decl *o = findPrevious(*scope, d, spec.is_friend); o && !known; o = o->next) {
    if (o->kind != DeclKind::Template || static_cast<Template *>(o)->template_kind != Template::Function)
      continue;
    auto *x = static_cast<Template *>(o);
    // Friends with constraints are different ones in each class that defines them.
    if (spec.is_friend && c && at(Tok::LBrace) && (tmpl->has_constraint || tmpl->requires_token || d.requires_token) &&
        friend_owners.contains(x) && !anyFriendOwner(x, [&](const Record &r) { return &r == l.outer->owner; }))
      continue;
    if (isSameParams(x->params, tmpl->params) && isSameFunction(*x->function, d.type, d.requires_token) &&
        isSame(x->function->type.element(), d.type.element()) &&
        isSameConstraint(x->requires_token, tmpl->requires_token, x->params, tmpl->params))
      known = x;
    else if (is_member_specialization && isSameParams(x->params, tmpl->params) &&
             isSameFunction(*x->function, d.type, x->function->requires_token))
      similar.push_back(x);
  }
  // Which of them has a constraint, if they are the same otherwise.
  if (similar.size() > 1)
    std::erase_if(similar, [&](const Template *x) { return !x->function->requires_token != !d.requires_token; });
  if (!known && similar.size() == 1)
    known = similar[0];
  checkNamedTypes(known ? known : tmpl);
  if (known
          ? !checkSameParams(known->params, tmpl->params, d.loc, false) || !checkExceptions(*known, *tmpl, d) ||
                !checkConstexpr(*known->function, spec, d) ||
                !checkNoDefaultArguments(
                    d.params, "default arguments cannot be added to a function template that has already been declared")
          : !checkDefaultArguments(*f) ||
                (!is_qualified && !spec.is_friend && !checkNameOfTemplate(*scope, d.name, Template::Function, d.loc)))
    return;
  if (!known && is_qualified && spec.is_friend && scope->kind == DeclScope::Namespace)
    return fail(d.loc, "friend declaration of '" + std::string(d.name->name) + "' does not match any declaration in " +
                           print(*scope));
  if (!known && is_qualified && !spec.is_friend)
    return fail(d.loc, "out-of-line definition of '" + std::string(d.name->name) +
                           "' does not match any declaration in " + print(*scope));
  if (at(Tok::LBrace) || at(Tok::Colon) || at(Tok::Try)) {
    tmpl->body_token = indexOf(t);
    noteTemplateBody(*tmpl, known ? *known : *tmpl, *l.outer);
    t = afterBody(t);
    f->is_defined = true;
    if (c && !is_qualified)
      f->is_inline = true;
  } else if (accept(Tok::Equal)) {
    f->is_deleted = at(Tok::Delete), f->is_defaulted = at(Tok::Default), f->is_defined = true;
    if (f->is_defaulted)
      return fail(d.loc, f->function_kind == FunctionKind::Operator && f->op != Tok::Equal
                             ? "comparison operator template cannot be defaulted"
                             : "only special member functions and comparison operators may be defaulted");
    if (!accept(Tok::Delete))
      return fail(t->loc, "a template of a function has no such definition");
    if (at(Tok::LParen))
      t = afterBracket(t);
    expect(Tok::Semi);
  } else {
    expect(Tok::Semi);
  }
  if (failed())
    return;
  if (known) {
    if (tmpl->body_token) {
      const bool replaces = is_member_specialization && !std::exchange(known->is_member_specialization, true);
      if (!replaces && (known->definition || known->body_token))
        return fail(d.loc, "redefinition of '" + std::string(d.name->name) + "'");
      known->definition = tmpl;
    }
    known->function->is_inline |= f->is_inline, known->function->is_constexpr |= f->is_constexpr;
    known->function->is_defined |= f->is_defined;
    known->params = mergeParams(known->params, tmpl->params, false);
    if (known->is_hidden && !spec.is_friend)
      known->is_hidden = false, known->order = tmpl->order;
  } else {
    tmpl->is_hidden = spec.is_friend;
    declare(tmpl, *scope);
  }
  if (spec.is_friend && c)
    addFriend(*c, known ? known : tmpl),
        friend_owners.emplace(known ? known : tmpl, static_cast<Record *>(l.outer->owner));
}

// A function with "auto" in its parameters is a template.
bool Parser::isAbbreviated(const Declarator &d) {
  return d.type->isFunction() && options.lang.standard >= LangOptions::CXX20 &&
         std::any_of(d.type->params.begin(), d.type->params.end(), [&](QualType p) { return containsAuto(p); });
}

void Parser::parseAbbreviated(ClassState *c, const Token *start) {
  t = start;
  NamesGuard guard(*this);
  ParamLists l{.loc = t->loc, .outer = names};
  names = createScope(names), names_depth = depth();
  parseTemplateDeclaration(c, l);
}

// A constructor template of a base that a using-declaration brings.
void Parser::inheritTemplate(Record &r, Template &from) {
  Template *tmpl = arena.create<Template>(from);
  tmpl->next = nullptr;
  tmpl->inherited = &from;
  declare(tmpl, r.members);
  tmpl->access = from.access;
}

//===----------------------------------------------------------------------===//
// Parameters of functions that are packs
//===----------------------------------------------------------------------===//

// The ellipsis that makes the parameter at `p` a pack, or null. `end` is set to its end.
const Token *Parser::dotsOfParameter(const Token *p, const Token **end, bool *has_auto) {
  const Token *const start = p, *dots = nullptr;
  while (!p->is(Tok::Comma) && !p->is(Tok::RParen) && !p->is(Tok::Equal) && !p->is(Tok::Eof)) {
    if (has_auto)
      *has_auto |= p->is(Tok::Auto) && !dots;
    if (p->is(Tok::Ellipsis)) {
      if (dots)
        break;
      dots = p;
    } else if (p->is(Tok::LParen)) {
      // T (&...x)[N]
      const Token *q = p + 1;
      while (q->is(Tok::Amp) || q->is(Tok::AmpAmp) || q->is(Tok::Star))
        ++q;
      if (q != p + 1 && q->is(Tok::Ellipsis))
        dots = q;
      p = afterBracket(p);
      continue;
    } else if (p->is(Tok::LBracket) || p->is(Tok::LBrace)) {
      p = afterBracket(p);
      continue;
    } else if (p->is(Tok::Less) && p != start) {
      if (const Token *after = afterTemplateArgs(p)) {
        p = after;
        continue;
      }
    }
    ++p;
  }
  if (end)
    *end = p;
  return dots;
}

bool Parser::parseParameterPack(std::vector<Variable *> &params, std::vector<QualType> &param_types,
                                std::vector<PackDecl *> &packs) {
  if (!num_packs && !invented)
    return false;
  const Token *const start = t, *end;
  bool has_auto = false;
  const Token *const dots = dotsOfParameter(t, &end, &has_auto);
  if (!dots)
    return false;
  if (end->is(Tok::Equal)) {
    fail(end->loc, "parameter pack cannot have a default argument");
    return true;
  }
  const bool is_known_auto =
      has_auto && num_autos < auto_args.size() && auto_args[num_autos].kind == TemplateArg::Pack && !invented;
  if (is_signature && ((has_auto && invented) || isDependent(start, end))) {
    // In an alias a pack may have elements that are expansions.
    std::vector<const PackDecl *> known;
    if (!has_auto)
      findPacks(start, end, known);
    if (!known.empty()) {
      for (size_t i = 0; i != known[0]->elements.size() && !failed(); ++i) {
        const PackIndexGuard guard(*this, i);
        t = start;
        parseParameter(params, param_types);
        if (!failed() && isExpansion(known[0]->elements[i]))
          params.back()->type = param_types.back() = types.packExpansion(param_types.back());
      }
      t = end;
      return true;
    }
    parseParameter(params, param_types);
    if (failed())
      return true;
    params.back()->type = param_types.back() = types.packExpansion(param_types.back());
    return true;
  }
  size_t size;
  const uint32_t first_auto = num_autos;
  if (is_known_auto) {
    size = auto_args[num_autos].count;
  } else {
    std::vector<const PackDecl *> found;
    findPacks(start, end, found);
    if (found.empty())
      return false;
    size = packSize(start, end);
  }
  std::vector<Decl *> elements;
  for (size_t i = 0; i != size && !failed(); ++i) {
    const PackIndexGuard guard(*this, i);
    t = start, num_autos = first_auto;
    parseParameter(params, param_types, /*is_pack_element=*/true);
    if (!failed())
      elements.push_back(params.back());
  }
  if (failed())
    return true;
  t = end;
  if (is_known_auto)
    num_autos = first_auto + 1;
  PackDecl *pack_decl =
      create<PackDecl>(DeclKind::Pack, start->loc, dots[1].is(Tok::Identifier) ? dots[1].ident : nullptr, {});
  pack_decl->elements = arena.copy(std::span<Decl *const>(elements));
  pack_decl->is_variable = true;
  packs.push_back(pack_decl);
  ++num_packs;
  if (pack_decl->name)
    bind(pack_decl);
  return true;
}

void Parser::bindParameters(Function &f) {
  for (Variable *p : f.params)
    if (!p->is_pack_element)
      bindParameter(p);
  for (PackDecl *p : f.packs)
    if (p->name)
      bind(p);
}

//===----------------------------------------------------------------------===//
// Specializations and explicit instantiations
//===----------------------------------------------------------------------===//

Record *Parser::declareClassSpecialization(QualifiedName &q, bool is_union, SourceLoc loc) {
  std::vector<TemplateArg> args;
  if (!q.tmpl || q.tmpl->template_kind != Template::Class) {
    fail(loc, "expected the name of a class template");
    return nullptr;
  }
  if (!completeArgs(*q.tmpl, q.args, args, loc))
    return nullptr;
  Record *r = classInstance(*q.tmpl, args, loc);
  Instance &i = const_cast<Instance &>(*r->instance);
  if (!checkNamespaceOf(*q.tmpl, "class template specialization", loc))
    return nullptr;
  if ((r->is_complete || r->has_names) && !i.is_explicit_specialization) {
    fail(loc, "explicit specialization of '" + print(r->type) + "' after instantiation");
    return nullptr;
  }
  i.is_explicit_specialization = true;
  r->is_union = is_union;
  return r;
}

// The function of a template, or the member of a class made from one, that the declaration says.
Function *Parser::findSpecialized(Declarator &d, bool is_instantiation) {
  DeclScope *scope = d.id && d.id->is_qualified ? d.id->scope : names;
  const FunctionKind kind = d.id ? d.id->function_kind : FunctionKind::Plain;
  const bool has_args = d.id && d.id->has_args;
  if (!scope || !d.name)
    return nullptr;
  Decl *first = lookupInScopeOf(*scope, has_args && d.id->tmpl ? d.id->tmpl->name : d.name);
  if (scope->kind == DeclScope::Class && !has_args) {
    if (Function *f = d.requires_token || d.attrs.enable_if_hash
                          ? findFunction(first, d.type, kind, d.requires_token, d.attrs.enable_if_hash)
                          : nullptr)
      return f;
    // The one that a call would take.
    Function *best = nullptr;
    for (Decl *o = first; o; o = o->next)
      if (auto *f = static_cast<Function *>(o);
          o->kind == DeclKind::Function && (f->requires_token || !d.requires_token) &&
          findFunction(o, d.type, kind, f->requires_token) == f && satisfiesConstraints(*f) &&
          (!best || compareConstraints(*f, *best) > 0))
        best = f;
    if (best)
      return best;
  }
  std::vector<Decl *> found;
  collectOverloads(first, found);
  // Only templates of the scope have specializations, not those that using-declarations name.
  auto is_foreign = [&](const Decl *o) {
    const DeclScope *home = o->scope;
    while (home && home != scope && home->owner && home->kind == DeclScope::Namespace &&
           static_cast<const NamespaceDecl *>(home->owner)->is_inline)
      home = home->parent;
    return home != scope;
  };
  if (!is_instantiation && scope->kind == DeclScope::Namespace)
    std::erase_if(found, is_foreign);
  Function *best = nullptr;
  std::vector<Function *> fitting;
  for (Decl *o : found) {
    if (o->kind != DeclKind::Template)
      continue;
    Function *f =
        deduceFromType(static_cast<Template &>(*o), has_args ? d.id->args : std::vector<TemplateArg>(), d.type);
    if (f && !satisfiesConstraints(*f))
      f = nullptr;
    if (f)
      fitting.push_back(f);
    if (f && (!best || isMoreSpecialized(*f->instance->from, *best->instance->from)))
      best = f;
  }
  for (Function *f : fitting)
    if (f != best && !isMoreSpecialized(*best->instance->from, *f->instance->from) && !failed()) {
      fail(d.loc, is_instantiation ? "partial ordering for explicit instantiation of '" + nameOf(*f) + "' is ambiguous"
                                   : "function template specialization '" + nameOf(*f) +
                                         "' ambiguously refers to more than one function template; explicitly specify "
                                         "additional template arguments to identify a particular function template");
      return nullptr;
    }
  return best;
}

Function *Parser::declareFunctionSpecialization(DeclSpec &spec, Declarator &d) {
  Function *f = findSpecialized(d, /*is_instantiation=*/false);
  if (!f) {
    if (!failed())
      fail(d.loc, "no function template matches function template specialization '" + std::string(d.name->name) + "'");
    return nullptr;
  }
  if (f->instance && f->instance->from &&
      !checkNamespaceOf(*f->instance->from, "function template specialization", d.loc))
    return nullptr;
  if (!f->instance)
    f->instance = createInstance(nullptr, {});
  if (!f->instance->is_explicit_specialization)
    f->first_loc = d.loc;
  const_cast<Instance &>(*f->instance).is_explicit_specialization = true;
  f->body_token = 0, f->is_defined = f->is_deleted = f->is_defaulted = false;
  const bool is_in_class = !(d.id && d.id->is_qualified) && names->kind == DeclScope::Class &&
                           (at(Tok::LBrace) || at(Tok::Colon) || at(Tok::Try));
  f->is_inline = spec.is_inline || spec.is_constexpr || spec.is_consteval || is_in_class;
  f->is_constexpr = spec.is_constexpr || spec.is_consteval;
  f->is_linkonce = f->is_inline && f->linkage == Linkage::External;
  const bool is_noexcept = d.type.isNoexcept() || (f->function_kind == FunctionKind::Destructor && !d.noexcept_token &&
                                                   !d.may_throw && isNoexcept(*f));
  f->noexcept_token = d.noexcept_token, f->is_exception_known = d.may_throw;
  f->type = types.method(d.type, d.type->method_quals, d.type->ref_qualifier, is_noexcept);
  f->has_deduced_result = containsAuto(d.type.element());
  const std::string message =
      "default argument not permitted on an explicit specialization of function '" + nameOf(*f) + "'";
  if (!checkNoDefaultArguments(d.params, message.c_str()))
    return nullptr;
  mergeParameters(*f, d, true);
  mergeAttributes(*f, spec.attrs), mergeAttributes(*f, d.attrs);
  return f;
}

Variable *Parser::declareVariableSpecialization(DeclSpec &spec, Declarator &d, QualType type) {
  std::vector<TemplateArg> args;
  if (!d.id->tmpl || d.id->tmpl->template_kind != Template::Variable) {
    fail(d.loc, "expected the name of a variable template");
    return nullptr;
  }
  if (!completeArgs(*d.id->tmpl, d.id->args, args, d.loc))
    return nullptr;
  if (instances.contains({d.id->tmpl, args})) {
    fail(d.loc, "explicit specialization of '" + std::string(d.id->tmpl->name->name) + "' after instantiation");
    return nullptr;
  }
  Variable *v = createVariableInstance(*d.id->tmpl, args, spec, d);
  v->type = type;
  const_cast<Instance &>(*v->instance).is_explicit_specialization = true;
  v->is_inline = spec.is_inline;
  v->is_linkonce = v->is_inline && v->linkage == Linkage::External;
  return v;
}

// friend void f(A) that names a function of a template in another scope.
Function *Parser::findTemplateFriend(Decl *first, QualType type) {
  std::vector<Decl *> found;
  collectOverloads(first, found);
  for (Decl *d : found)
    if (d->kind == DeclKind::Template)
      if (Function *f = deduceFromType(static_cast<Template &>(*d), {}, type))
        return f;
  return nullptr;
}

void Parser::noteExplicitInstantiation(Entity &e, bool is_extern) {
  if (e.instance && e.instance->is_explicit_specialization)
    return;
  if (!e.instance)
    e.instance = createInstance(nullptr, {});
  Instance &i = const_cast<Instance &>(*e.instance);
  i.is_explicit_instantiation = true;
  i.is_extern = is_extern;
  if (!is_extern) {
    // A variable has its definition even if nothing here uses it.
    e.is_used |= e.kind == DeclKind::Variable;
    client.first_uses.push_back(&e);
  }
}

// The members in the order of their declarations: that of the table depends on addresses.
std::vector<Decl *> Parser::membersInOrder(const Record &r) {
  readAllPending(r.members);
  std::vector<Decl *> members;
  for (Decl *d : r.members.table)
    for (; d; d = d->next)
      members.push_back(d);
  std::sort(members.begin(), members.end(), [](const Decl *a, const Decl *b) { return a->order < b->order; });
  return members;
}

// All members that have a definition, also of classes in it.
void Parser::instantiateMembers(Record &r, bool is_extern) {
  if (!is_extern && r.is_dynamic)
    client.defineVirtualTable(r);
  for (Decl *d : membersInOrder(r)) {
    if (failed())
      return;
    if (d->kind == DeclKind::Function) {
      auto &f = static_cast<Function &>(*d);
      if (!f.is_deleted && !f.is_implicit && !f.inherited && !(f.is_defaulted && f.is_trivial) &&
          !f.attrs.is_not_instantiated && satisfiesConstraints(f))
        noteExplicitInstantiation(f, is_extern);
    } else if (d->kind == DeclKind::Variable) {
      if (!static_cast<Variable *>(d)->attrs.is_not_instantiated)
        noteExplicitInstantiation(static_cast<Variable &>(*d), is_extern);
    } else if (d->kind == DeclKind::Record && d != &r) {
      auto &inner = static_cast<Record &>(*d);
      if (inner.member_of && !inner.is_not_instantiated && completeRecord(inner))
        instantiateMembers(inner, is_extern);
    }
  }
}

// Behind "template".
void Parser::parseExplicitInstantiation(bool is_extern, SourceLoc loc) {
  // The names of what is instantiated can be private.
  const bool outer_access = std::exchange(ignores_access, true);
  if (isClassTemplate(t)) {
    next();
    Attributes attrs;
    parseAttributes(attrs);
    const QualType type = parseTypeOfName(false);
    ignores_access = outer_access;
    if (failed())
      return;
    if (!type || !type->isRecord())
      return fail(loc, "explicit instantiation of something that is no class made from a template");
    Record &r = *type->record;
    if (!r.instance)
      r.instance = createInstance(nullptr, {});
    Instance &i = const_cast<Instance &>(*r.instance);
    if (i.from && !checkNamespaceOf(*i.from, "explicit instantiation", loc))
      return;
    if (!i.is_explicit_specialization) {
      const bool was_complete = r.is_complete || r.has_names,
                 was_definition = i.is_explicit_instantiation && !i.is_extern;
      if (was_definition && !is_extern &&
          !complain(loc, "duplicate explicit instantiation of '" + std::string(r.name->name) +
                             (i.from ? print(i.args) : "") + "'"))
        return;
      i.is_explicit_instantiation = true;
      i.is_extern = is_extern && !was_definition;
      if (!is_extern && !completeRecord(r))
        return failed() ? void() : fail(loc, "explicit instantiation of undefined template '" + print(type) + "'");
      if (was_complete || !i.from)
        instantiateMembers(r, i.is_extern);
    }
    return expect(Tok::Semi);
  }
  DeclSpec spec;
  Declarator d;
  NamesGuard guard(*this);
  parseDeclaration(spec, d);
  ignores_access = outer_access;
  if (failed())
    return;
  if (d.type->isFunction()) {
    Function *f = findSpecialized(d, /*is_instantiation=*/true);
    if (!f)
      return failed() ? void()
                      : fail(loc, "explicit instantiation of '" + std::string(d.name->name) +
                                      "' does not refer to a function template, variable template, member function, "
                                      "member class, or static data member");
    if (f->instance && f->instance->from && !checkNamespaceOf(*f->instance->from, "explicit instantiation", loc))
      return;
    if (!is_extern && !(f->instance && f->instance->is_explicit_specialization))
      explicit_instantiations.push_back({f, loc});
    noteExplicitInstantiation(*f, is_extern);
  } else {
    Variable *v = nullptr;
    if (d.id && d.id->tmpl && d.id->has_args)
      v = variableOfTemplate(*d.id->tmpl, d.id->args, loc);
    else if (d.id && d.id->scope &&
             (d.id->scope->kind != DeclScope::Class || completeRecord(*static_cast<Record *>(d.id->scope->owner))))
      for (Decl *o = find(*d.id->scope, d.name); o && !v; o = o->next)
        if (o->kind == DeclKind::Variable)
          v = static_cast<Variable *>(o);
    if (!v)
      return failed() ? void() : fail(loc, "explicit instantiation of something that is no variable of a template");
    noteExplicitInstantiation(*v, is_extern);
  }
  expect(Tok::Semi);
}
