//===- Lambda.cpp - Lambda expressions ------------------------------------===//
#include "Parse/Templates.h"

using namespace lamvil;
using namespace lamvil::hir;

// Whether "[" begins a lambda and not a designator or an attribute.
bool Parser::isLambdaAt(const Token *open) const {
  if (open[1].is(Tok::LBracket))
    return false;
  const Token *after = afterBracket(open);
  return after->is(Tok::LParen) || after->is(Tok::LBrace) || after->is(Tok::Less) || after->is(Tok::Arrow) ||
         after->is(Tok::Mutable) || after->is(Tok::Constexpr) || after->is(Tok::Noexcept) || after->is(Tok::Static) ||
         after->is(Tok::Attribute) || after->is(Tok::LBracket);
}

// What is between the brackets.
void Parser::parseCaptures(Lambda &l) {
  l.open = t;
  next();
  bool is_first = true;
  while (!failed() && !at(Tok::RBracket)) {
    if (!is_first)
      expect(Tok::Comma);
    const SourceLoc loc = t->loc;
    if (std::exchange(is_first, false)) {
      if (at(Tok::Equal)) {
        next();
        l.captures_by_copy = true;
        continue;
      }
      if (at(Tok::Amp) && (peek().is(Tok::Comma) || peek().is(Tok::RBracket))) {
        next();
        l.captures_by_reference = true;
        continue;
      }
    }
    Lambda *const outer = std::exchange(lambda, &l);
    auto add_one = [&](const Variable *v, QualType type, NodeId value) {
      addCapture(v, type, loc);
      l.inits.back() = value;
      lambda = outer;
    };
    if (at(Tok::This) || (at(Tok::Star) && peek().is(Tok::This))) {
      const bool is_copy = accept(Tok::Star);
      next();
      lambda = outer;
      const QualType type = thisTypeIn(*this);
      if (!type)
        return fail(loc, "'this' cannot be captured in this context");
      lambda = &l;
      add_one(nullptr, is_copy ? type.element() : type, NodeId::None);
      continue;
    }
    lambda = outer;
    const bool is_reference = accept(Tok::Amp);
    const bool is_pack_init = accept(Tok::Ellipsis);
    if (!at(Tok::Identifier))
      return fail(t->loc, "expected variable name or 'this' in lambda capture list");
    Identifier *name = t->ident;
    const Token *name_token = t;
    next();
    if (at(Tok::Equal) || at(Tok::LParen) || at(Tok::LBrace)) {
      // A variable of its own.
      auto declare_one = [&] {
        QualType type = types.get(TypeKind::Auto);
        if (is_reference)
          type = types.referenceTo(type, false);
        Variable *v = createLocal(type, name, loc);
        v->function = function;
        v->is_pack_element = is_pack_init;
        const unsigned outer_temporaries = std::exchange(num_temporaries, 0);
        NodeId value = parseInitializerOf(type, loc, false);
        num_temporaries += outer_temporaries;
        if (failed())
          return;
        v->type = type;
        lambda = &l;
        add_one(v, type, value);
        l.own_variables.push_back(v);
      };
      if (!is_pack_init) {
        declare_one();
        continue;
      }
      const Token *const start = t, *const end = endOfElement(t, afterBracket(l.open) - 1);
      const size_t size = packSize(start, end), first = l.own_variables.size();
      for (size_t i = 0; i != size && !failed(); ++i) {
        const PackIndexGuard guard(*this, i);
        t = start;
        declare_one();
      }
      if (failed())
        return;
      t = end;
      auto *pack = create<PackDecl>(DeclKind::Pack, loc, name, {});
      const std::vector<Decl *> elements(l.own_variables.begin() + first, l.own_variables.end());
      pack->elements = arena.copy(std::span<Decl *const>(elements));
      pack->is_variable = true;
      l.own_packs.push_back(pack);
      continue;
    }
    if (is_pack_init)
      return fail(t->loc, "expected an initializer of the captured pack '" + std::string(name->name) + "'");
    auto capture = [&](const Decl *d) {
      if (failed())
        return;
      if (!d || d->kind != DeclKind::Variable)
        return fail(loc, "'" + std::string(name->name) + "' in capture list does not name a variable");
      const auto &v = static_cast<const Variable &>(*d);
      if (!v.is_local && !v.is_parameter && v.alias == NodeId::None)
        return fail(loc, "'" + std::string(name->name) +
                             "' cannot be captured because it does not have automatic storage duration");
      for (const Capture &c : l.captures)
        if (c.variable == &v)
          return fail(loc, "'" + std::string(name->name) + "' can appear only once in a capture list");
      QualType type = is_reference ? typeInContext(v, *this) : v.type->isReference() ? v.type.element() : v.type;
      if (is_reference || type->isFunction())
        type = types.referenceTo(type, false);
      lambda = &l;
      add_one(&v, type, NodeId::None);
    };
    if (at(Tok::Ellipsis)) {
      if (!forEachExpansion(name_token, [&] {
            const Decl *d = lookup(name);
            next();
            capture(d);
          }))
        return fail(loc, "pack expansion does not contain any unexpanded parameter packs");
      continue;
    }
    capture(lookup(name));
  }
  expect(Tok::RBracket);
}

// The object that each capture has at first, in the context of the expression.
NodeId Parser::captureValue(const Capture &c, SourceLoc loc) {
  const QualType type = c.field->type;
  if (c.is_this) {
    if (type->isPointer())
      return thisPointer(loc);
    return copyOfPart(type, thisObject(loc), false, loc);
  }
  NodeId e = nameVariable(*c.variable, loc);
  // An enclosing lambda captures it too.
  if (!named_constants.empty() && named_constants.back() == e)
    captureConstant(e);
  if (failed())
    return e;
  if (type->isReference())
    return cast(typeOf(e)->isFunction() ? rvalue(e) : addressOfObject(e, loc), type);
  return copyOfPart(type, e, false, loc);
}

// For an instance of the operator, when the lambda itself has been read.
Parser::Lambda Parser::lambdaOf(Record &r) {
  return {.record = &r,
          .outer = this,
          .captures = {r.captures.begin(), r.captures.end()},
          .inits = {},
          .own_variables = {},
          .own_packs = {}};
}

// The declarator sees what captures with an initializer declare.
void Parser::enterOwnVariables(const Lambda &l) {
  names = createScope(names);
  names->depth = depth();
  for (Decl *d : ownNames(l))
    declareAgain(d, *names);
}

std::vector<Decl *> Parser::ownNames(const Lambda &l) {
  std::vector<Decl *> result(l.own_packs.begin(), l.own_packs.end());
  std::ranges::copy_if(l.own_variables, std::back_inserter(result), [](Variable *v) { return !v->is_pack_element; });
  return result;
}

// Makes the name of a local declaration known in a scope too.
void Parser::declareAgain(Decl *d, DeclScope &s) {
  if (d->kind == DeclKind::Pack) {
    auto *copy = arena.create<PackDecl>(static_cast<const PackDecl &>(*d));
    copy->next = nullptr;
    return declare(copy, s);
  }
  auto *u = create<UsingDecl>(DeclKind::Using, d->loc, d->name, {});
  u->target = d;
  declare(u, s);
}

void Parser::setLambdaNumber(Record &r, const std::string &signature) {
  const Function *f = r.function;
  r.is_private_lambda |= f ? !f->is_inline && !f->is_linkonce && !f->instance : !r.context;
  r.local_number = r.is_private_lambda ? num_unnamed++ : local_numbers[{f ? f : r.context, specialName(signature)}]++;
}

NodeId Parser::parseLambda() {
  const SourceLoc loc = t->loc;
  if ((is_template_arg || is_unevaluated) && options.lang.standard < LangOptions::CXX20 && !default_loc &&
      !complain(loc, is_template_arg ? "a lambda expression cannot appear in this context"
                                     : "lambda expression in an unevaluated operand"))
    return errorNode(loc);
  Record *r = createRecord(nullptr, false, loc, names);
  r->is_lambda = true;
  r->is_class_keyword = true;
  r->is_being_defined = true;
  if (!r->is_local) {
    r->linkage = Linkage::Internal;
    if (const auto *v = static_cast<const Variable *>(initialized_variable); v && v->is_linkonce)
      r->context = v, r->linkage = v->linkage;
  }
  // The program reads these again for each use.
  if (default_loc)
    r->linkage = Linkage::Internal, r->is_private_lambda = true;
  for (const DeclScope *s = default_loc ? names : nullptr; s && !r->is_lambda_of_class; s = s->parent)
    r->is_lambda_of_class = s->kind == DeclScope::Class && hasExternalName(*s->owner);
  r->function = function;
  Lambda l{.record = r, .outer = this, .captures = {}, .inits = {}, .own_variables = {}, .own_packs = {}};
  const BracketGuard bracket_guard(*this);
  parseCaptures(l);
  if (failed())
    return errorNode(loc);

  if (isGenericLambda())
    return parseGenericLambda(l, loc);
  Declarator d;
  DeclSpec spec;
  {
    NamesGuard guard(*this);
    if (!l.own_variables.empty())
      enterOwnVariables(l);
    parseLambdaDeclarator(l, spec, d);
  }
  if (failed())
    return errorNode(loc);
  const size_t first_function = functions_with_defaults.size();
  Function *f = createFunction(spec, d, r->members);
  f->is_inline = f->has_inline_keyword = f->is_defined = true;
  f->is_linkonce = f->linkage == Linkage::External;
  f->is_constexpr = true;
  f->is_consteval = spec.is_consteval;
  mergeAttributes(*f, d.attrs);
  f->body_token = indexOf(t);
  f->body_scope = names;
  f->body_loc = t->loc;
  mergeParameters(*f, d, true);
  access = Access::Public;
  declare(f, r->members);
  f->access = Access::Public;
  r->call_operator = f;
  const std::string signature =
      "{lambda}" + print(types.function(types.voidType(), f->type->params, true, f->type->is_variadic));
  setLambdaNumber(*r, signature);

  const Token *end = afterBracket(t);
  f->is_body_parsed = f->is_body_pending = true;
  {
    ContextGuard guard(*this, t, names, /*is_nested=*/true);
    l.outer = &guard.context();
    lambda = &l;
    function = f;
    ScopeGuard scope_guard(*this);
    createThis(*f);
    for (Decl *d : ownNames(l))
      bind(d);
    enterScope();
    for (Variable *p : f->params)
      p->function = f;
    bindParameters(*f);
    if (!failed())
      parseFunctionStatements(*f);
    if (!failed())
      f->body = function_body.release();
    leaveScope();
  }
  f->is_body_pending = false;
  if (failed())
    return errorNode(loc);
  checkUnreadInitializers(first_function, fields_with_values.size(), true);
  if (failed())
    return errorNode(loc);
  t = end;
  client.check(*f, *f->body);
  return finishLambda(l, loc);
}

// From the parameters up to the body.
void Parser::parseLambdaDeclarator(const Lambda &l, DeclSpec &spec, Declarator &d) {
  d.name = specialName("operator()");
  d.loc = t->loc;
  d.token = indexOf(t);
  d.id = std::make_unique<QualifiedName>();
  d.id->function_kind = FunctionKind::Operator;
  d.id->op = Tok::LParen;
  bool is_variadic = false, is_mutable = false, is_noexcept = false;
  std::vector<QualType> param_types;
  const ScopeGuard guard(*this);
  if (atAttribute())
    parseAttributes(d.attrs);
  if (at(Tok::LParen)) {
    const bool outer_free = std::exchange(is_free_function, false);
    is_variadic = parseParameterList(d.params, param_types, d.packs);
    is_free_function = outer_free;
  }
  parseAttributes(d.attrs);
  for (; !failed(); next()) {
    if (at(Tok::Mutable))
      is_mutable = true;
    else if (at(Tok::Constexpr))
      spec.is_constexpr = true;
    else if (at(Tok::Consteval))
      spec.is_consteval = true;
    else if (at(Tok::Static))
      spec.storage = Storage::Static;
    else
      break;
  }
  const bool is_const = !is_mutable && spec.storage != Storage::Static && (d.params.empty() || !d.params[0]->is_object);
  if (at(Tok::Noexcept))
    parseNoexceptSpecifier(d, is_noexcept);
  // Of a lambda that is no template it is only known here what the names are.
  if (d.noexcept_token && !is_signature && !failed()) {
    const Token *const after = std::exchange(t, &tokens[std::exchange(d.noexcept_token, 0)]);
    const Lambda *const outer = std::exchange(const_lambda, is_const ? &l : nullptr);
    const UnevaluatedGuard guard(*this);
    is_noexcept = parseNoexceptCondition();
    const_lambda = outer;
    t = after;
  }
  parseAttributes(d.attrs);
  QualType result = types.get(TypeKind::Auto);
  if (!failed() && accept(Tok::Arrow)) {
    const Lambda *const outer = std::exchange(const_lambda, is_const ? &l : nullptr);
    result = parseTypeName(/*place=*/"");
    const_lambda = outer;
  }
  if (!failed() && accept(Tok::Requires)) {
    d.requires_token = indexOf(t);
    const Token *const start = t;
    if (!is_signature) {
      const Lambda *const outer = std::exchange(const_lambda, is_const ? &l : nullptr);
      const UnevaluatedGuard guard(*this);
      if (evaluateConstraint(/*is_clause=*/true))
        d.requires_token = 0;
      const_lambda = outer;
    }
    t = start;
    skipConstraint();
  }
  if (!failed() && !at(Tok::LBrace))
    fail(t->loc, "expected body of lambda expression");
  if (failed())
    return;
  d.type = types.method(types.function(result, param_types, true, is_variadic),
                        is_const ? unsigned(QualType::Const) : 0u, 0, is_noexcept);
}

//===----------------------------------------------------------------------===//
// Generic lambdas
//===----------------------------------------------------------------------===//

// Behind the captures: whether there are parameters of a template, or one of a type with "auto".
bool Parser::isGenericLambda() const {
  if (at(Tok::Less))
    return true;
  if (!at(Tok::LParen))
    return false;
  for (const Token *p = t + 1; !p->is(Tok::RParen) && !p->is(Tok::Eof);
       p = p->is(Tok::LParen) || p->is(Tok::LBracket) || p->is(Tok::LBrace) ? afterBracket(p) : p + 1)
    if (p->is(Tok::Auto))
      return true;
  return false;
}

// The scope that an instance sees instead of the blocks around the lambda: what its tokens name there.
DeclScope *Parser::localNames(const Lambda &l, const Token *p, const Token *end, std::vector<const Decl *> &named) {
  DeclScope *s = createScope(names);
  std::vector<DeclScope::Nominated> nominated;
  for (const auto &directive : block_directives)
    nominated.push_back({directive.first});
  s->nominated = arena.copy(std::span<const DeclScope::Nominated>(nominated));
  for (Decl *d : ownNames(l))
    declareAgain(d, *s);
  // What the lambda declares itself, up to the end of the block.
  std::vector<std::pair<const Identifier *, const Token *>> own;
  std::vector<const Token *> blocks{end};
  const Token *unevaluated_end = p;
  std::vector<const Identifier *> unevaluated;
  auto declares = [&](const Token *name) {
    if (!name[1].is(Tok::Equal) && !name[1].is(Tok::Semi) && !name[1].is(Tok::Comma) && !name[1].is(Tok::RParen) &&
        !name[1].is(Tok::Colon) && !name[1].is(Tok::LBrace))
      return false;
    const Token *q = name - 1;
    while (q->is(Tok::Star) || q->is(Tok::Amp) || q->is(Tok::AmpAmp) || q->is(Tok::Const) || q->is(Tok::Ellipsis))
      --q;
    // Behind "::" is no name that is declared here, and no type begins there.
    return !q->is(Tok::ColonColon) && (q->is(Tok::Identifier) ? isTypeName(*q) : q->is(Tok::Auto) || isTypeStart(*q));
  };
  for (; p != end; ++p) {
    while (p >= blocks.back())
      blocks.pop_back();
    if (p->is(Tok::LBrace)) {
      blocks.push_back(afterBracket(p));
    } else if (p->is(Tok::LParen)) {
      // Parameters and what a for statement declares are known in the block or statement behind.
      const Token *last = afterBracket(p);
      while (last < blocks.back() && !last->is(Tok::LBrace) && !last->is(Tok::Semi) && !last->is(Tok::RBrace))
        last = last->is(Tok::LParen) ? afterBracket(last) : last + 1;
      blocks.push_back(last->is(Tok::LBrace) ? afterBracket(last) : last);
    } else if ((p->is(Tok::Decltype) || p->is(Tok::Sizeof) || p->is(Tok::Noexcept)) && p[1].is(Tok::LParen)) {
      unevaluated_end = std::max(unevaluated_end, afterBracket(p + 1));
    }
    const bool is_evaluated = p >= unevaluated_end;
    if (p->is(Tok::Identifier) && declares(p))
      own.push_back({p->ident, blocks.back()});
    if (p->is(Tok::Identifier) &&
        std::any_of(own.begin(), own.end(), [&](const auto &o) { return o.first == p->ident && p < o.second; }))
      continue;
    // An operator may be that of the class.
    if ((p->is(Tok::This) && is_evaluated) ||
        (p->is(Tok::Operator) && !p[-1].is(Tok::Dot) && !p[-1].is(Tok::Arrow) && !p[-1].is(Tok::ColonColon)))
      named.push_back(nullptr);
    // A::f may be a member of the object.
    if (is_evaluated && p->is(Tok::Identifier) && p[-1].is(Tok::ColonColon) && function && function->parent)
      if (Decl *d = lookupMember(*function->parent, p->ident); d && !isTypeLikeDecl(d))
        named.push_back(d);
    if (!p->is(Tok::Identifier) || p[-1].is(Tok::Dot) || p[-1].is(Tok::ColonColon) ||
        (find(*s, p->ident) && !(is_evaluated && std::erase(unevaluated, p->ident))))
      continue;
    const bool outer = std::exchange(is_probing_names, true);
    Decl *d = findUnqualified(p->ident);
    is_probing_names = outer;
    // Behind "->" only the type of a result is one of these.
    if (!d || (p[-1].is(Tok::Arrow) && !isTypeLikeDecl(d) && targetOf(d)->kind != DeclKind::Template))
      continue;
    if (d == static_cast<Decl *>(p->ident->decl) && !find(*s, p->ident))
      declareAgain(d, *s);
    is_evaluated ? named.push_back(d) : unevaluated.push_back(p->ident);
  }
  return s;
}

// What an instance may need of the objects around the lambda has to be captured before there is one.
void Parser::captureNamed(Lambda &l, std::span<const Decl *const> named, SourceLoc loc) {
  if (!l.captures_by_copy && !l.captures_by_reference)
    return;
  ContextGuard guard(*this, t, names, /*is_nested=*/true);
  l.outer = &guard.context();
  lambda = &l;
  function = l.record->call_operator;
  createThis(*function);
  auto capture = [&](const Decl *d) {
    if (d->kind != DeclKind::Variable)
      return;
    const auto &v = static_cast<const Variable &>(*d);
    // One that the lambda initializes is another one in its body.
    if ((v.is_local || v.is_parameter || v.alias != NodeId::None) && !containsAuto(v.type))
      nameVariable(v, loc);
  };
  for (const Decl *d : named) {
    d = targetOf(const_cast<Decl *>(d));
    if (d && d->kind == DeclKind::Pack && static_cast<const PackDecl *>(d)->is_variable)
      for (const Decl *e : static_cast<const PackDecl *>(d)->elements)
        capture(e);
    else if (d && !(d->scope && d->scope->kind == DeclScope::Class))
      capture(d);
    // this, or a member without an object.
    bool is_member = !d;
    for (; d && d->scope && d->scope->kind == DeclScope::Class && !is_member; d = d->next) {
      const auto *f = d->kind == DeclKind::Function   ? static_cast<const Function *>(d)
                      : d->kind == DeclKind::Template ? static_cast<const Template *>(d)->function
                                                      : nullptr;
      is_member = d->kind == DeclKind::Field || (f && !f->is_static_member);
    }
    if (is_member && !failed() && thisTypeIn(*l.outer))
      captureThis(loc);
  }
  // An instance may use the address of a constant.
  if (!failed())
    captureConstants();
}

// The operator is a member template of the class.
NodeId Parser::parseGenericLambda(Lambda &l, SourceLoc loc) {
  Record &r = *l.record;
  const Token *const start = t;
  std::vector<TemplateParam> params;
  ParamLists lists{.loc = loc, .outer = names};
  Declarator d;
  DeclSpec spec;
  const bool outer_signature = std::exchange(is_signature, true);
  auto *const outer_invented = std::exchange(invented, &params);
  {
    NamesGuard guard(*this);
    enterOwnVariables(l);
    if (accept(Tok::Less)) {
      parseTemplateParams(0, params);
      if (accept(Tok::Requires)) {
        lists.requires_token = indexOf(t);
        skipConstraint();
      }
    }
    lists.first_token = indexOf(t);
    if (!failed())
      parseLambdaDeclarator(l, spec, d);
  }
  is_signature = outer_signature, invented = outer_invented;
  if (failed())
    return errorNode(loc);

  const Token *const end = afterBracket(t);
  Template *tmpl = createTemplate(Template::Function, d.name, loc, lists, &r.members);
  tmpl->first_token = lists.first_token;
  tmpl->body_token = indexOf(t);
  tmpl->is_lambda = true;
  tmpl->params = copyParams(params);
  for (const TemplateParam &p : tmpl->params)
    tmpl->has_constraint |= p.has_constraint;
  Function *f = tmpl->function = createFunction(spec, d, r.members);
  f->is_inline = f->has_inline_keyword = f->is_defined = f->is_constexpr = true;
  f->is_consteval = spec.is_consteval;
  mergeAttributes(*f, d.attrs);
  access = Access::Public;
  declare(tmpl, r.members);
  tmpl->access = f->access = Access::Public;
  r.call_operator = f, r.call_template = tmpl;
  setLambdaNumber(r, "{lambda}" + std::string(mangleType(f->type)));

  std::vector<const Decl *> named;
  tmpl->outer = localNames(l, start, end, named);
  captureNamed(l, named, loc);
  if (failed())
    return errorNode(loc);
  // Constants and bindings that an instance uses are nodes of this body.
  if (function)
    function->keeps_body = true;
  t = end;
  return finishLambda(l, loc);
}

// Completes the class of the lambda; the result is its object.
NodeId Parser::finishLambda(Lambda &l, SourceLoc loc) {
  Record &r = *l.record;
  r.captures = arena.copy(std::span<const Capture>(l.captures));
  std::vector<NodeId> values;
  for (size_t i = 0; i != l.captures.size() && !failed(); ++i)
    values.push_back(l.inits[i] != NodeId::None ? l.inits[i] : captureValue(l.captures[i], loc));
  if (failed())
    return errorNode(loc);
  std::vector<Field *> fields;
  for (const Capture &c : l.captures)
    fields.push_back(c.field);
  r.has_capture = l.captures_by_copy || l.captures_by_reference || !l.captures.empty();
  completeOwnRecord(r, fields, loc);
  if (failed())
    return errorNode(loc);
  std::vector<Init> entries;
  for (size_t i = 0; i != values.size(); ++i)
    if (values[i] != NodeId::None)
      entries.push_back({fields[i]->offset, values[i], nullptr});
  return initList(r.type, entries, loc);
}

// A lambda without captures converts to a pointer to a function: that calls the operator on an object that does not
// matter.
Function &Parser::createLambdaConversion(Function &op) {
  Record &r = *op.parent;
  const QualType type = types.method(
      types.function(op.type.element(), op.type.raw()->params, true, op.type->is_variadic), 0, 0, op.type.isNoexcept());
  auto create_one = [&](std::string_view name, QualType own, FunctionKind kind) {
    Function *f = create<Function>(DeclKind::Function, op.loc, specialName(name), own);
    f->function_kind = kind;
    f->parent = &r;
    f->linkage = r.linkage;
    f->is_linkonce = f->linkage == Linkage::External;
    f->is_inline = f->has_inline_keyword = f->is_defined = f->is_defaulted = f->is_implicit = f->is_constexpr = true;
    f->scope = &r.members;
    f->access = Access::Public;
    return f;
  };
  Function *invoke = create_one("__invoke", type, FunctionKind::Plain);
  invoke->is_static_member = true;
  std::vector<Variable *> params;
  for (const Variable *p : op.params) {
    Variable *v = createLocal(p->type, specialName("{argument}"), p->loc);
    v->is_parameter = true;
    params.push_back(v);
  }
  invoke->params = arena.copy(std::span<Variable *const>(params));
  invoke->num_required = params.size();
  const QualType pointer = types.pointerTo(type);
  Function *conversion =
      create_one("operator type", types.method(types.function(pointer, {}, true, false), QualType::Const, 0, true),
                 FunctionKind::Conversion);
  op.lambda_link = conversion, conversion->lambda_link = invoke, invoke->lambda_link = &op;
  return *conversion;
}

// The conversion of a generic lambda without captures to a pointer to a function, or null.
Function *Parser::genericLambdaConversion(const Record &r, QualType to) {
  if (!to->isPointer() || !to.element()->isFunction())
    return nullptr;
  const QualType type = to.element(), own = r.call_operator->type;
  Function *op = deduceFromType(
      *r.call_template, {},
      types.method(types.function(type.element(), type->params, true, type->is_variadic), own->method_quals, 0, false));
  if (!op || failed())
    return nullptr;
  return op->lambda_link ? op->lambda_link : &createLambdaConversion(*op);
}

// The bodies of those two functions.
void Parser::synthesizeLambdaFunction(Function &f, std::vector<NodeId> &statements) {
  if (f.function_kind == FunctionKind::Conversion)
    return statements.push_back(statement(NodeKind::Return, f.loc, addressOfFunction(*f.lambda_link, 0, f.loc)));
  Function &op = *f.lambda_link;
  std::vector<NodeId> args;
  for (Variable *p : f.params)
    args.push_back(forwardParameter(*p, f.loc));
  NodeId object = NodeId::None;
  if (!op.is_static_member)
    object = materialize(initList(f.parent->type, {}, f.loc), f.loc);
  NodeId value = buildCall(op, object, args, f.loc);
  if (!failed())
    statements.push_back(f.type.element()->isVoid() ? value : returnValue(value, f.loc));
}
