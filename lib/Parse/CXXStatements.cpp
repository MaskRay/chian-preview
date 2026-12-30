//===- CXXStatements.cpp - Conditions, loops over ranges, handlers --------===//
#include "Parse/Parser.h"

using namespace lamvil;
using namespace lamvil::hir;

//===----------------------------------------------------------------------===//
// Declarations or expressions
//===----------------------------------------------------------------------===//

// Whether the statement at `start` is a declaration. What can be both is one.
bool Parser::isDeclarationCXX(const Token *start) {
  switch (start->kind) {
  case Tok::Typedef:
  case Tok::Extern:
  case Tok::Static:
  case Tok::Auto:
  case Tok::Register:
  case Tok::Thread:
  case Tok::ThreadLocal:
  case Tok::Inline:
  case Tok::Noreturn:
  case Tok::Alignas:
  case Tok::StaticAssert:
  case Tok::Constexpr:
  case Tok::Constinit:
  case Tok::Consteval:
  case Tok::Mutable:
  case Tok::Virtual:
  case Tok::Explicit:
  case Tok::Friend:
  case Tok::Const:
  case Tok::Volatile:
  case Tok::Restrict:
  case Tok::Nullability:
  case Tok::Using:
  case Tok::Namespace:
  case Tok::Class:
  case Tok::Struct:
  case Tok::Union:
  case Tok::Enum:
    return !start->is(Tok::Auto) || !(start[1].is(Tok::LParen) || start[1].is(Tok::LBrace));
  case Tok::LBracket:
  case Tok::Attribute: {
    if (start->is(Tok::LBracket) && !start[1].is(Tok::LBracket))
      return false;
    const Token *after = start;
    while (after->is(Tok::Attribute) || (after->is(Tok::LBracket) && after[1].is(Tok::LBracket)))
      after = afterBracket(after->is(Tok::Attribute) ? after + 1 : after);
    return isDeclarationCXX(after);
  }
  case Tok::Identifier:
  case Tok::ColonColon:
  case Tok::Typename:
  case Tok::Decltype:
    break;
  default:
    if (!isTypeStart(*start))
      return false;
    // int(x) and int x
    if (!start[1].is(Tok::LParen) && !start[1].is(Tok::LBrace))
      return true;
    break;
  }
  if (failed())
    return false;
  if (start->is(Tok::Identifier) || start->is(Tok::ColonColon) || start->is(Tok::Typename)) {
    const Token *here = std::exchange(t, start);
    const bool half = is_half_read;
    const bool has_typename = accept(Tok::Typename);
    const QualType type = parseTypeOfName(has_typename);
    const Token *after = t;
    if (failed())
      return false;
    t = here, is_half_read = half;
    if (!type)
      return !start->is(Tok::Typename) && conceptAt(start, after) && (after->is(Tok::Auto) || after->is(Tok::Decltype));
    switch (after->kind) {
    case Tok::Identifier:
    case Tok::Star:
    case Tok::Amp:
    case Tok::AmpAmp:
    case Tok::Const:
    case Tok::Volatile:
    case Tok::Restrict:
    case Tok::Nullability:
    case Tok::ColonColon:
    case Tok::Operator:
    case Tok::Semi:
      return true;
    case Tok::LParen:
      break;
    case Tok::LBracket:
      return after[1].is(Tok::LBracket);
    default:
      return isTypeStart(*after) || after->is(Tok::Static) || after->is(Tok::Constexpr) || after->is(Tok::Attribute);
    }
  }
  // T(x) = 1; and T(x)->y;
  Trial trial(*this);
  t = start;
  ScopeGuard guard(*this);
  const NamesGuard names_guard(*this);
  DeclSpec spec;
  parseSpecifiers(spec);
  if (failed() || spec.is_implicit_int)
    return false;
  Declarator d;
  d.loc = t->loc;
  parseDeclarator(spec.type, d);
  return !failed() && (at(Tok::Semi) || at(Tok::Equal) || at(Tok::Comma) || at(Tok::LBrace) || at(Tok::Colon) ||
                       at(Tok::LParen) || at(Tok::RParen));
}

//===----------------------------------------------------------------------===//
// Conditions
//===----------------------------------------------------------------------===//

// "init; condition" between the parentheses, without them. The declarations go to `out`. Returns the value.
NodeId Parser::parseConditionCXX(std::vector<NodeId> &out, bool is_switch, bool may_init) {
  const SourceLoc loc = t->loc;
  if (may_init) {
    // An init statement ends with a semicolon that is not in brackets.
    const Token *p = t;
    while (!p->is(Tok::Semi) && !p->is(Tok::RParen) && !p->is(Tok::Eof))
      p = p->is(Tok::LParen) || p->is(Tok::LBrace) || p->is(Tok::LBracket) ? afterBracket(p) : p + 1;
    if (p->is(Tok::Semi)) {
      if (accept(Tok::Semi)) {
      } else if (isDeclarationCXX(t)) {
        parseLocalDeclaration(out);
      } else {
        out.push_back(fullExpression(toVoid(parseExpression())));
        expect(Tok::Semi);
      }
      if (failed())
        return errorNode(loc);
    }
  }
  NodeId e;
  // "T(x)" without a value is no declaration here.
  const Token *p = t;
  while (p->is(Tok::Identifier) || p->is(Tok::ColonColon) || p->is(Tok::Less) || isTypeStart(*p)) {
    const Token *args = p->is(Tok::Less) ? afterTemplateArgs(p) : p + 1;
    if (!args)
      break;
    p = args;
  }
  const Token *after = p->is(Tok::LParen) ? afterBracket(p) : nullptr;
  const bool is_value = after && !after->is(Tok::Equal) && !after->is(Tok::LBrace);
  if (!is_value && isDeclarationCXX(t)) {
    DeclSpec spec;
    spec.place = "a condition";
    parseSpecifiers(spec);
    Declarator d;
    d.loc = t->loc;
    if (!failed())
      parseDeclarator(spec.type, d);
    if (failed())
      return errorNode(loc);
    if (!at(Tok::Equal) && !at(Tok::LBrace)) {
      fail(t->loc, "variable declaration in condition must have an initializer");
      return errorNode(loc);
    }
    Variable *v = declareVariableCXX(spec, d);
    if (v)
      parseVariableInitializer(spec, d, *v, &out);
    if (failed())
      return errorNode(loc);
    e = nameVariable(*v, loc);
  } else {
    e = resolveName(parseExpression());
  }
  if (failed())
    return errorNode(loc);
  e = is_switch ? contextualInteger(e) : contextualBool(e);
  return failed() ? e : fullExpression(e);
}

// The token behind the statement at `p`, which is not read.
const Token *Parser::afterStatement(const Token *p) const {
  while (p->is(Tok::LBracket) && p[1].is(Tok::LBracket))
    p = afterBracket(p);
  switch (p->kind) {
  case Tok::LBrace:
    return afterBracket(p);
  case Tok::If: {
    ++p;
    if (p->is(Tok::Exclaim))
      ++p;
    if (p->is(Tok::Constexpr))
      ++p;
    if (p->is(Tok::LParen))
      p = afterBracket(p);
    p = afterStatement(p);
    return p->is(Tok::Else) ? afterStatement(p + 1) : p;
  }
  case Tok::While:
  case Tok::For:
  case Tok::Switch:
    return afterStatement(afterBracket(p + 1));
  case Tok::Do:
    p = afterStatement(p + 1);
    break;
  case Tok::Try:
    p = afterBracket(p + 1);
    while (p->is(Tok::Catch))
      p = afterBracket(afterBracket(p + 1));
    return p;
  case Tok::Case:
  case Tok::Default:
    while (!p->is(Tok::Colon) && !p->is(Tok::Eof))
      p = p->is(Tok::LParen) || p->is(Tok::LBrace) ? afterBracket(p) : p + 1;
    return p->is(Tok::Eof) ? p : afterStatement(p + 1);
  case Tok::Identifier:
    if (p[1].is(Tok::Colon))
      return afterStatement(p + 2);
    break;
  default:
    break;
  }
  while (!p->is(Tok::Semi) && !p->is(Tok::Eof))
    p = p->is(Tok::LParen) || p->is(Tok::LBrace) || p->is(Tok::LBracket) ? afterBracket(p) : p + 1;
  return p->is(Tok::Eof) ? p : p + 1;
}

// Statements with a scope of their own around them, which `parse` adds to a list.
template <class Fn> NodeId Parser::scopedStatement(SourceLoc loc, Fn parse) {
  const uint32_t outer = scope, inner = enterStatementScope(), first_label = num_labels;
  ScopeGuard guard(*this);
  std::vector<NodeId> statements;
  parse(statements);
  scope = outer;
  if (failed())
    return errorNode(loc);
  if (statements.size() == 1 && !node(statements[0]).is(NodeKind::Declare))
    return statements[0];
  NodeId r = block(statements, inner, loc);
  if (num_labels != first_label)
    node(r).flags |= Node::HasLabel;
  return r;
}

NodeId Parser::labelled(NodeId s, uint32_t first_label) {
  if (num_labels != first_label)
    node(s).flags |= Node::HasLabel;
  return s;
}

// A statement that is the body of another one: what it declares is not visible outside.
NodeId Parser::parseSubstatement(bool is_controlled) {
  if (at(Tok::LBrace))
    return parseBlock(is_controlled);
  if (!is_cxx)
    return parseStatement();
  return scopedStatement(t->loc, [&](std::vector<NodeId> &out) {
    if (isDeclarationCXX(t))
      return parseLocalDeclaration(out);
    out.push_back(parseStatement());
  });
}

NodeId Parser::parseIfCXX() {
  const SourceLoc loc = t->loc;
  next();
  if (at(Tok::Exclaim) || at(Tok::Consteval)) {
    const bool is_not = accept(Tok::Exclaim);
    expect(Tok::Consteval);
    auto part = [&](bool is_known) {
      const bool outer = std::exchange(is_immediate, is_immediate || is_known);
      const uint32_t outer_region = region;
      protect();
      NodeId s = parseSubstatement();
      region = outer_region;
      is_immediate = outer;
      return s;
    };
    const uint32_t first_label = num_labels;
    NodeId c = builtinNode(Builtin::is_constant_evaluated, types.get(TypeKind::Bool), {}, loc);
    if (is_not)
      c = add(NodeKind::LogicalNot, typeOf(c), loc, c);
    NodeId a = part(!is_not), b = !failed() && accept(Tok::Else) ? part(is_not) : NodeId::None;
    return labelled(statement(NodeKind::If, loc, c, a, b), first_label);
  }
  const bool is_constexpr = accept(Tok::Constexpr);
  expect(Tok::LParen);
  return scopedStatement(loc, [&](std::vector<NodeId> &out) {
    const uint32_t first_label = num_labels;
    NodeId c = parseConditionCXX(out, false, true);
    expect(Tok::RParen);
    if (failed())
      return;
    if (is_constexpr) {
      __int128 value = 0;
      if (!constantInteger(c, value))
        return fail(loc, "constexpr if condition is not a constant expression");
      protect();
      if (value) {
        out.push_back(parseSubstatement(true));
        if (!failed() && accept(Tok::Else))
          parseDiscarded();
      } else {
        parseDiscarded();
        out.push_back(accept(Tok::Else) ? parseSubstatement(true) : statement(NodeKind::Null, loc));
      }
      return;
    }
    NodeId a = parseSubstatement(true), b = NodeId::None;
    if (!failed() && accept(Tok::Else))
      b = parseSubstatement(true);
    out.push_back(labelled(statement(NodeKind::If, loc, c, a, b), first_label));
  });
}

// The statement that "if constexpr" does not take. An instance does not even look at it.
void Parser::parseDiscarded() {
  const Token *const end = afterStatement(t);
  if (!options.reads_all || !function || isInTemplate(*function) || substituted || diags.sources.isSystem(t->loc)) {
    t = end;
    return;
  }
  const bool outer = std::exchange(is_discarded, true);
  const uint32_t first_node = body->nodes.size();
  const size_t num_returned = returned.size();
  parseSubstatement(true);
  markUnevaluated(first_node);
  returned.resize(std::min(returned.size(), num_returned));
  is_discarded = outer;
}

NodeId Parser::parseSwitchCXX() {
  const SourceLoc loc = t->loc;
  next();
  expect(Tok::LParen);
  return scopedStatement(loc, [&](std::vector<NodeId> &out) {
    const uint32_t first_label = num_labels;
    NodeId c = parseConditionCXX(out, true, true);
    expect(Tok::RParen);
    if (failed())
      return;
    if (!typeOf(c)->isInteger())
      return fail(loc, "statement requires expression of integer type ('" + print(typeOf(c)) + "' invalid)");
    // The labels of a scoped enumeration have its type.
    const QualType type = typeOf(c);
    if (!(type->isEnum() && type->enumeration->is_scoped))
      c = promote(c);
    else
      c = cast(c, underlying(type));
    switches.push_back({typeOf(c), type->isEnum() && type->enumeration->is_scoped ? type : typeOf(c), NodeId::None,
                        NodeId::None, false, region, afterStatement(t)});
    NodeId b = parseSubstatement(true);
    checkCases();
    NodeId s = statement(NodeKind::Switch, loc, c, b, switches.back().first_case);
    switches.pop_back();
    out.push_back(labelled(s, first_label));
  });
}

// The condition declares a variable: it is made and destroyed in each iteration.
NodeId Parser::loopBody(std::vector<NodeId> &declarations, NodeId c, NodeId step, uint32_t inner, SourceLoc loc) {
  const uint32_t first_label = num_labels;
  NodeId b = parseSubstatement(true);
  if (failed())
    return b;
  // The variables of the condition live until the step is done.
  if (step != NodeId::None)
    b = labelled(statement(NodeKind::LoopBody, loc, b, step), first_label);
  declarations.push_back(statement(NodeKind::If, loc, c, b, statement(NodeKind::Break, loc)));
  return block(declarations, inner, loc);
}

NodeId Parser::parseWhileCXX() {
  const SourceLoc loc = t->loc;
  const uint32_t first_label = num_labels;
  next();
  expect(Tok::LParen);
  if (!isDeclarationCXX(t)) {
    std::vector<NodeId> none;
    NodeId c = parseConditionCXX(none, false, false);
    expect(Tok::RParen);
    ++num_loops;
    NodeId b = failed() ? c : parseSubstatement();
    --num_loops;
    return labelled(statement(NodeKind::While, loc, c, b), first_label);
  }
  const uint32_t outer = scope, inner = enterStatementScope();
  ScopeGuard guard(*this);
  std::vector<NodeId> statements;
  NodeId c = parseConditionCXX(statements, false, false);
  expect(Tok::RParen);
  if (failed())
    return c;
  ++num_loops;
  NodeId b = loopBody(statements, c, NodeId::None, inner, loc);
  --num_loops;
  scope = outer;
  return labelled(statement(NodeKind::While, loc, constant(1, types.get(TypeKind::Bool), loc), b), first_label);
}

NodeId Parser::parseForCXX() {
  const SourceLoc loc = t->loc;
  const uint32_t first_label = num_labels;
  next();
  if (!at(Tok::LParen)) {
    expect(Tok::LParen);
    return errorNode(loc);
  }
  // "for (x : range)" has a colon that is not in brackets, and none of ?:.
  const Token *end = &tokens[t->match], *colon = nullptr;
  unsigned num_semis = 0, num_questions = 0;
  for (const Token *p = t + 1; p < end;
       p = p->is(Tok::LParen) || p->is(Tok::LBrace) || p->is(Tok::LBracket) ? afterBracket(p) : p + 1) {
    num_semis += p->is(Tok::Semi);
    num_questions += p->is(Tok::Question);
    if (p->is(Tok::Colon) && !num_questions && !colon)
      colon = p;
  }
  if (colon && num_semis < 2)
    return parseRangeFor(loc, num_semis);

  const uint32_t outer = scope, inner = enterStatementScope();
  ScopeGuard guard(*this);
  next();
  NodeId init = NodeId::None, c = NodeId::None, step = NodeId::None;
  std::vector<NodeId> statements;
  if (at(Tok::StaticAssert)) {
    fail(t->loc, "expected expression");
  } else if (!at(Tok::Semi) && isDeclarationCXX(t)) {
    parseLocalDeclaration(statements);
  } else {
    if (!at(Tok::Semi))
      statements.push_back(fullExpression(toVoid(parseExpression())));
    expect(Tok::Semi);
  }
  if (failed())
    return errorNode(loc);
  if (!statements.empty())
    init = statements.size() == 1 ? statements[0] : block(statements, inner, loc);
  const bool declares = !at(Tok::Semi) && isDeclarationCXX(t);
  if (declares) {
    const uint32_t body_scope = enterStatementScope();
    ScopeGuard inner_guard(*this);
    std::vector<NodeId> body_statements;
    c = parseConditionCXX(body_statements, false, false);
    expect(Tok::Semi);
    if (!failed() && !at(Tok::RParen))
      step = fullExpression(toVoid(parseExpression()));
    expect(Tok::RParen);
    if (failed())
      return errorNode(loc);
    ++num_loops;
    NodeId b = loopBody(body_statements, c, step, body_scope, loc);
    --num_loops;
    scope = outer;
    NodeId s = labelled(statement(NodeKind::For, loc, init, NodeId::None, NodeId::None, b), first_label);
    statement(NodeKind::ForScope, loc, NodeId(inner));
    return s;
  }
  if (!at(Tok::Semi)) {
    std::vector<NodeId> none;
    c = parseConditionCXX(none, false, false);
  }
  expect(Tok::Semi);
  if (!failed() && !at(Tok::RParen))
    step = fullExpression(toVoid(parseExpression()));
  expect(Tok::RParen);
  if (failed())
    return errorNode(loc);
  ++num_loops;
  NodeId b = parseSubstatement(true);
  --num_loops;
  scope = outer;
  NodeId s = labelled(statement(NodeKind::For, loc, init, c, step, b), first_label);
  statement(NodeKind::ForScope, loc, NodeId(inner));
  return s;
}

// A variable that the source does not name. `type` may be deduced.
Variable *Parser::declareHidden(QualType type, NodeId value, SourceLoc loc, std::vector<NodeId> &out) {
  if (failed())
    return nullptr;
  Variable *v = createLocal(type, nullptr, loc);
  v->function = function;
  const Decl *outer = std::exchange(initialized_variable, v);
  if (containsAuto(type))
    deduceInitialized(type, {&value, 1}, node(value).is(NodeKind::BracedList), InitKind::Copy, loc);
  if (!failed())
    value = initialize(type, value, InitKind::Copy, loc);
  if (!failed() && value != NodeId::None)
    value = fullExpression(value);
  initialized_variable = outer;
  if (failed())
    return nullptr;
  v->type = type;
  out.push_back(declareNode(v, value, loc));
  return v;
}

// `has_init`: a statement comes before the declaration.
NodeId Parser::parseRangeFor(SourceLoc loc, bool has_init) {
  next();
  return scopedStatement(loc, [&](std::vector<NodeId> &out) {
    const uint32_t first_label = num_labels;
    if (has_init) {
      if (isDeclarationCXX(t)) {
        parseLocalDeclaration(out);
      } else if (!accept(Tok::Semi)) {
        out.push_back(fullExpression(toVoid(parseExpression())));
        expect(Tok::Semi);
      }
      if (failed())
        return;
    }
    // The range is read first: the declaration can take its type from it.
    const Token *const declaration = t;
    while (!at(Tok::Colon) && !at(Tok::Eof))
      t = at(Tok::LParen) || at(Tok::LBrace) || at(Tok::LBracket) ? afterBracket(t) : t + 1;
    next();
    NodeId range = resolveName(parseInitializerClause());
    if (failed())
      return;
    const Token *const after = t;
    if (!at(Tok::RParen))
      return fail(t->loc, "expected ')'");
    const QualType forward = types.referenceTo(types.get(TypeKind::Auto), true);
    Variable *object = declareHidden(forward, range, loc, out);
    if (failed())
      return;
    const QualType type = object->type.element();
    NodeId begin, end;
    if (type->isArray()) {
      if (type->is_unbounded || isVariable(type))
        return unsupported(loc, "range-based for over an array of unknown size");
      begin = rvalue(nameVariable(*object, loc));
      end = pointerAdd(rvalue(nameVariable(*object, loc)), constant(type->count, types.sizeType(), loc), false, loc);
    } else {
      if (!requireComplete(type, loc))
        return;
      if (type->isArithmetic() && !type->isEnum())
        return fail(loc,
                    "invalid range expression of type '" + print(type) + "'; no viable 'begin' function available");
      Identifier *const begin_name = specialName("begin"), *const end_name = specialName("end");
      const bool has_members =
          type->isRecord() && lookupMember(*type->record, begin_name) && lookupMember(*type->record, end_name);
      auto call_one = [&](Identifier *name) {
        std::vector<NodeId> args;
        NodeId e = nameVariable(*object, loc);
        if (has_members) {
          QualifiedName q;
          return callCXX(nameDecl(lookupMember(*type->record, name), q, e, false, loc), args, loc);
        }
        args.push_back(e);
        return callCXX(overloadSet(create<UsingDecl>(DeclKind::Using, loc, name, {}), NodeId::None, nullptr, 0, loc),
                       args, loc);
      };
      begin = call_one(begin_name);
      end = failed() ? begin : call_one(end_name);
    }
    if (failed())
      return;
    Variable *first = declareHidden(types.get(TypeKind::Auto), begin, loc, out);
    Variable *last = failed() ? nullptr : declareHidden(types.get(TypeKind::Auto), end, loc, out);
    if (failed())
      return;
    NodeId c =
        contextualBool(binaryOperator(Tok::ExclaimEqual, nameVariable(*first, loc), nameVariable(*last, loc), loc));
    c = failed() ? c : fullExpression(c);
    NodeId step =
        failed() ? c : fullExpression(toVoid(updateCXX(Tok::PlusPlus, nameVariable(*first, loc), loc, false)));
    if (failed())
      return;
    const uint32_t loop_scope = enterStatementScope();
    ++num_loops;
    NodeId b = scopedStatement(loc, [&](std::vector<NodeId> &statements) {
      t = declaration;
      DeclSpec spec;
      parseSpecifiers(spec);
      if (failed() || (spec.defines_type && !complain(spec.loc, "types may not be defined in a for range declaration")))
        return;
      NodeId element = unaryCXX(Tok::Star, nameVariable(*first, loc), loc);
      const Token *p = t;
      while (p->is(Tok::Amp) || p->is(Tok::AmpAmp))
        ++p;
      if (p->is(Tok::LBracket) && spec.type->isAuto()) {
        parseBindings(spec, element, &statements);
      } else {
        Declarator d;
        d.loc = t->loc;
        parseDeclarator(spec.type, d);
        Variable *v = failed() ? nullptr : declareVariableCXX(spec, d);
        if (!v)
          return;
        QualType variable_type = v->type;
        const Decl *outer = std::exchange(initialized_variable, v);
        if (containsAuto(variable_type))
          deduceInitialized(variable_type, {&element, 1}, false, InitKind::Copy, d.loc);
        NodeId value = failed() ? element : initialize(variable_type, element, InitKind::Copy, d.loc);
        if (!failed() && value != NodeId::None)
          value = fullExpression(value);
        initialized_variable = outer;
        if (failed())
          return;
        v->type = variable_type;
        statements.push_back(declareNode(v, value, d.loc));
      }
      if (!failed() && !at(Tok::Colon))
        fail(t->loc, "expected ':'");
      if (failed())
        return;
      t = after;
      next();
      statements.push_back(parseSubstatement(true));
    });
    --num_loops;
    out.push_back(labelled(statement(NodeKind::For, loc, NodeId::None, c, step, b), first_label));
    statement(NodeKind::ForScope, loc, NodeId(loop_scope));
  });
}

//===----------------------------------------------------------------------===//
// Structured bindings
//===----------------------------------------------------------------------===//

// auto [a, b] = x; behind the specifiers.
void Parser::parseStructuredBinding(DeclSpec &spec, std::vector<NodeId> *out) {
  Body *const outer = body;
  if (!out)
    body = &unit.globals;
  parseBindings(spec, NodeId::None, out);
  body = outer;
  expect(Tok::Semi);
}

// The object that is bound, or the reference to an element of a tuple.
Variable *Parser::createBinding(const DeclSpec &spec, QualType type, Identifier *name, SourceLoc loc, bool is_block) {
  if (is_block && spec.storage != Storage::Static && !spec.is_thread) {
    Variable *v = createLocal(type, name, loc);
    v->function = function;
    return v;
  }
  Variable *v = create<Variable>(DeclKind::Variable, loc, name, type);
  v->storage = spec.storage;
  v->tls = spec.is_thread ? TLSKind::GeneralDynamic : TLSKind::None;
  if (is_block) {
    v->function = function;
    v->local_number = nextLocalNumber(name);
    v->is_linkonce = function->is_linkonce;
  } else {
    v->linkage = isInternalVariable(spec, type, *names) ? Linkage::Internal : Linkage::External;
    v->attrs.visibility = v->linkage == Linkage::External ? visibility : 0;
    v->scope = names;
    setThread(*v, spec);
  }
  return v;
}

// Declares or defines what createBinding made.
void Parser::initializeBinding(Variable &v, NodeId value, std::vector<NodeId> *out) {
  // For constant expressions, too.
  v.init = value, v.body = body;
  if (v.is_local)
    return out->push_back(declareNode(&v, value, v.loc));
  defineStatic(v, v.loc, out);
}

// `value`: what is bound, or None if an initializer follows.
void Parser::parseBindings(DeclSpec &spec, NodeId value, std::vector<NodeId> *out) {
  const SourceLoc loc = t->loc;
  QualType type = spec.type;
  if (at(Tok::Amp) || at(Tok::AmpAmp)) {
    type = types.referenceTo(type, at(Tok::AmpAmp));
    next();
  }
  expect(Tok::LBracket);
  std::vector<std::pair<Identifier *, SourceLoc>> names_read;
  do {
    if (!at(Tok::Identifier))
      return fail(t->loc, "expected identifier");
    names_read.push_back({t->ident, t->loc});
    next();
    Attributes ignored;
    parseAttributes(ignored, AttributePlaces::OnBinding);
  } while (accept(Tok::Comma));
  expect(Tok::RBracket);
  if (failed())
    return;
  std::string name = "DC";
  for (const auto &[id, at] : names_read)
    name += std::to_string(id->name.size()) + std::string(id->name);
  Variable *object = createBinding(spec, type, specialName(name + "E"), loc, out);
  object->is_binding = true;
  bool is_direct = false;
  if (value == NodeId::None || !failed()) {
    const Decl *outer = std::exchange(initialized_variable, object);
    if (value == NodeId::None) {
      // auto [a, b](x) and {x}, too.
      const bool is_paren = at(Tok::LParen);
      is_direct = is_paren || at(Tok::LBrace);
      if (is_direct) {
        next();
        value = parseInitializerClause();
        expect(is_paren ? Tok::RParen : Tok::RBrace);
      } else {
        expect(Tok::Equal);
        value = failed() ? value : parseInitializerClause();
      }
      if (failed())
        return;
      value = resolveName(value);
    }
    // An array is copied, element by element.
    if (!failed() && type->isAuto() && typeOf(value)->isArray()) {
      type = types.qualified(typeOf(value), type.quals());
      value = copyOfPart(types.unqualified(type), value, node(value).isXValue(), loc, is_direct);
    } else {
      if (!failed())
        deduceInitialized(type, {&value, 1}, node(value).is(NodeKind::BracedList), InitKind::Copy, loc);
      if (!failed())
        value = initialize(type, value, InitKind::Copy, loc);
    }
    if (!failed())
      value = fullExpression(value);
    initialized_variable = outer;
  }
  if (failed())
    return;
  object->type = type;
  if (!out)
    object->linkage = isInternalVariable(spec, type, *names) ? Linkage::Internal : Linkage::External;
  initializeBinding(*object, value, out);
  bindParts(spec, *object, names_read, out);
}

void Parser::bindParts(const DeclSpec &spec, Variable &object,
                       std::span<const std::pair<Identifier *, SourceLoc>> parts, std::vector<NodeId> *out) {
  const SourceLoc loc = object.loc;
  const QualType type = object.type->isReference() ? object.type.element() : object.type;
  auto bind_part = [&](size_t i, NodeId alias) {
    if (failed())
      return;
    const Decl *const other = lookupInScope(parts[i].first);
    const bool is_repeated = other && isPlaceholder(*other);
    if (other && !isTypeLikeDecl(other) && !is_repeated)
      return fail(parts[i].second, "redefinition of '" + std::string(parts[i].first->name) + "'");
    Variable *v = createLocal(typeOf(alias), parts[i].first, parts[i].second);
    v->is_repeated = is_repeated;
    v->function = object.is_local ? function : nullptr;
    v->alias = alias;
    v->is_binding = true;
    v->body = body;
    out ? bind(v) : declare(v, *names);
  };
  auto check_count = [&](size_t count) {
    if (count != parts.size())
      fail(loc, "type '" + print(type) + "' decomposes into " + std::to_string(count) + " elements, but " +
                    std::to_string(parts.size()) + " names were provided");
    return !failed();
  };
  if (type->isArray()) {
    if (!check_count(type->count))
      return;
    for (size_t i = 0; i != parts.size(); ++i)
      bind_part(i, subscript(nameVariable(object, loc), constant(i, types.sizeType(), loc), loc));
    return;
  }
  if (!type->isRecord() || !requireComplete(type, loc)) {
    fail(loc, "cannot bind non-class, non-array type '" + print(type) + "'");
    return;
  }
  if (bindTuple(spec, object, type, parts, out))
    return;
  // All members are in the class or in one base.
  const Record *owner = type->record;
  while (owner->fields.empty()) {
    const Record *next_owner = nullptr;
    for (const BaseClass &b : owner->bases)
      if (!b.record->is_empty)
        next_owner = b.record;
    if (!next_owner)
      break;
    owner = next_owner;
  }
  std::vector<const Field *> fields;
  for (const Field *f : owner->fields)
    if (f->name)
      fields.push_back(f);
  if (!check_count(fields.size()))
    return;
  for (size_t i = 0; i != fields.size() && !failed(); ++i) {
    NodeId base = toBase(nameVariable(object, loc), *owner, loc);
    if (!failed() && checkAccess(*fields[i], loc))
      bind_part(i, memberOf(base, *fields[i], loc));
  }
}

//===----------------------------------------------------------------------===//
// Exceptions
//===----------------------------------------------------------------------===//

NodeId Parser::parseTry() {
  const SourceLoc loc = t->loc;
  next();
  if (!at(Tok::LBrace)) {
    fail(t->loc, "expected '{'");
    return errorNode(loc);
  }
  const uint32_t first_label = num_labels, outer_scope = std::exchange(try_scope, body->scopes.size());
  const uint32_t outer_region = region;
  protect();
  NodeId b = parseBlock();
  region = outer_region;
  try_scope = outer_scope;
  return failed() ? b : labelled(parseHandlers(b, loc, false), first_label);
}

// The catch clauses for `block`.
NodeId Parser::parseHandlers(NodeId tried, SourceLoc loc, bool is_structor, bool is_function) {
  if (!at(Tok::Catch))
    fail(t->loc, "expected 'catch'");
  std::vector<NodeId> handlers;
  // Where the one for all exceptions is.
  SourceLoc catch_all = 0;
  while (!failed() && at(Tok::Catch)) {
    const SourceLoc handler_loc = t->loc;
    if (catch_all && !complain(catch_all, "catch-all handler must come last"))
      break;
    next();
    expect(Tok::LParen);
    const uint32_t outer = scope;
    enterStatementScope();
    ScopeGuard guard(*this);
    protect();
    HandlerInfo info{NodeId::None, nullptr, NodeId::None, NodeId::None};
    QualType type = types.voidType();
    if (accept(Tok::Ellipsis)) {
      catch_all = handler_loc;
    } else {
      DeclSpec spec;
      spec.place = "a type specifier";
      parseSpecifiers(spec);
      Declarator d;
      d.loc = t->loc;
      if (!failed())
        parseDeclarator(spec.type, d, /*is_abstract_allowed=*/true);
      if (failed() || !rejectAlignas(spec.attrs, "cannot be applied to a 'catch' variable"))
        break;
      type = adjustParameter(d.type);
      const QualType caught = type->isReference() ? type.element() : type;
      if (caught->isVoid() || type->kind == TypeKind::RValueReference ||
          !requireComplete(caught, d.loc, "cannot catch incomplete type") ||
          (!type->isReference() && !checkConcrete(type, d.loc))) {
        fail(d.loc, type->isReference() ? "cannot catch exceptions by rvalue reference"
                                        : "cannot catch incomplete type 'void'");
        break;
      }
      Variable *v = createLocal(type, d.name, d.loc);
      v->function = function;
      info.variable = v;
      if (type->isRecord()) {
        // It is a copy.
        info.object = opaque(types.pointerTo(type.unqualified()), d.loc);
        info.init = fullExpression(convertCopy(type.unqualified(), dereference(info.object, d.loc), "catching", d.loc));
        if (failed())
          break;
        useDestructor(*type->record, d.loc, "variable of type");
      }
      if (d.name && is_function &&
          std::ranges::any_of(function->params, [&](const Variable *p) { return p->name == d.name; }) &&
          !complain(d.loc, "redefinition of '" + std::string(d.name->name) + "'"))
        break;
      if (d.name)
        bind(v);
    }
    expect(Tok::RParen);
    if (!at(Tok::LBrace))
      fail(t->loc, "expected '{'");
    if (failed())
      break;
    info.block = parseBlock(true);
    scope = outer;
    if (failed())
      break;
    NodeId h = add(NodeKind::Handler, type, handler_loc, NodeId(body->handlers.push(info)));
    handlers.push_back(h);
  }
  if (failed())
    return errorNode(loc);
  const uint32_t first = body->lists.extend(handlers.size());
  std::copy(handlers.begin(), handlers.end(), body->lists.begin() + first);
  NodeId s = statement(NodeKind::Try, loc, tried, NodeId(first), NodeId(handlers.size()));
  node(s).extra = is_structor;
  return s;
}

//===----------------------------------------------------------------------===//
// Return
//===----------------------------------------------------------------------===//

NodeId Parser::parseReturnCXX() {
  const SourceLoc loc = t->loc;
  next();
  NodeId e = NodeId::None;
  if (!at(Tok::Semi))
    e = parseInitializerClause();
  while (!failed() && at(Tok::Comma) && !node(e).is(NodeKind::BracedList)) {
    const SourceLoc comma = t->loc;
    next();
    e = commaCXX(e, parseAssignment(), comma);
  }
  expect(Tok::Semi);
  if (failed())
    return errorNode(loc);
  return returnValue(e, loc);
}

NodeId Parser::returnValue(NodeId e, SourceLoc loc) {
  Function &f = *function;
  const Variable *v = e == NodeId::None ? nullptr : movableVariable(e);
  if (containsAuto(result_pattern) && is_discarded)
    return statement(NodeKind::Null, loc);
  if (containsAuto(result_pattern)) {
    QualType type = result_pattern;
    if (e == NodeId::None || typeOf(e)->isVoid())
      type = type->isAuto() ? types.voidType()
                            : (fail(loc, "cannot deduce the return type from an omitted expression"), type);
    else if (node(e).is(NodeKind::BracedList))
      fail(loc, "cannot deduce return type from initializer list");
    else
      type = deduceAuto(type, e, loc);
    if (failed())
      return errorNode(loc);
    if (containsAuto(f.type.element()))
      setResultType(f, type);
    else if (!isSame(f.type.element(), type->isRecord() ? type : type.unqualified())) {
      fail(loc, "'auto' in return type deduced as '" + print(type) + "' here but deduced as '" +
                    print(f.type.element()) + "' in earlier return statement");
      return errorNode(loc);
    }
  }
  const QualType type = f.type.element();
  if (f.attrs.is_noreturn) {
  } else if (type->isVoid() && e != NodeId::None && !typeOf(e)->isVoid()) {
    fail(loc, f.function_kind == FunctionKind::Constructor
                  ? "constructor '" + std::string(f.parent->name->name) + "' should not return a value"
              : f.function_kind == FunctionKind::Destructor
                  ? "destructor '~" + std::string(f.parent->name->name) + "' should not return a value"
                  : "void function '" + nameOf(f) + "' should not return a value");
    return errorNode(loc);
  }
  if (e == NodeId::None) {
    if (!type->isVoid()) {
      fail(loc, "non-void function '" + nameOf(f) + "' should return a value");
      return errorNode(loc);
    }
    return statement(NodeKind::Return, loc);
  }
  if (type->isVoid())
    return statement(NodeKind::Return, loc, fullExpression(e));
  if (!type->isReference() && !requireComplete(type, loc))
    return errorNode(loc);
  const bool is_result = v && !v->is_parameter && !v->type->isReference() && type->isRecord() && v->type->isRecord() &&
                         v->type->record == type->record && !v->attrs.align && node(e).is(NodeKind::DeclRef);
  if (v && (type->isRecord() || type->kind == TypeKind::RValueReference || v->type->isRecord()))
    e = moveIfPossible(type, e, loc);
  if (!node(e).is(NodeKind::BracedList) || !type->isReference())
    e = convertCopy(type, e, "returning", loc);
  else
    e = bindReference(type, e, loc);
  if (failed())
    return errorNode(loc);
  if (type->isReference() && options.lang.standard >= LangOptions::CXX26 && refersToTemporary(e) &&
      !complain(loc, "returning reference to local temporary object"))
    return errorNode(loc);
  if (type->isRecord())
    useDestructor(*type->record, loc);
  e = fullExpression(e);
  NodeId s = statement(NodeKind::Return, loc, e);
  returned.push_back({s, scope, is_result ? v : nullptr});
  return s;
}

//===----------------------------------------------------------------------===//
// Types of expressions
//===----------------------------------------------------------------------===//

QualType Parser::parseDecltype() {
  const SourceLoc loc = t->loc;
  // Reading a declaration of a name can fail, which moves the parser.
  if (const Token *const start = t, *const after = afterBracket(t + 1); isDependent(start, after) && !failed()) {
    t = after;
    return types.dependentTokens(encodedText(start, after));
  }
  next();
  expect(Tok::LParen);
  if (at(Tok::Auto) && peek().is(Tok::RParen)) {
    next(), next();
    return types.get(TypeKind::DecltypeAuto);
  }
  QualType type;
  // The parameter of a template can stand for a constant object.
  if (const Decl *d = at(Tok::Identifier) && peek().is(Tok::RParen) ? lookup(t->ident) : nullptr;
      d && targetOf(const_cast<Decl *>(d))->kind == DeclKind::Value) {
    next(), next();
    return static_cast<const ValueDecl *>(targetOf(const_cast<Decl *>(d)))->arg.type;
  }
  // Its value has no qualifiers, but decltype(this) has.
  QualType own = at(Tok::This) && peek().is(Tok::RParen) ? thisTypeIn(*this) : QualType();
  for (const Capture &c : isInLambda() ? currentCaptures() : std::span<const Capture>())
    if (c.is_this && own)
      own = c.field->type;
  const unsigned this_quals = own && own->isPointer() ? own.quals() & QualType::Restrict : 0;
  // Names of arrays; the literals that they are here are not.
  const bool is_function_name =
      (at(Tok::FuncName) || at(Tok::FunctionName) || at(Tok::PrettyFunction)) && peek().is(Tok::RParen);
  {
    const UnevaluatedGuard guard(*this);
    const bool outer_end = std::exchange(is_greater_end, false);
    const uint32_t start = body->nodes.size();
    NodeId e = parseExpression();
    type = failed() ? types.intType() : decltypeOf(e);
    checkTemporaries(start, e);
    is_greater_end = outer_end;
  }
  if (!at(Tok::RParen))
    fail(loc, "expected ')' after the operand of decltype");
  else
    next();
  return failed() ? types.intType() : is_function_name ? type.element() : type.with(this_quals);
}

void Parser::bindParameter(Variable *p) {
  if (!p->name)
    return;
  if (lookupInScope(p->name))
    return fail(p->loc, "redefinition of parameter '" + std::string(p->name->name) + "'");
  bind(p);
}
