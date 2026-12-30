//===- CXXDeclarators.cpp - Names, parameters and enumerations of C++ -----===//
#include "Parse/Templates.h"

using namespace lamvil;
using namespace lamvil::hir;

//===----------------------------------------------------------------------===//
// Specifiers
//===----------------------------------------------------------------------===//

// Whether the name at the parser is that of the constructor of the class whose members are read.
bool Parser::isConstructorName() const {
  if (!at(Tok::Identifier) || is_in_prototype || isBlockScope())
    return false;
  const DeclScope *s = names;
  while (s && s->kind == DeclScope::Template)
    s = s->parent;
  if (!s || s->kind != DeclScope::Class || s->owner->name != t->ident)
    return false;
  // X(X &) and not X (&f)()
  return peek().is(Tok::LParen) && !peek(2).is(Tok::Star) && !peek(2).is(Tok::Amp);
}

// The type that the name at the parser stands for, or null.
QualType Parser::parseNamedType() { return parseTypeOfName(false); }

// The type of a qualified name that depends on parameters.
QualType Parser::parseImpliedTypename() {
  const Token *const start = t;
  const bool half = is_half_read;
  QualifiedName q;
  bool is_dependent = parseScope(q) && q.scope_type && !q.scope && !at(Tok::Operator) && !at(Tok::Tilde);
  // Constructors have the name of the class.
  if (is_dependent && at(Tok::Identifier) && peek().is(Tok::Less))
    is_dependent = false;
  if (is_dependent && at(Tok::Identifier)) {
    const Type &s = *q.scope_type.raw();
    is_dependent = t->ident != (s.kind == TypeKind::TemplateId      ? s.decl->name
                                : s.kind == TypeKind::DependentName ? s.name
                                                                    : nullptr);
  }
  t = start, is_half_read = half;
  return is_dependent && !failed() ? parseTypeOfName(true) : QualType();
}

// Whether the parser is in the parameters of a function that has no qualified name and is no member.
bool Parser::isFreeParameter() const {
  return is_in_prototype && is_free_function && outerDeclScope(names)->kind == DeclScope::Namespace;
}

// A qualified name as messages write it.
std::string Parser::spellingOfName(const Token *p, const Token *end) const {
  std::string name;
  for (; p != end; ++p)
    name += std::string(spellingOf(*p)) + (p->is(Tok::Comma) || p->is(Tok::Template) ? " " : "");
  return name;
}

//===----------------------------------------------------------------------===//
// Declarators
//===----------------------------------------------------------------------===//

// Whether "A::B<C>::*" begins at `p`.
bool Parser::isMemberPointerAt(const Token *p) {
  if (p->is(Tok::Decltype)) {
    p = afterBracket(p + 1);
    if (!p->is(Tok::ColonColon))
      return false;
  }
  if (p->is(Tok::ColonColon))
    ++p;
  if (p->is(Tok::Star))
    return true;
  while (p->is(Tok::Identifier)) {
    ++p;
    if (p->is(Tok::Less)) {
      p = afterTemplateArgs(p);
      if (!p)
        return false;
    }
    if (!p->is(Tok::ColonColon))
      return false;
    ++p;
    if (p->is(Tok::Star))
      return true;
    if (p->is(Tok::Template))
      ++p;
  }
  return false;
}

QualType Parser::parseMemberPointer(QualType base) {
  const SourceLoc loc = t->loc;
  QualifiedName q;
  if (!parseScope(q))
    return base;
  expect(Tok::Star);
  if (failed())
    return base;
  if (!q.scope_type || (!q.scope_type->isRecord() && !q.scope_type->is_dependent)) {
    fail(loc, "member pointer refers into a type that is no class");
    return base;
  }
  if (base->isReference() || base->isVoid()) {
    fail(loc, "invalid type of a pointer to member '" + print(base) + "'");
    return base;
  }
  return types.memberPointerTo(base, q.scope_type.unqualified());
}

// What is behind "(" is a declarator and not the parameters of a function without a name.
bool Parser::isNestedDeclarator(const Token &after, bool is_abstract_allowed) {
  switch (after.kind) {
  case Tok::Amp:
  case Tok::AmpAmp:
  case Tok::Operator:
  case Tok::Tilde:
    return true;
  case Tok::Identifier:
  case Tok::Decltype:
    return isMemberPointerAt(&after);
  case Tok::ColonColon:
    return isMemberPointerAt(&after) || (!is_abstract_allowed && after.is(Tok::ColonColon));
  case Tok::LParen:
    // ((x)) or a parameter of function type.
    return !is_abstract_allowed || isNestedDeclarator((&after)[1], true) || (&after)[1].is(Tok::Star);
  default:
    return false;
  }
}

// What follows the name of a declaration is read with the names of the class or namespace that it is in.
void Parser::enterDeclaredScope(DeclScope &scope) {
  // A friend that is no member sees those of the class that it is a friend of.
  if (names->kind == DeclScope::Class && scope.kind == DeclScope::Namespace)
    return;
  // A block has no such declaration: "A(B::c, 1)" is an expression.
  if (isBlockScope())
    return;
  names_depth = depth();
  if (names->kind == DeclScope::Class) {
    // One that is a member sees the names of both classes.
    DeclScope *both = createScope(names);
    both->kind = DeclScope::Class, both->owner = scope.owner;
    names = both;
    return;
  }
  if (names->kind != DeclScope::Template) {
    names = &scope;
    return;
  }
  // The parameters of the template hide them.
  DeclScope *s = names;
  while (s->parent->kind == DeclScope::Template)
    s = s->parent;
  if (s->parent->kind != DeclScope::Class)
    s->parent = &scope;
}

// Notes the name of a member of a class that depends on parameters, and fails: the types behind it need that class.
bool Parser::noteMember(QualType scope) {
  QualifiedName q;
  if (at(Tok::Operator)) {
    const Token &op = peek();
    if (isPunctuator(op.kind) || op.is(Tok::New) || op.is(Tok::Delete) || op.is(Tok::String)) {
      if (!parseOperatorName(q))
        return false;
    } else {
      q.name = specialName("operator type");
      while (!at(Tok::LParen) && !at(Tok::Eof))
        next();
    }
  } else if (accept(Tok::Tilde)) {
    q.name = specialName("~");
    next();
  } else if (at(Tok::Identifier)) {
    const Identifier *own = scope->kind == TypeKind::TemplateId      ? scope->decl->name
                            : scope->kind == TypeKind::DependentName ? scope->name
                                                                     : nullptr;
    q.name = t->ident == own && peek().is(Tok::LParen) ? specialName("{ctor}") : t->ident;
    next();
  } else {
    return false;
  }
  *member_name = {scope, q.name, t};
  if (!failed())
    fail(t->loc, "a member of a class template is declared");
  return true;
}

// The name that is declared. Returns the type in front of it, which a constructor has not.
QualType Parser::parseDeclaratorName(QualType base, Declarator &d) {
  d.loc = t->loc;
  d.token = indexOf(t);
  const Token &after = peek();
  if (at(Tok::Identifier) && !after.is(Tok::ColonColon) && !after.is(Tok::Less)) {
    if (isConstructorName()) {
      if (!d.has_no_type && !complain(d.loc, "constructor cannot have a return type"))
        return base;
      d.id = std::make_unique<QualifiedName>();
      d.id->function_kind = FunctionKind::Constructor;
      d.name = d.id->name = specialName("{ctor}");
      next();
      return types.voidType();
    }
    d.name = t->ident;
    next();
    parseAttributes(d.attrs);
    return base;
  }
  auto q = std::make_unique<QualifiedName>();
  if (at(Tok::Identifier) && after.is(Tok::Less) && !templateAmong(lookupUnqualified(t->ident))) {
    if (const Token *const behind = afterTemplateArgs(&after); behind && behind->is(Tok::ColonColon) && !failed())
      return fail(d.loc, "no template named '" + std::string(t->ident->name) + "'"), base;
    d.name = t->ident;
    next();
    return base;
  }
  if (!parseScope(*q))
    return base;
  if (q->scope) {
    enterDeclaredScope(*q->scope);
  } else if (q->scope_type) {
    if (member_name && !d.name && noteMember(q->scope_type))
      return base;
    fail(q->loc, "declaration in a scope that depends on parameters");
    return base;
  }
  d.loc = t->loc;
  if (!q->is_parsed) {
    if (at(Tok::Identifier)) {
      const Record *r =
          q->scope && q->scope->kind == DeclScope::Class ? static_cast<Record *>(q->scope->owner) : nullptr;
      if (r && r->name == t->ident && peek().is(Tok::LParen) && d.has_no_type) {
        q->function_kind = FunctionKind::Constructor;
        q->name = specialName("{ctor}");
        base = types.voidType();
      } else {
        q->name = t->ident;
      }
      next();
    } else if (at(Tok::Operator) || at(Tok::Tilde)) {
      q->is_declared = true;
      if (!parseName(*q))
        return base;
      if (q->function_kind == FunctionKind::Destructor)
        base = types.voidType();
      else if (q->function_kind == FunctionKind::Conversion)
        base = q->type;
    } else {
      fail(t->loc, "expected the name of a declaration");
      return base;
    }
  }
  const bool has_no_result = q->function_kind == FunctionKind::Constructor ||
                             q->function_kind == FunctionKind::Destructor ||
                             q->function_kind == FunctionKind::Conversion;
  if (has_no_result && !d.has_no_type && !failed())
    fail(d.loc, std::string(q->function_kind == FunctionKind::Constructor  ? "constructor"
                            : q->function_kind == FunctionKind::Destructor ? "destructor"
                                                                           : "conversion function") +
                    " cannot have a return type");
  d.name = q->name;
  // "int f" with a plain name is not special.
  d.id = std::move(q);
  parseAttributes(d.attrs);
  return base;
}

//===----------------------------------------------------------------------===//
// Parameters
//===----------------------------------------------------------------------===//

// One parameter, whose name is bound. Returns whether an ellipsis without a pack ends the list.
bool Parser::parseParameter(std::vector<Variable *> &params, std::vector<QualType> &param_types, bool is_pack_element) {
  const Token *const start = t;
  DeclSpec spec;
  spec.place = "a parameter type";
  parseSpecifiers(spec);
  if (failed())
    return false;
  if (spec.is_implicit_int) {
    fail(spec.loc, "expected the type of a parameter");
    return false;
  }
  Declarator p;
  p.loc = t->loc;
  parseDeclarator(spec.type, p, /*is_abstract_allowed=*/true);
  if (failed())
    return false;
  if (p.id) {
    fail(p.loc, p.id->is_qualified ? "parameter declarator cannot be qualified"
                                   : "'" + std::string(p.name->name) + "' cannot be the name of a parameter");
    return false;
  }
  if (!checkNoDefaultArguments(p.params))
    return false;
  for (const Attributes *a : {&spec.attrs, &p.attrs})
    if (!rejectAlignas(*a, "cannot be applied to a function parameter"))
      return false;
  QualType type = adjustParameter(applyTypeAttributes(p.type, p.attrs, p.loc));
  // f(V), where V stands for void.
  if (type->isVoid() && !spec.type.quals() && !p.name && params.empty() && at(Tok::RParen) && !namesParameter(start))
    return false;
  if (type->isVoid()) {
    fail(p.loc, p.name || namesParameter(start) ? "argument may not have 'void' type"
                : spec.type.quals()             ? "'void' as parameter must not have type qualifiers"
                                                : "'void' must be the first and only parameter if specified");
    return false;
  }
  Variable *v = create<Variable>(DeclKind::Variable, p.loc, p.name, type);
  v->is_local = v->is_parameter = true;
  v->storage = spec.storage;
  if (!checkAttributesOf(*v, spec.attrs) || !checkAttributesOf(*v, p.attrs))
    return false;
  v->attrs.assign(p.attrs, arena);
  v->attrs.align = std::max(p.attrs.align, spec.attrs.align);
  if (accept(Tok::Equal)) {
    v->default_token = indexOf(t);
    v->init_scope = names;
    skipInitializer();
  }
  v->local_number = params.size();
  v->list_depth = num_param_lists - 1;
  v->is_pack_element = is_pack_element;
  if (!is_pack_element && checkShadow(p.name, p.loc))
    bindParameter(v);
  params.push_back(v);
  param_types.push_back(type.unqualified());
  return p.is_pack;
}

// The declarations in blocks deeper than `depth` that the tokens name.
std::vector<Decl *> Parser::namesOfBlocks(const Token *q, const Token *end, unsigned depth) {
  std::vector<Decl *> found;
  for (; q != end; ++q) {
    auto *const d = q->is(Tok::Identifier) ? static_cast<Decl *>(q->ident->decl) : nullptr;
    if (!d || d->depth <= depth || std::ranges::find(found, d) != found.end())
      continue;
    found.push_back(d);
    if (function && d->kind == DeclKind::Variable && static_cast<Variable *>(d)->init != NodeId::None)
      function->keeps_body = true;
  }
  return found;
}

// The default argument of the last parameter can name those before it, as in sizeof(x), and declarations of the block.
void Parser::noteDefaultNames(std::span<Variable *const> params, std::span<PackDecl *const> packs) {
  const Token *const first = &tokens[params.back()->default_token];
  std::vector<Decl *> all = namesOfBlocks(first, t, std::max(hidden_depth, names_depth));
  auto is_named = [&](const Decl *d) {
    return d->name &&
           std::any_of(first, t, [&](const Token &q) { return q.is(Tok::Identifier) && q.ident == d->name; });
  };
  if (std::ranges::any_of(params, is_named) || std::ranges::any_of(packs, is_named)) {
    all.insert(all.end(), params.begin(), params.end());
    all.insert(all.end(), packs.begin(), packs.end());
  }
  if (!all.empty())
    default_names[params.back()] = std::move(all);
}

// From "(" to ")". Returns whether an ellipsis ends it.
bool Parser::parseParameterList(std::vector<Variable *> &params, std::vector<QualType> &param_types,
                                std::vector<PackDecl *> &packs) {
  const Token *close = &tokens[t->match];
  next();
  ++num_param_lists;
  bool is_variadic = false;
  const bool was_in_prototype = std::exchange(is_in_prototype, true);
  const bool outer_end = std::exchange(is_greater_end, false);
  if (at(Tok::Void) && &peek() == close) {
    next();
  } else if (!at(Tok::RParen)) {
    do {
      Attributes ignored;
      parseAttributes(ignored, AttributePlaces::OnParam);
      if (!rejectAlignas(ignored, "cannot be applied to a function parameter"))
        break;
      if (accept(Tok::Ellipsis)) {
        is_variadic = true;
        break;
      }
      const SourceLoc object_loc = t->loc;
      const bool is_object = accept(Tok::This);
      if (is_object && options.lang.standard < LangOptions::CXX23 &&
          !complain(object_loc, "explicit object parameters are incompatible with C++ standards before C++2b"))
        break;
      if (is_object && !params.empty()) {
        fail(t->loc, "an explicit object parameter can only be the first one");
        break;
      }
      if (parseParameterPack(params, param_types, packs)) {
        // f(T... ...)
        is_variadic = !failed() && accept(Tok::Ellipsis);
        continue;
      }
      const size_t count = params.size();
      // A pack of "auto" makes a template: this is read once more, and others may follow.
      is_variadic = parseParameter(params, param_types) && !containsAuto(param_types.back());
      if (params.size() != count && params.back()->default_token)
        noteDefaultNames(params, packs);
      if (is_object && !failed() && !params.empty())
        params[0]->is_object = true;
      if (!failed() && accept(Tok::Ellipsis))
        is_variadic = true;
    } while (!failed() && !is_variadic && accept(Tok::Comma));
  }
  is_in_prototype = was_in_prototype;
  is_greater_end = outer_end;
  --num_param_lists;
  if (params.size() > 65535 && !failed())
    complain(params[65535]->loc, "too many function parameters; subsequent parameters will be ignored");
  expect(Tok::RParen);
  return is_variadic;
}

// noexcept, noexcept(x), throw() or throw(X). A condition of a declaration is only noted.
void Parser::parseNoexceptSpecifier(Declarator &d, bool &is_noexcept) {
  if (accept(Tok::Throw)) {
    if (!at(Tok::LParen))
      return expect(Tok::LParen);
    is_noexcept = peek().is(Tok::RParen), d.may_throw = !is_noexcept;
    t = afterBracket(t);
    const Token *behind = t;
    while (behind->is(Tok::Attribute))
      behind = afterBracket(behind + 1);
    // A body would have to call std::unexpected for other exceptions.
    const bool has_body =
        !behind->is(Tok::Semi) && !behind->is(Tok::Comma) && !behind->is(Tok::Equal) && !behind->is(Tok::RParen);
    if (d.may_throw && options.lang.standard >= LangOptions::CXX17)
      complain(t->loc, "ISO C++17 does not allow dynamic exception specifications");
    else if (d.may_throw && has_body)
      unsupported(t->loc, "dynamic exception specifications");
    return;
  }
  next();
  if (!at(Tok::LParen)) {
    is_noexcept = true;
    return;
  }
  if ((peek().is(Tok::True) || peek().is(Tok::False)) && peek(2).is(Tok::RParen))
    is_noexcept = peek().is(Tok::True), d.may_throw = !is_noexcept;
  else
    d.noexcept_token = indexOf(t) + 1;
  t = afterBracket(t);
}

QualType Parser::parseParametersCXX(QualType result, Declarator &d, bool is_direct) {
  const SourceLoc loc = t->loc;
  // The name can still follow in parentheses.
  MemberName *const outer_member = std::exchange(member_name, nullptr);
  std::vector<Variable *> params;
  std::vector<QualType> param_types;
  std::vector<PackDecl *> packs;
  ScopeGuard guard(*this);
  const bool outer_free = std::exchange(is_free_function, !d.id || !d.id->is_qualified);
  const bool is_variadic = parseParameterList(params, param_types, packs);
  is_free_function = outer_free;
  member_name = outer_member;
  unsigned quals = 0, ref_qualifier = 0;
  bool is_noexcept = false;
  TemplateArg noexcept_arg;
  for (; !failed(); next()) {
    if (at(Tok::Const))
      quals |= QualType::Const;
    else if (at(Tok::Volatile))
      quals |= QualType::Volatile;
    else if (at(Tok::Restrict))
      quals |= QualType::Restrict;
    else
      break;
  }
  if (at(Tok::Amp) || at(Tok::AmpAmp)) {
    ref_qualifier = at(Tok::Amp) ? 1 : 2;
    next();
  }
  if (at(Tok::Noexcept) || at(Tok::Throw)) {
    // The condition is a part of a type, but of a declaration it is only read when it matters.
    Declarator type_only;
    const bool is_declaration = is_direct && d.name;
    parseNoexceptSpecifier(is_declaration ? d : type_only, is_noexcept);
    if (type_only.noexcept_token && !failed()) {
      const Token *const after = std::exchange(t, &tokens[type_only.noexcept_token]);
      if (isDependent(t, after - 1))
        noexcept_arg = dependentValue(t, after - 1);
      else
        is_noexcept = evaluateHere();
      if (!failed())
        t = after;
    }
  }
  if (atAttribute())
    parseAttributes(d.attrs, at(Tok::Attribute) ? 0 : AttributePlaces::OnChunk);
  if (at(Tok::Arrow) && !failed()) {
    // A template: this is read once more with its parameters.
    if (!invented && std::any_of(param_types.begin(), param_types.end(), [&](QualType p) { return containsAuto(p); }))
      return types.function(result, param_types, true, is_variadic);
    if (!result->isAuto() || result.quals() || result.raw()->count)
      fail(loc, "function with trailing return type must specify return type 'auto', not '" + print(result) + "'");
    next();
    const QualType outer_this = this_type;
    // The scopes of parameters of templates are around the declaration.
    const DeclScope *home = names;
    while (home->kind == DeclScope::Template)
      home = home->parent;
    has_no_this = d.is_static_member;
    if (home->kind == DeclScope::Class && !has_no_this)
      this_type = types.pointerTo(static_cast<Record *>(home->owner)->type.with(quals & ~QualType::Restrict))
                      .with(quals & QualType::Restrict);
    // Still in the scope of the parameters.
    ++num_param_lists;
    result = parseTypeName(/*place=*/"");
    --num_param_lists;
    this_type = outer_this, has_no_this = false;
  }
  if (at(Tok::Requires)) {
    d.requires_token = indexOf(t) + 1;
    next();
    skipConstraint();
  }
  if (failed())
    return types.intType();
  // int f()[3], where the array was read here.
  if (is_direct && d.name && (at(Tok::LParen) || (at(Tok::LBracket) && !peek().is(Tok::LBracket)))) {
    Declarator inner;
    result = parseSuffixes(result, inner, false);
    if (failed())
      return result;
  }
  if (result->isFunction() || result->isArray()) {
    fail(d.name ? d.loc : loc, std::string("function cannot return ") + (result->isArray() ? "array" : "function") +
                                   " type '" + print(result) + "'");
    return types.intType();
  }
  if (!is_direct && !checkNoDefaultArguments(params))
    return types.intType();
  if (is_direct) {
    d.has_params = true;
    d.params = std::move(params), d.packs = std::move(packs);
  }
  QualType type = types.function(result, param_types, true, is_variadic);
  if (noexcept_arg.kind != TemplateArg::None)
    type = types.dependentNoexcept(type, noexcept_arg);
  return types.method(type, quals, ref_qualifier, is_noexcept);
}

bool Parser::checkMayDefine(const DeclSpec &spec, QualType type, SourceLoc loc) {
  // Another way to read the tokens has other errors; they are read again if this is the one.
  const Decl *const d = type->isRecord() ? static_cast<const Decl *>(type->record) : type->enumeration;
  const std::string name = d && d->name ? std::string(d->name->name) : print(type);
  return !spec.place || trial_depth || complain(loc, "'" + name + "' cannot be defined in " + spec.place);
}

// The elements of an array follow each other without space, whatever a typedef says about their alignment.
bool Parser::checkElement(QualType element, SourceLoc loc) {
  if (element->is_dependent || !isComplete(element) || element->isFunction() || element->isVoid() || !sizeOf(element) ||
      !(sizeOf(element) % alignOf(element)))
    return true;
  auto bytes = [](uint64_t n) { return std::to_string(n) + (n == 1 ? " byte" : " bytes"); };
  return complain(loc, "size of array element of type '" + print(element) + "' (" + bytes(sizeOf(element)) +
                           ") isn't a multiple of its alignment (" + bytes(alignOf(element)) + ")");
}

// The number between the brackets of an array, as a constant if it is one.
NodeId Parser::arrayBound(NodeId e, const Identifier *name) {
  const SourceLoc loc = locOf(e);
  if (failed())
    return errorNode(loc);
  e = contextualInteger(e);
  __int128 value = 0;
  if (failed() || !constantInteger(e, value))
    return e;
  if (value < 0) {
    fail(loc, (name ? "'" + std::string(name->name) + "'" : "array") + " declared as an array with a negative size");
    return errorNode(loc);
  }
  return constant(value, types.sizeType(), loc);
}

// [2][3] behind a type.
QualType Parser::parseArrayBounds(QualType element) {
  Declarator d;
  return parseSuffixes(element, d, /*is_direct=*/false);
}

//===----------------------------------------------------------------------===//
// Enumerations and typedefs
//===----------------------------------------------------------------------===//

QualType Parser::parseEnumCXX(DeclSpec &spec) {
  const SourceLoc loc = t->loc;
  next();
  const bool is_class = at(Tok::Class), is_scoped = accept(Tok::Class) || accept(Tok::Struct);
  Attributes attrs;
  parseAttributes(attrs, AttributePlaces::OnEnum);
  if (!rejectAlignas(attrs, "cannot be applied to an enumeration"))
    return types.intType();
  QualifiedName q;
  if (at(Tok::Identifier) || at(Tok::ColonColon)) {
    if (!parseScope(q))
      return types.intType();
    if (!at(Tok::Identifier) || (q.scope_type && !q.scope)) {
      fail(t->loc, "expected the name of an enumeration");
      return types.intType();
    }
    q.name = t->ident;
    next();
  }
  QualType fixed = is_scoped ? types.intType() : QualType();
  const bool has_place = !(spec.place && !*spec.place), // "enum E : int(0)" is a bit-field.
      has_base =
          at(Tok::Colon) && isTypeName(peek()) && (peek().is(Tok::Decltype) || !t[2].is(Tok::LParen)) && has_place;
  if (has_base) {
    next();
    DeclSpec underlying_spec;
    parseSpecifiers(underlying_spec, /*is_type_only=*/true);
    fixed = underlying_spec.type.unqualified();
    if (!failed() && fixed->isEnum())
      fixed = hir::underlying(fixed);
    // Without the alignment of a typedef.
    fixed = QualType(fixed->canonical);
    if (!failed() && !fixed->isBuiltinInteger())
      fail(loc, "non-integral type '" + print(fixed) + "' is an invalid underlying type");
  }
  if (failed())
    return types.intType();
  if (options.lang.standard >= LangOptions::CXX11 && at(Tok::Colon) && !has_base && names->kind == DeclScope::Class &&
      !spec.is_type_only && !spec.place &&
      !complain(t->loc, "ISO C++ only allows ':' in member enumeration declaration to introduce a fixed underlying "
                        "type, not an anonymous bit-field"))
    return types.intType();
  const bool is_definition = at(Tok::LBrace) && has_place;
  if (!is_definition && q.name && has_base && (!at(Tok::Semi) || spec.is_type_only || spec.place) && !trial_depth &&
      !complain(loc, "non-defining declaration of enumeration with a fixed underlying type is only permitted as a "
                     "standalone declaration; missing list of enumerators?"))
    return types.intType();
  if (!is_definition && q.name && is_scoped && !has_base && !at(Tok::Semi) && !trial_depth &&
      !complain(loc, std::string("reference to enumeration must use 'enum' not 'enum ") +
                         (is_class ? "class" : "struct") + "'"))
    return types.intType();
  if (!q.name && !is_definition) {
    fail(loc, has_place ? "expected identifier or '{'" : "unnamed enumeration must be a definition");
    return types.intType();
  }
  spec.defines_type = is_definition;
  Enum *e = nullptr;
  if (q.name) {
    const bool declares_here = is_definition || (at(Tok::Semi) && !spec.is_type_only);
    Decl *d;
    if (q.scope)
      d = typeAmong(find(*q.scope, q.name));
    else if (!declares_here)
      d = lookupTag(q.name);
    else
      d = isBlockScope() ? lookupInScope(q.name, /*is_tag=*/true) : typeAmong(find(*names, q.name));
    if (declares_here && !q.scope && !checkTagName(q.name, loc))
      return types.intType();
    if (d && !q.scope && declares_here && d->type->isRecord() && !isBlockScope() && find(*names, q.name)->is_injected)
      d = nullptr;
    if (d && !d->type->isEnum()) {
      fail(loc, "use of '" + std::string(q.name->name) + "' with tag type that does not match previous declaration");
      return types.intType();
    }
    if (d)
      e = d->type->enumeration;
    if (!e && (q.scope || (!declares_here && !fixed))) {
      fail(loc, "ISO C++ forbids forward references to 'enum' types");
      return types.intType();
    }
  }
  if (!e) {
    e = create<Enum>(DeclKind::Enum, loc, q.name, {});
    e->type = types.enumeration(e);
    e->is_scoped = is_scoped;
    e->members.kind = DeclScope::Enum;
    e->members.owner = e;
    e->members.parent = names;
    e->members.depth = isBlockScope() ? depth() : names->depth;
    e->underlying = fixed ? fixed : types.get(TypeKind::UInt);
    e->is_complete = e->is_fixed = bool(fixed);
    if (isBlockScope()) {
      e->function = function;
      e->local_number = nextLocalNumber(q.name ? q.name : specialName("{unnamed}"));
    } else {
      e->scope = names;
      if (!q.name)
        e->local_number =
            names->kind == DeclScope::Class ? static_cast<Record *>(names->owner)->num_unnamed++ : num_unnamed++;
    }
    if (q.name)
      declareHere(e);
  }
  if (!is_definition || !checkMayDefine(spec, e->type, loc))
    return e->type;
  if (e->is_defined) {
    fail(loc, "redefinition of '" + std::string(e->name->name) + "'");
    return e->type;
  }
  e->is_defined = true;
  next();
  NamesGuard guard(*this);
  if (q.scope)
    names = q.scope, names_depth = depth();
  __int128 value = -1, min = 0, max = 0;
  std::vector<EnumConstant *> constants;
  QualType type = fixed ? fixed : types.intType();
  while (!failed() && !at(Tok::RBrace)) {
    if (!at(Tok::Identifier)) {
      fail(t->loc, "expected the name of an enumeration constant");
      break;
    }
    Identifier *id = t->ident;
    const SourceLoc constant_loc = t->loc;
    next();
    Attributes ignored;
    parseAttributes(ignored, AttributePlaces::OnEnumerator);
    ++value;
    if (accept(Tok::Equal)) {
      // The constants before it are found first.
      NamesGuard inner(*this);
      if (e->is_scoped)
        names = &e->members, names_depth = depth();
      NodeId n = parseConditionalExpression();
      if (!failed())
        n = fixed ? convertCopy(fixed, n, "converting to", constant_loc) : contextualInteger(n);
      if (failed())
        break;
      if (!constantInteger(n, value)) {
        fail(constant_loc, "enumerator value for '" + std::string(id->name) + "' is not an integer constant");
        break;
      }
      if (!fixed)
        type = typeOf(n)->isEnum() || typeOf(n)->isBool() ? types.intType() : typeOf(n);
    } else if (!fixed && value > INT32_MAX) {
      const bool is_unsigned = !isSigned(type);
      type = types.get(value <= UINT32_MAX && is_unsigned ? TypeKind::UInt
                       : value > INT64_MAX                ? TypeKind::ULong
                                                          : TypeKind::Long);
    } else if (fixed && __int128(wrap(value, fixed)) != value) {
      fail(constant_loc, "enumerator value is not representable in the underlying type '" + print(fixed) + "'");
      break;
    }
    min = std::min(min, value), max = std::max(max, value);
    EnumConstant *c = create<EnumConstant>(DeclKind::EnumConstant, constant_loc, id, type);
    c->value = value;
    if (find(e->members, id)) {
      fail(constant_loc, "redefinition of enumerator '" + std::string(id->name) + "'");
      break;
    }
    if (e->is_scoped) {
      const Access outer = access;
      declare(c, e->members);
      access = outer;
    } else {
      if (Decl *other = isBlockScope() ? lookupInScope(id) : find(*names, id); other && !isTypeLikeDecl(other)) {
        fail(constant_loc, "redefinition of '" + std::string(id->name) + "'");
        break;
      }
      if (!checkNameOfClass(id, constant_loc))
        break;
      declareHere(c);
      auto *u = create<UsingDecl>(DeclKind::Using, constant_loc, id, {});
      u->target = c;
      declare(u, e->members);
    }
    constants.push_back(c);
    if (!accept(Tok::Comma))
      break;
  }
  expect(Tok::RBrace);
  parseAttributes(attrs, AttributePlaces::OnEnum);
  if (failed())
    return e->type;
  if (!fixed) {
    TypeKind kind = min < 0 ? (min >= INT32_MIN && max <= INT32_MAX ? TypeKind::Int : TypeKind::Long)
                            : (max <= UINT32_MAX ? TypeKind::UInt : TypeKind::ULong);
    if (attrs.packed)
      kind = min < 0 ? (min >= -128 && max <= 127       ? TypeKind::SChar
                        : min >= -32768 && max <= 32767 ? TypeKind::Short
                                                        : kind)
                     : (max <= 255     ? TypeKind::UChar
                        : max <= 65535 ? TypeKind::UShort
                                       : kind);
    e->underlying = types.get(kind);
    // An unsigned type only holds values that a signed one has as well: then that is what it is promoted to.
    const TypeKind promoted = kind < TypeKind::Int || (kind == TypeKind::UInt && max <= INT32_MAX) ? TypeKind::Int
                              : kind == TypeKind::ULong && max <= INT64_MAX                        ? TypeKind::Long
                                                                                                   : kind;
    e->promoted = types.get(promoted);
  }
  for (EnumConstant *c : constants)
    c->type = e->type;
  e->is_complete = true;
  e->constants = arena.copy(std::span<const EnumConstant *const>(constants.data(), constants.size()));
  return e->type;
}

// `type`: with all attributes.
void Parser::declareTypedefCXX(DeclSpec &spec, Declarator &d, QualType type) {
  if (failed() || !checkNoDefaultArguments(d.params) || !checkShadow(d.name, d.loc) || !checkNameOfClass(d.name, d.loc))
    return;
  // typedef struct { } X; gives the class its name.
  if (spec.defines_type && !d.type.quals() && d.type.raw() == type->canonical) {
    if (type->isRecord() && !type->record->name && !type->record->is_lambda && spec.type.raw() == d.type.raw())
      type->record->name = d.name, type->record->local_number = 0;
    else if (type->isEnum() && !type->enumeration->name)
      type->enumeration->name = d.name, type->enumeration->local_number = 0;
  }
  Decl *first = isBlockScope() ? lookupInScope(d.name) : find(*names, d.name);
  for (Decl *o = first; o; o = isBlockScope() ? nullptr : o->next) {
    if (o->is_injected)
      continue;
    const QualType other = typeOfDecl(o);
    if (other && isSame(other, type)) {
      if (o->kind == DeclKind::Typedef && !isBlockScope() && names->kind == DeclScope::Class)
        return fail(d.loc, "redefinition of '" + std::string(d.name->name) + "'");
      // In a class the name can be given to the class itself, once.
      if (!isBlockScope() && names->kind == DeclScope::Class && type->isRecord() && type->record->is_complete &&
          !classes_with_typedef.insert(type->record).second)
        return fail(d.loc, "redefinition of '" + std::string(d.name->name) + "'");
      if (type.raw() == type->canonical || o->kind == DeclKind::Typedef)
        return;
      // It differs from the class of this name in its alignment and hides it.
      Decl *hiding = create<Decl>(DeclKind::Typedef, d.loc, d.name, type);
      declareHere(hiding);
      if (Decl *&slot = names->slot(d.name, arena); !isBlockScope() && slot != hiding) {
        for (Decl *last = slot; last; last = last->next)
          if (last->next == hiding)
            last->next = hiding->next;
        hiding->next = std::exchange(slot, hiding);
      }
      return;
    }
    if (names->kind == DeclScope::Class && !isBlockScope() && o->kind == DeclKind::Using)
      continue;
    if (o->kind == DeclKind::Typedef && other)
      return fail(d.loc, std::string(spec.storage == Storage::Typedef ? "typedef" : "type alias") +
                             " redefinition with different types ('" + print(type) + "' vs '" + print(other) + "')");
    return fail(d.loc,
                "redefinition of '" + std::string(d.name->name) + (other ? "'" : "' as different kind of symbol"));
  }
  declareHere(create<Decl>(DeclKind::Typedef, d.loc, d.name, type));
}

void Parser::parseLocalDeclarationCXX(std::vector<NodeId> &out) {
  switch (t->kind) {
  case Tok::StaticAssert:
    parseStaticAssert();
    return;
  case Tok::Using:
    return parseUsing();
  case Tok::Namespace:
    return parseNamespace();
  default:
    return parseSimpleDeclaration(&out);
  }
}
