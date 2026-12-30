//===- ClassDeduction.cpp - Arguments of class templates; tuples, lists ---===//
#include "Parse/Templates.h"

using namespace lamvil;
using namespace lamvil::hir;

//===----------------------------------------------------------------------===//
// Names of the library
//===----------------------------------------------------------------------===//

// The template std::name, or null.
Template *Parser::templateOfStd(std::string_view name) {
  Decl *d = find(global_names, specialName("std"));
  if (!d || d->kind != DeclKind::Namespace)
    return nullptr;
  return templateAmong(lookupInScopeOf(static_cast<NamespaceDecl *>(d)->members, specialName(name)));
}

QualType Parser::initializerListOf(QualType element, SourceLoc loc) {
  Template *tmpl = templateOfStd("initializer_list");
  if (!tmpl) {
    fail(loc, "cannot deduce type of initializer list because std::initializer_list was not found; include "
              "<initializer_list>");
    return types.intType();
  }
  const TemplateArg arg = TemplateArg::ofType(element);
  return typeOfTemplateId(*tmpl, {&arg, 1}, loc);
}

bool Parser::isDependentInitializerList(QualType type) {
  return type->kind == TypeKind::TemplateId && type->decl == templateOfStd("initializer_list") &&
         type->args.size() == 1 && type->args[0].kind == TemplateArg::Type;
}

// Templates that no source defines.
void Parser::addBuiltinTemplates() {
  auto add_one = [&](std::string_view name, Template::Builtin builtin, std::vector<TemplateParam> params) {
    Template *tmpl = create<Template>(DeclKind::Template, 0, specialName(name), {});
    tmpl->template_kind = Template::Alias;
    tmpl->builtin = builtin;
    tmpl->outer = tmpl->scope = &global_names;
    tmpl->params = copyParams(params);
    declare(tmpl, global_names);
    tmpl->order = 0;
  };
  TemplateParam type, pack, value, tmpl;
  pack.is_pack = true;
  value.kind = TemplateParam::Value;
  value.type = types.sizeType();
  tmpl.kind = TemplateParam::Template;
  TemplateParam auto_value = value;
  auto_value.type = types.get(TypeKind::Auto);
  add_one("__make_integer_seq", Template::MakeIntegerSequence, {tmpl, type, auto_value});
  add_one("__type_pack_element", Template::TypePackElement, {value, pack});
}

QualType Parser::typeOfBuiltinTemplate(const Template &tmpl, std::span<const TemplateArg> args, SourceLoc loc) {
  if (tmpl.builtin == Template::TypePackElement) {
    if (uint64_t(args[0].value) < args[1].count)
      return args[1].pack[uint64_t(args[0].value)].type;
    fail(loc, "a parameter pack may not be accessed at an out of bounds index");
    return types.intType();
  }
  if (args[2].value < 0 || args[2].value > 1 << 20) {
    fail(loc, "invalid length of an integer sequence");
    return types.intType();
  }
  std::vector<TemplateArg> all{args[1]};
  for (int64_t i = 0; i != args[2].value; ++i) {
    all.push_back(TemplateArg::ofInteger(args[1].type, i));
  }
  return typeOfTemplateId(static_cast<Template &>(*const_cast<Decl *>(args[0].decl)), all, loc);
}

//===----------------------------------------------------------------------===//
// Structured bindings of tuples
//===----------------------------------------------------------------------===//

// Returns false if the type is no tuple.
bool Parser::bindTuple(const DeclSpec &spec, Variable &object, QualType type,
                       std::span<const std::pair<Identifier *, SourceLoc>> parts, std::vector<NodeId> *out) {
  Template *size_template = templateOfStd("tuple_size"), *element_template = templateOfStd("tuple_element");
  if (!size_template || !element_template || size_template->template_kind != Template::Class)
    return false;
  const SourceLoc loc = object.loc;
  const TemplateArg own = TemplateArg::ofType(type);
  Record *size_record = classInstance(*size_template, {&own, 1}, loc);
  if (!completeRecord(*size_record))
    return failed();
  Decl *d = lookupMember(*size_record, specialName("value"));
  if (!d)
    return failed();
  QualifiedName q;
  q.is_qualified = true, q.scope = &size_record->members;
  __int128 count = 0;
  NodeId value = nameDecl(d, q, NodeId::None, false, loc);
  if (failed() || !constantInteger(value, count) || count != __int128(parts.size())) {
    if (!failed())
      fail(loc, "type '" + print(type) + "' decomposes into " + std::to_string(int64_t(count)) + " elements, but " +
                    std::to_string(parts.size()) + " names were provided");
    return true;
  }
  // A member function template get<I>() goes first.
  Identifier *get = specialName("get");
  Decl *const members = lookupMember(*type->record, get), *member_get = nullptr;
  for (Decl *m = members; m; m = m->next)
    if (Decl *x = targetOf(m); x->kind == DeclKind::Template &&
                               static_cast<Template *>(x)->template_kind == Template::Function &&
                               !static_cast<Template *>(x)->params.empty() &&
                               static_cast<Template *>(x)->params[0].kind == TemplateParam::Value)
      member_get = members;
  for (size_t i = 0; i != parts.size() && !failed(); ++i) {
    const TemplateArg index = TemplateArg::ofInteger(types.sizeType(), i);
    const TemplateArg element_args[] = {index, own};
    const QualType holder = typeOfTemplateId(*element_template, element_args, loc);
    if (failed() || !holder->isRecord() || !requireComplete(holder, loc))
      return true;
    const QualType element = typeOfDecl(lookupMember(*holder->record, specialName("type")));
    if (!element) {
      fail(loc, "std::tuple_element has no type");
      return true;
    }
    NodeId e = nameVariable(object, loc);
    if (!object.type->isLValueReference())
      e = toXValue(e, loc);
    NodeId init;
    std::vector<Decl *> found;
    if (member_get) {
      collectOverloads(member_get, found);
      Function *f = resolve(found, e, {}, {&index, 1}, false, "get", loc);
      init = f ? buildCall(*f, e, {}, loc) : errorNode(loc);
    } else {
      lookupByArguments(get, {&e, 1}, found);
      Function *f = resolve(found, NodeId::None, {&e, 1}, {&index, 1}, false, "get", loc);
      init = f ? buildCall(*f, NodeId::None, {&e, 1}, loc) : errorNode(loc);
    }
    if (failed())
      return true;
    if (Decl *other = lookupInScope(parts[i].first); other && !isTypeLikeDecl(other) && !isPlaceholder(*other)) {
      fail(parts[i].second, "redefinition of '" + std::string(parts[i].first->name) + "'");
      return true;
    }
    const Node n = node(init);
    Variable *v = createBinding(spec, types.referenceTo(element, !n.isLValue() || n.isXValue()), parts[i].first,
                                parts[i].second, out);
    v->is_tuple_element = !element->isReference();
    v->is_repeated = lookupInScope(v->name);
    init = bindReference(v->type, init, loc);
    if (failed())
      return true;
    extendTemporaries(init, false);
    initializeBinding(*v, fullExpression(init), out);
    out ? bind(v) : declare(v, *names);
  }
  return true;
}

//===----------------------------------------------------------------------===//
// Deduction of the arguments of a class
//===----------------------------------------------------------------------===//

// One declaration in the body of a class, up to what follows it. `has_params`: the parser is behind them.
void Parser::skipMember(bool has_params) {
  const bool is_type = at(Tok::Struct) || at(Tok::Class) || at(Tok::Union) || at(Tok::Enum) || at(Tok::Typedef);
  while (!at(Tok::Eof) && !at(Tok::RBrace)) {
    if (accept(Tok::Semi))
      return;
    if (accept(Tok::Requires)) {
      skipConstraint();
      continue;
    }
    if (at(Tok::Equal)) {
      while (!at(Tok::Semi) && !at(Tok::Eof) && !at(Tok::RBrace))
        t = at(Tok::LParen) || at(Tok::LBracket) || at(Tok::LBrace) ? afterBracket(t) : t + 1;
    } else if (has_params && (at(Tok::LBrace) || at(Tok::Colon) || at(Tok::Try))) {
      t = afterBody(t);
      return;
    } else if (at(Tok::LParen) || at(Tok::LBracket) || at(Tok::LBrace)) {
      has_params |= at(Tok::LParen) && !is_type && !t[-1].is(Tok::Alignas) && !t[-1].is(Tok::Attribute);
      t = afterBracket(t);
    } else {
      next();
    }
  }
}

// The parameters of a constructor. What a parameter is that needs the class is only known with its arguments.
void Parser::parseConstructorGuide(Template &tmpl, std::span<const TemplateParam> params) {
  Declarator d;
  d.name = specialName("{guide}");
  d.loc = t->loc;
  d.token = indexOf(t);
  next();
  const Token *const close = afterBracket(t) - 1;
  next();
  ScopeGuard scope_guard(*this);
  const bool outer_prototype = std::exchange(is_in_prototype, true);
  std::vector<QualType> param_types;
  bool is_variadic = false;
  while (!failed() && t != close) {
    const Token *const start = t;
    if (accept(Tok::Ellipsis)) {
      is_variadic = true;
      break;
    }
    if (at(Tok::Void) && &peek() == close)
      break;
    const size_t num_params = d.params.size();
    bool is_valid;
    {
      Trial trial(*this);
      if (!parseParameterPack(d.params, param_types, d.packs))
        is_variadic = parseParameter(d.params, param_types);
      if (!failed() && t != close && !at(Tok::Comma) && !at(Tok::Ellipsis))
        fail(t->loc, "expected ')'");
      is_valid = trial.succeed();
    }
    if (is_fatal)
      return;
    if (!is_valid) {
      d.params.resize(num_params), param_types.resize(num_params);
      t = start;
      const bool outer_end = std::exchange(is_greater_end, false);
      skipInitializer();
      is_greater_end = outer_end;
      const Token *end = t;
      Variable *v = create<Variable>(DeclKind::Variable, start->loc, nullptr,
                                     types.dependentTokens(specialName(std::to_string(indexOf(start)))));
      v->is_parameter = v->is_local = true;
      for (const Token *p = start; p != end; ++p) {
        if (p->is(Tok::Equal))
          v->default_token = indexOf(p) + 1;
        if (p->is(Tok::LParen) || p->is(Tok::LBrace) || p->is(Tok::LBracket))
          p = afterBracket(p) - 1;
      }
      if (end[-1].is(Tok::Ellipsis))
        v->type = types.packExpansion(v->type);
      d.params.push_back(v);
      param_types.push_back(v->type);
    }
    accept(Tok::Comma);
  }
  is_in_prototype = outer_prototype;
  t = close + 1;
  addGuide(tmpl, params, d, types.function(types.voidType(), param_types, true, is_variadic));
}

Template *Parser::addGuide(Template &tmpl, std::span<const TemplateParam> params, Declarator &d, QualType type) {
  Template *guide = create<Template>(DeclKind::Template, d.loc, d.name, {});
  guide->template_kind = Template::Function;
  guide->params = copyParams(params);
  guide->outer = tmpl.outer, guide->scope = tmpl.scope;
  guide->first_token = d.token;
  guide->is_implicit_guide = true;
  d.type = type;
  Function *f = create<Function>(DeclKind::Function, d.loc, d.name, d.type);
  f->scope = tmpl.scope;
  f->declarator_token = d.token;
  mergeParameters(*f, d, true);
  guide->function = f;
  guide->next = tmpl.guides;
  tmpl.guides = guide;
  return guide;
}

// The guide of an aggregate has a parameter for each base and member. The parser is behind the name of the class.
void Parser::addAggregateGuide(Template &tmpl) {
  Trial trial(*this);
  Declarator guide;
  guide.name = specialName("{guide}"), guide.loc = t->loc, guide.token = indexOf(t);
  std::vector<QualType> param_types;
  auto add = [&](QualType type, Identifier *name = nullptr) {
    if (type->isArray())
      type = types.referenceTo(type, true);
    Variable *v = create<Variable>(DeclKind::Variable, t->loc, name, type);
    v->is_parameter = v->is_local = true;
    guide.params.push_back(v), param_types.push_back(type);
  };
  if (at(Tok::Identifier) && t->ident->name == "final")
    next();
  if (accept(Tok::Colon))
    do {
      if (at(Tok::Virtual) || at(Tok::Private) || at(Tok::Protected))
        return;
      accept(Tok::Public);
      const QualType type = parseTypeName();
      if (failed())
        return;
      add(accept(Tok::Ellipsis) ? types.packExpansion(type) : type);
    } while (accept(Tok::Comma));
  if (!at(Tok::LBrace))
    return;
  const Token *const close = afterBracket(t) - 1;
  next();
  while (t < close && !failed()) {
    if (at(Tok::Public) && peek().is(Tok::Colon)) {
      next(), next();
      continue;
    }
    if (at(Tok::Private) || at(Tok::Protected) || at(Tok::Virtual))
      return;
    // A name before "(" is that of a function.
    bool is_field = !at(Tok::Using) && !at(Tok::Typedef) && !at(Tok::Friend) && !at(Tok::Static) &&
                    !at(Tok::Template) && !at(Tok::StaticAssert) && !at(Tok::Tilde) && !at(Tok::Enum) && !at(Tok::Semi);
    for (const Token *p = t; is_field && !p->is(Tok::Semi) && !p->is(Tok::Equal) && !p->is(Tok::LBrace);
         p = p->is(Tok::LBracket) || p->is(Tok::Attribute) || p->is(Tok::Alignas)
                 ? afterBracket(p->is(Tok::LBracket) ? p : p + 1)
                 : p + 1)
      if (p->is(Tok::Operator) || (p->is(Tok::LParen) && p[-1].is(Tok::Identifier)))
        is_field = false;
    if (!is_field) {
      skipMember();
      continue;
    }
    DeclSpec spec;
    parseSpecifiers(spec);
    do {
      Declarator d;
      d.loc = t->loc;
      if (!failed() && !at(Tok::Colon))
        parseDeclarator(spec.type, d);
      if (failed() || (d.type && d.type->isFunction()))
        return;
      add(d.type ? d.type : spec.type, d.name);
      while (!at(Tok::Comma) && !at(Tok::Semi) && !at(Tok::Eof))
        t = at(Tok::LParen) || at(Tok::LBrace) || at(Tok::LBracket) ? afterBracket(t) : t + 1;
    } while (accept(Tok::Comma));
    accept(Tok::Semi);
  }
  if (failed() || param_types.empty())
    return;
  Template *g = addGuide(tmpl, tmpl.params, guide, types.function(types.voidType(), param_types, true, false));
  g->is_aggregate_guide = true;
  g->function->num_required = std::find_if(param_types.begin(), param_types.end(), [](QualType p) {
                                return p->kind != TypeKind::PackExpansion;
                              }) != param_types.end();
}

// The guide for E{.a = x}: only the members that are named have a parameter. Null if they are not all in order.
Template *Parser::designatedGuide(const Template &guide, std::span<Identifier *const> names) {
  Declarator d;
  std::vector<QualType> param_types;
  size_t next = 0;
  for (Variable *p : guide.function->params)
    if (next != names.size() && p->name == names[next])
      d.params.push_back(p), param_types.push_back(p->type), ++next;
  if (next != names.size())
    return nullptr;
  Template *result = arena.create<Template>(guide);
  result->function = arena.create<Function>(*guide.function);
  result->function->type = types.function(types.voidType(), param_types, true, false);
  mergeParameters(*result->function, d, true);
  return result;
}

// [over.match.class.deduct]: the parameters of the guide of an aggregate for a list. A member whose braces are left out
// has one for each element, and a string is taken as an array. Returns false if they are as before.
bool Parser::elideBraces(std::vector<GuideParam> &params, std::span<const NodeId> values) {
  std::vector<GuideParam> result;
  bool is_changed = false;
  auto add = [&](auto &self, QualType type, Identifier *name) -> void {
    const size_t i = result.size();
    const QualType part = type->kind == TypeKind::RValueReference && type.element()->isArray() ? type.element() : type;
    if (i >= values.size() || node(values[i]).is(NodeKind::BracedList)) {
      // It stays as it is.
    } else if (part->isArray()) {
      is_changed = true;
      if (node(values[i]).is(NodeKind::String) && !part.element()->isArray()) {
        type = types.referenceTo(types.qualified(part, QualType::Const), false);
      } else if (part->args.empty() && !part->is_unbounded) {
        for (uint64_t n = 0; n != part->count && result.size() < values.size(); ++n)
          self(self, part.element(), name);
        return;
      }
    } else if (!type->is_dependent && type->isRecord() && completeRecord(*type->record) && type->record->is_aggregate &&
               !conversionTo(values[i], type)) {
      is_changed = true;
      for (const BaseClass &b : type->record->bases)
        self(self, b.record->type, name);
      for (const Field *f : type->record->fields)
        if (f->name && result.size() < values.size())
          self(self, f->type, name);
      return;
    }
    result.push_back({type, name});
  };
  for (const GuideParam &p : params)
    add(add, p.type, p.name);
  if (is_changed)
    params = std::move(result);
  return is_changed;
}

Template *Parser::elidedGuide(const Template &guide, std::span<const NodeId> values) {
  std::vector<GuideParam> params;
  for (const Variable *p : guide.function->params)
    params.push_back({p->type, p->name});
  if (!elideBraces(params, values))
    return nullptr;
  Declarator d;
  std::vector<QualType> param_types;
  for (auto [type, name] : params) {
    d.params.push_back(create<Variable>(DeclKind::Variable, guide.loc, name, type));
    d.params.back()->is_parameter = d.params.back()->is_local = true;
    param_types.push_back(type);
  }
  Template *result = arena.create<Template>(guide);
  result->function = arena.create<Function>(*guide.function);
  result->function->type = types.function(types.voidType(), param_types, true, false);
  mergeParameters(*result->function, d, true);
  result->function->num_required = guide.function->num_required;
  return result;
}

// A name for a type in the class, which the parameters of constructors may use. The parser stays before it.
Template *Parser::shortenedGuide(const Template &guide) {
  Template *tmpl = arena.create<Template>(guide);
  Function *f = tmpl->function = arena.create<Function>(*guide.function);
  f->params = f->params.first(f->params.size() - 1);
  f->type = types.function(types.voidType(), guide.function->type.raw()->params.first(f->params.size()), true, false);
  f->num_required = std::min<size_t>(f->num_required, f->params.size());
  return tmpl;
}

void Parser::declareForGuides(DeclScope &scope) {
  const Token *const start = t;
  {
    Trial trial(*this);
    DeclSpec spec;
    Declarator d;
    if (accept(Tok::Using)) {
      d.name = t->ident;
      next(), next();
      d.type = parseTypeName();
    } else {
      parseSpecifiers(spec);
      d.loc = t->loc;
      if (!failed())
        parseDeclarator(spec.type, d);
    }
    if (trial.succeed() && at(Tok::Semi) && d.name && !find(scope, d.name))
      declare(create<Decl>(DeclKind::Typedef, start->loc, d.name, d.type), scope);
  }
  t = start;
}

// The types that the class declares up to the token `end`.
void Parser::declareTypesOf(Template &tmpl, uint32_t end, DeclScope &scope) {
  InstantiationGuard guard(*this, tmpl.body_token, &scope, /*is_immediate=*/true);
  while (!at(Tok::LBrace) && !at(Tok::Eof))
    t = at(Tok::LParen) ? afterBracket(t) : t + 1;
  next();
  while (indexOf(t) < end && !at(Tok::RBrace) && !failed()) {
    if (t[1].is(Tok::Colon)) {
      next(), next();
      continue;
    }
    if (at(Tok::Typedef) || (at(Tok::Using) && peek(2).is(Tok::Equal)))
      declareForGuides(scope);
    if (!failed())
      skipMember();
  }
}

// Inside of the class its name without arguments is `type`.
void Parser::declareInjected(Template &tmpl, QualType type, DeclScope &scope) {
  auto *u = create<UsingDecl>(DeclKind::Using, tmpl.loc, tmpl.name, {});
  u->target = create<Decl>(DeclKind::Typedef, tmpl.loc, tmpl.name, type);
  u->is_injected = true;
  Decl *&slot = scope.slot(tmpl.name, arena);
  scope.count += !slot;
  slot = u;
}

// Makes a guide of each constructor.
void Parser::addConstructorGuides(Template &tmpl) {
  if (tmpl.has_constructor_guides || !tmpl.is_defined)
    return;
  tmpl.has_constructor_guides = true;
  std::vector<TemplateArg> args;
  for (const TemplateParam &p : tmpl.params)
    args.push_back(dependentArg(p, 0, args.size()));
  DeclScope *scope = bindArguments(tmpl.outer, tmpl.params, args);
  declareInjected(tmpl, types.templateId(&tmpl, arena.copy(std::span<const TemplateArg>(args))), *scope);
  InstantiationGuard guard(*this, tmpl.body_token, scope, /*is_immediate=*/false);
  is_signature = true;
  const Token *const head = t;
  while (!at(Tok::LBrace) && !at(Tok::Eof))
    t = at(Tok::LParen) ? afterBracket(t) : t + 1;
  const Token *const close = afterBracket(t) - 1;
  next();
  bool has_constructor = false;
  while (t < close && !failed()) {
    const Token *const start = t;
    std::vector<TemplateParam> params(tmpl.params.begin(), tmpl.params.end());
    NamesGuard names_guard(*this);
    if (at(Tok::Template) && peek().is(Tok::Less)) {
      next(), next();
      names = createScope(scope), names_depth = depth();
      Trial trial(*this);
      parseTemplateParams(0, params);
      if (!failed() && accept(Tok::Requires))
        skipConstraint();
      if (!failed() && at(Tok::Using)) {
        // An alias that the parameters of constructors may use.
        t = start, names = scope;
        parseTemplate(nullptr);
        if (trial.succeed())
          continue;
      }
      if (!trial.succeed()) {
        if (is_fatal)
          return;
        t = start;
        skipMember();
        continue;
      }
    }
    bool is_explicit = false, has_params = false;
    for (; at(Tok::Explicit) || at(Tok::Constexpr) || at(Tok::Inline) || at(Tok::Consteval) || atAttribute();
         is_explicit |= t[-1].is(Tok::Explicit))
      t = at(Tok::LBracket) ? afterBracket(t) : peek().is(Tok::LParen) ? afterBracket(t + 1) : t + 1;
    if ((at(Tok::Public) || at(Tok::Private) || at(Tok::Protected)) && peek().is(Tok::Colon)) {
      next(), next();
      continue;
    }
    if (at(Tok::Identifier) && t->ident == tmpl.name && peek().is(Tok::LParen)) {
      parseConstructorGuide(tmpl, params);
      if (!failed())
        tmpl.guides->function->is_explicit = is_explicit;
      has_constructor = has_params = true;
    } else if (at(Tok::Typedef) || (at(Tok::Using) && peek(2).is(Tok::Equal)))
      declareForGuides(*scope);
    if (!failed())
      skipMember(has_params);
  }
  if (!has_constructor && !failed() && options.lang.standard >= LangOptions::CXX20) {
    t = head;
    addAggregateGuide(tmpl);
  }
}

// The constructor of the primary template when the arguments choose a specialization with others, or the values of
// an aggregate, for the comparison with other guides.
Function *Parser::instantiateGuide(Template &tmpl, Template &guide, std::span<const TemplateArg> args, const Record &r,
                                   std::span<const NodeId> values) {
  Declarator d;
  d.name = guide.name, d.loc = guide.loc;
  std::vector<QualType> param_types;
  bool is_variadic = false;
  if (guide.is_aggregate_guide) {
    if (!r.is_aggregate)
      return nullptr;
    std::vector<GuideParam> params;
    // Those of a designated list are all named.
    auto has_param = [&](const Identifier *name) {
      return std::any_of(guide.function->params.begin(), guide.function->params.end(),
                         [&](const Variable *p) { return p->name == name; });
    };
    for (const BaseClass &b : r.bases)
      if (has_param(nullptr))
        params.push_back({b.record->type, nullptr});
    for (const Field *f : r.fields)
      if ((f->name || !f->is_bit_field) && has_param(f->name))
        params.push_back({f->type->isArray() ? types.referenceTo(f->type, true) : f->type, f->name});
    elideBraces(params, values);
    for (auto [type, name] : params) {
      param_types.push_back(type);
      d.params.push_back(create<Variable>(DeclKind::Variable, guide.loc, nullptr, type));
      d.params.back()->is_parameter = d.params.back()->is_local = true;
    }
  } else {
    if (guide.params.size() != tmpl.params.size())
      return nullptr;
    Trial trial(*this);
    DeclScope *scope = bindArguments(tmpl.outer, tmpl.params, args);
    declareInjected(tmpl, r.type, *scope);
    declareTypesOf(tmpl, guide.first_token, *scope);
    {
      InstantiationGuard guard(*this, guide.first_token + 1, scope, /*is_immediate=*/true);
      ScopeGuard scope_guard(*this);
      is_variadic = parseParameterList(d.params, param_types, d.packs);
    }
    if (!trial.succeed())
      return nullptr;
  }
  d.type = types.function(types.voidType(), param_types, true, is_variadic);
  Function *f = create<Function>(DeclKind::Function, d.loc, d.name, d.type);
  f->scope = tmpl.scope;
  mergeParameters(*f, d, true);
  if (guide.is_aggregate_guide)
    f->num_required = 0;
  f->is_explicit = guide.function->is_explicit;
  f->function_kind = FunctionKind::Constructor, f->parent = const_cast<Record *>(&r);
  return f;
}

// The class that a guide gives for the arguments; adds the function that would be called.
QualType Parser::classOfGuide(Template &tmpl, Template &guide, std::span<const NodeId> args, const AliasPattern &alias,
                              std::vector<Candidate> &candidates, bool with_explicit) {
  Function *f = nullptr;
  QualType instance;
  if (!guide.is_implicit_guide) {
    f = deduceGuide(guide, args, alias);
  } else {
    std::vector<TemplateArg> all;
    if (!deduceClassArgs(tmpl, guide, args, alias, all) || failed())
      return {};
    // T && of the class takes no lvalue; the class may be an error with that T.
    const std::span<const QualType> params = guide.function->type.raw()->params;
    for (size_t i = 0; i != std::min(params.size(), args.size()); ++i)
      if (params[i]->kind == TypeKind::RValueReference && params[i].element()->kind == TypeKind::TemplateParam &&
          params[i].element()->count < tmpl.params.size() && node(args[i]).isLValue() && !node(args[i]).isXValue() &&
          !typeOf(args[i])->isFunction() && !typeOf(args[i])->isArray())
        return {};
    // The class would be read for its constructor. With an array it is probably none, and another guide is better.
    if (std::any_of(all.begin(), all.end(),
                    [](const TemplateArg &a) { return a.kind == TemplateArg::Type && a.type->isArray(); }) &&
        std::any_of(candidates.begin(), candidates.end(), [](const Candidate &c) { return !c.function->parent; }))
      return {};
    QualType type;
    {
      Trial trial(*this);
      type = typeOfTemplateId(tmpl, all, guide.loc);
      if (!trial.succeed())
        return {};
    }
    if (!type->isRecord() || !completeRecord(*type->record))
      return {};
    // The same constructor of that class.
    for (Decl *d = find(type->record->members, specialName("{ctor}")); d && !f; d = d->next)
      if (d->kind == DeclKind::Function && static_cast<Function *>(d)->declarator_token == guide.first_token)
        f = static_cast<Function *>(d);
      else if (d->kind == DeclKind::Template &&
               static_cast<Template *>(d)->function->declarator_token == guide.first_token)
        f = deduceCall(static_cast<Template &>(*d), {}, NodeId::None, args);
    if (!f)
      f = instantiateGuide(tmpl, guide, type->record->instance->args, *type->record, args);
    instance = type;
  }
  if (!f || failed() || (f->is_explicit && !with_explicit) || !satisfiesConstraints(*f))
    return {};
  if (!guide.is_implicit_guide)
    instance = f->type.element();
  Candidate c;
  if (!isInstanceOf(alias, instance) || !makeCandidate(*f, NodeId::None, args, c))
    return {};
  if (!guide.params.empty())
    c.guide = &guide;
  candidates.push_back(std::move(c));
  return instance;
}

QualType Parser::deduceClass(Template &tmpl, std::span<const NodeId> args, bool is_list, InitKind kind, SourceLoc loc) {
  Template *target = tmpl.target ? tmpl.target : &tmpl;
  AliasPattern alias;
  if (target->template_kind != Template::Class) {
    alias = patternOfAlias(*target);
    if (!failed() && !alias.type)
      unsupported(loc, "deduction of the arguments of this alias template");
    if (failed())
      return types.intType();
    target = alias.classTemplate();
  }
  if (target->scope->pending)
    readPending(*target->scope, &identifiers.get("{guide} " + std::string(target->name->name)));
  addConstructorGuides(*target);
  if (failed())
    return types.intType();
  const bool with_explicit = kind == InitKind::Direct || is_list;
  std::vector<NodeId> items(args.begin(), args.end());
  if (is_list)
    items = listOf(args[0]);
  std::vector<Identifier *> designated;
  for (NodeId &e : items)
    if (node(e).is(NodeKind::Designator))
      designated.push_back(node(e).name), e = node(e).a;
  // A copy keeps the type, unless a guide of the program is for the class itself.
  if (items.size() == 1 && designated.empty() && typeOf(items[0])->isRecord()) {
    const Record &r = *typeOf(items[0])->record;
    if (r.instance && r.instance->from == target && isInstanceOf(alias, r.type)) {
      for (Template *g = target->guides; g && !failed(); g = static_cast<Template *>(g->next)) {
        const std::span<const QualType> params = g->function->type.raw()->params;
        const QualType p = params.empty() ? QualType() : params[0]->isReference() ? params[0].element() : params[0];
        std::vector<Candidate> found;
        if (!g->is_implicit_guide && p && p->kind == TypeKind::TemplateId && p->decl == target)
          if (const QualType type = classOfGuide(*target, *g, items, alias, found, with_explicit))
            return type;
      }
      return r.type;
    }
  }
  if (is_list && !items.empty() && target == templateOfStd("initializer_list")) {
    // The guide for copies takes the list itself.
    auto decayed = [&](NodeId e) { return typeOf(rvalue(e)).unqualified(); };
    const QualType element = decayed(items[0]);
    if (std::all_of(items.begin(), items.end(), [&](NodeId e) { return decayed(e)->canonical == element->canonical; }))
      return failed() ? types.intType() : initializerListOf(element, loc);
  }
  auto choose = [&](std::span<const NodeId> values, bool only_lists) -> QualType {
    std::vector<Candidate> candidates;
    std::vector<QualType> results;
    // First those of the program.
    std::vector<Template *> guides;
    for (Template *g = target->guides; g; g = static_cast<Template *>(g->next))
      guides.push_back(g);
    std::stable_partition(guides.begin(), guides.end(), [](const Template *g) { return !g->is_implicit_guide; });
    for (Template *g : guides) {
      if (failed())
        break;
      if (only_lists) {
        const std::span<const QualType> params = g->function->type->params;
        if (params.empty() || g->function->num_required > 1)
          continue;
        const QualType p = params[0]->isReference() ? params[0].element() : params[0];
        if (!isDependentInitializerList(p) && !initializerListElement(p))
          continue;
      }
      if (g->is_aggregate_guide && !designated.empty() && !(g = designatedGuide(*g, designated)))
        continue;
      // A pack of base classes that has no initializers is no parameter.
      if (const size_t n = g->function->params.size();
          g->is_aggregate_guide && n > 1 && values.size() < n &&
          g->function->type.raw()->params[n - 1]->kind == TypeKind::PackExpansion)
        g = shortenedGuide(*g);
      if (g->is_aggregate_guide && is_list && designated.empty())
        if (Template *elided = elidedGuide(*g, values))
          g = elided;
      if (QualType type = classOfGuide(*target, *g, values, alias, candidates, with_explicit))
        results.push_back(type);
    }
    if (failed() || candidates.empty())
      return {};
    size_t best = 0;
    auto is_guide = [&](size_t i) { return !candidates[i].function->parent; };
    auto is_better = [&](size_t a, size_t b) {
      const int c = compareCandidates(candidates[a], candidates[b]);
      return c > 0 || (!c && is_guide(a) && !is_guide(b));
    };
    for (size_t i = 1; i != candidates.size(); ++i)
      if (is_better(i, best))
        best = i;
    for (size_t i = 0; i != candidates.size(); ++i)
      if (i != best && !is_better(best, i) && results[i]->canonical != results[best]->canonical) {
        fail(loc, "ambiguous deduction for template arguments of '" + std::string(tmpl.name->name) + "'");
        return {};
      }
    if (kind != InitKind::Direct && candidates[best].function->is_explicit) {
      fail(loc, "class template argument deduction for '" + std::string(tmpl.name->name) + "' selected an explicit " +
                    (is_guide(best) ? "deduction guide" : "constructor") + " for copy-list-initialization");
      return {};
    }
    return results[best];
  };
  QualType result;
  if (is_list && !items.empty() && designated.empty())
    result = choose(args.first(1), /*only_lists=*/true);
  if (!result && !failed())
    result = choose(items, false);
  if (!result && !failed() && items.empty()) {
    // All parameters may have default arguments.
    Trial trial(*this);
    result = typeOfTemplateId(alias.alias ? *alias.alias : *target, {}, loc);
    if (!trial.succeed())
      result = {};
  }
  if (!result && !failed() && items.size() == 1 && designated.empty() && typeOf(items[0])->isRecord()) {
    // A copy of a base.
    bool is_ambiguous = false;
    auto visit = [&](auto &self, const Record &r) -> void {
      for (const BaseClass &b : r.bases)
        if (const Record &base = *b.record;
            base.instance && base.instance->from == target && isInstanceOf(alias, base.type))
          is_ambiguous |= result && result != base.type, result = base.type;
        else
          self(self, base);
    };
    visit(visit, *typeOf(items[0])->record);
    if (is_ambiguous)
      result = {};
  }
  if (!result) {
    if (!failed())
      fail(loc, "no viable constructor or deduction guide for deduction of template arguments of '" +
                    std::string(tmpl.name->name) + "'");
    return types.intType();
  }
  return result;
}
