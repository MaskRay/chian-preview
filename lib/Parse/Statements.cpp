//===- Statements.cpp - Blocks, loops, switches, assembler ----------------===//
#include "Parse/Parser.h"

using namespace lamvil;
using namespace lamvil::hir;

NodeId Parser::statement(NodeKind kind, SourceLoc loc, NodeId a, NodeId b, NodeId c, NodeId d) {
  return add(kind, types.voidType(), loc, a, b, c, d);
}

NodeId Parser::block(std::span<const NodeId> statements, uint32_t scope, SourceLoc loc) {
  uint32_t first = body->lists.extend(statements.size());
  std::copy(statements.begin(), statements.end(), body->lists.begin() + first);
  return statement(NodeKind::Block, loc, NodeId(scope), NodeId(first), NodeId(statements.size()));
}

uint32_t Parser::enterStatementScope() { return scope = body->scopes.push({scope, body->scopes[scope].depth + 1}); }

// From here to the end of the scope no jump may lead in from outside.
void Parser::protect() {
  if (regions.empty())
    regions.push_back(0);
  regions.push_back(region);
  region = regions.size() - 1;
}

void Parser::checkJumps() {
  for (const Jump &j : jumps) {
    uint32_t r = j.region;
    while (r > j.label->region)
      r = regions[r];
    if (j.label->is_defined && r != j.label->region &&
        !complain(j.loc, "cannot jump from this goto statement to its label"))
      return;
  }
}

NodeId Parser::parseBlock(bool is_controlled) {
  const SourceLoc loc = t->loc;
  const uint32_t outer = scope, inner = enterStatementScope();
  ScopeGuard guard(*this);
  const uint16_t outer_depth = std::exchange(controlled_depth, is_controlled ? depth() : 0);
  NodeId result = parseBlockItems(loc, inner, nullptr);
  controlled_depth = outer_depth;
  scope = outer;
  return result;
}

NodeId Parser::parseBlockItems(SourceLoc loc, uint32_t scope_of_block, NodeId *value) {
  expect(Tok::LBrace);
  std::vector<NodeId> statements;
  const size_t num_outer_labels = local_labels.size();
  const uint32_t first_label = num_labels;
  if (at(Tok::Label))
    parseLocalLabels();
  while (!failed() && !at(Tok::RBrace)) {
    if (at(Tok::Eof)) {
      fail(t->loc, "expected '}'");
      break;
    }
    if (at(Tok::PragmaBegin)) {
      parsePragma();
      continue;
    }
    // __extension__ may begin both.
    const Token *start = t;
    Recovery recovery(*this);
    while (start->is(Tok::Extension))
      ++start;
    if (isDeclarationStart(*start) && !(start->is(Tok::Identifier) && start[1].is(Tok::Colon))) {
      parseLocalDeclaration(statements);
      if (failed())
        recovery.recover();
      if (value)
        *value = NodeId::None;
      continue;
    }
    wants_value = value;
    NodeId s = parseStatement();
    if (failed()) {
      if (recovery.recover())
        continue;
      break;
    }
    flushSizes(statements);
    if (value && at(Tok::RBrace)) {
      // The last statement is the value if it is an expression, also behind labels.
      if (isExpression(node(s).kind)) {
        *value = s;
        break;
      }
      if (node(s).is(NodeKind::LabelStatement) && isExpression(node(node(s).a).kind)) {
        *value = std::exchange(node(s).a, statement(NodeKind::Null, node(s).loc));
      }
    }
    statements.push_back(s);
  }
  // They are not visible outside, but the function has to check them.
  labels.insert(labels.end(), local_labels.begin() + num_outer_labels, local_labels.end());
  for (size_t i = labels.size() - (local_labels.size() - num_outer_labels); i != labels.size(); ++i)
    labels[i].first = nullptr;
  local_labels.resize(num_outer_labels);
  NodeId result = block(statements, scope_of_block, loc);
  if (num_labels != first_label)
    node(result).flags |= Node::HasLabel;
  expect(Tok::RBrace);
  return result;
}

void Parser::parseLocalLabels() {
  while (accept(Tok::Label)) {
    do {
      if (!at(Tok::Identifier))
        return fail(t->loc, "expected the name of a label");
      local_labels.push_back({t->ident, create<Label>(DeclKind::Label, t->loc, t->ident, {})});
      next();
    } while (accept(Tok::Comma));
    expect(Tok::Semi);
  }
}

Label *Parser::labelNamed(Identifier *name, SourceLoc loc, bool is_use) {
  auto find = [&]() -> Label * {
    for (size_t i = local_labels.size(); i--;)
      if (local_labels[i].first == name)
        return local_labels[i].second;
    for (auto [id, label] : labels)
      if (id == name)
        return label;
    labels.push_back({name, create<Label>(DeclKind::Label, loc, name, {})});
    return labels.back().second;
  };
  Label *label = find();
  label->is_used |= is_use;
  return label;
}

NodeId Parser::parseCondition() {
  expect(Tok::LParen);
  NodeId e = parseExpression();
  expect(Tok::RParen);
  if (failed())
    return errorNode(t->loc);
  return withSizes(is_cxx ? fullExpression(condition(e)) : condition(e), 0);
}

NodeId Parser::parseStatement() {
  const Token *const start = t;
  const SourceLoc loc = t->loc;
  const bool is_value_wanted = std::exchange(wants_value, false);
  if (is_cxx)
    switch (t->kind) {
    case Tok::If:
      return parseIfCXX();
    case Tok::Switch:
      return parseSwitchCXX();
    case Tok::While:
      return parseWhileCXX();
    case Tok::For:
      return parseForCXX();
    case Tok::Return:
      return parseReturnCXX();
    case Tok::Try:
      return parseTry();
    case Tok::CoReturn:
      unsupported(loc, "coroutine");
      return errorNode(loc);
    default:
      break;
    }
  std::optional<ScopeGuard> guard;
  if (at(Tok::If) || at(Tok::Switch) || at(Tok::While) || at(Tok::Do))
    guard.emplace(*this);
  switch (t->kind) {
  case Tok::LBrace:
    return parseBlock();
  case Tok::Semi:
    next();
    return statement(NodeKind::Null, loc);
  case Tok::If:
    return parseIf();
  case Tok::Switch:
    return parseSwitch();
  case Tok::Case:
  case Tok::Default:
    return parseCase();
  case Tok::While: {
    next();
    const uint32_t first_label = num_labels;
    NodeId c = parseCondition();
    ++num_loops;
    NodeId b = failed() ? c : parseStatement();
    --num_loops;
    NodeId s = statement(NodeKind::While, loc, c, b);
    if (num_labels != first_label)
      node(s).flags |= Node::HasLabel;
    return s;
  }
  case Tok::Do: {
    next();
    const uint32_t first_label = num_labels;
    ++num_loops;
    NodeId b = parseSubstatement();
    --num_loops;
    if (failed())
      return b;
    if (!accept(Tok::While)) {
      fail(t->loc, "expected 'while' after the body of 'do'");
      return b;
    }
    NodeId c = parseCondition();
    expect(Tok::Semi);
    NodeId s = statement(NodeKind::Do, loc, b, c);
    if (num_labels != first_label)
      node(s).flags |= Node::HasLabel;
    return s;
  }
  case Tok::For:
    return parseFor();
  case Tok::Goto:
    return parseGoto();
  case Tok::Break:
  case Tok::Continue: {
    const bool is_break = at(Tok::Break);
    next();
    if (!num_loops && !(is_break && !switches.empty()))
      fail(loc, is_break ? "'break' statement not in loop or switch statement"
                         : "'continue' statement not in loop statement");
    expect(Tok::Semi);
    return statement(is_break ? NodeKind::Break : NodeKind::Continue, loc);
  }
  case Tok::Return:
    return parseReturn();
  case Tok::Asm:
    return parseAsm();
  case Tok::Attribute: {
    // __attribute__((fallthrough)); or attributes of a declaration.
    Attributes a;
    parseAttributes(a, afterAttributes(t)->is(Tok::Semi) ? AttributePlaces::OnStmt : 0);
    if (at(Tok::Semi)) {
      next();
      NodeId s = statement(NodeKind::Null, loc);
      node(s).extra = a.fallthrough;
      if (a.fallthrough && !checkFallthrough(start))
        return errorNode(loc);
      return s;
    }
    return parseStatement();
  }
  case Tok::LBracket: {
    // Otherwise a lambda.
    if (!atAttribute())
      return parseExpressionStatement(is_value_wanted);
    Attributes a;
    const Token *const after = afterAttributes(t);
    parseAttributes(a, isDeclarationStart(*after) || after->is(Tok::Asm)       ? 0
                       : after->is(Tok::Identifier) && after[1].is(Tok::Colon) ? AttributePlaces::OnLabel
                                                                               : AttributePlaces::OnStmt);
    if (a.fallthrough && !at(Tok::Semi) &&
        !complain(loc, isDeclarationStart(*t) ? "'fallthrough' attribute cannot be applied to a declaration"
                                              : "'fallthrough' attribute only applies to empty statements"))
      return errorNode(loc);
    NodeId s = parseStatement();
    if (a.fallthrough && !failed() && node(s).is(NodeKind::Null)) {
      node(s).extra = 1;
      if (!checkFallthrough(start))
        return errorNode(loc);
    }
    return s;
  }
  case Tok::PragmaBegin:
    parsePragma();
    return parseStatement();
  case Tok::Identifier:
    if (peek().is(Tok::Colon)) {
      Label *label = labelNamed(t->ident, loc, /*is_use=*/false);
      if (label->is_defined)
        fail(loc, "redefinition of label '" + std::string(t->ident->name) + "'");
      next(), next();
      label->is_defined = true;
      label->loc = loc;
      label->scope = scope;
      label->region = region;
      ++num_labels;
      const NodeId s = parseLabeled(loc);
      NodeId r = add(NodeKind::LabelStatement, types.voidType(), loc, s);
      node(r).decl = label;
      node(r).flags |= Node::HasLabel;
      return r;
    }
    [[fallthrough]];
  default:
    return parseExpressionStatement(is_value_wanted);
  }
}

// Behind [[fallthrough]]; where only a label of the same switch may follow. Not all ways out of a block are looked at.
bool Parser::checkFallthrough(const Token *start) {
  const SourceLoc loc = start->loc;
  if (switches.empty())
    return complain(loc, "fallthrough annotation is outside switch statement");
  // Before the first label it is never reached, and the checker of templates does not know the labels. The end of a
  // switch may be in front of a label of the one around it.
  if (switches.back().first_case == NodeId::None || (switches.size() > 1 && t + 1 == switches.back().end))
    return true;
  // The body of a loop goes on with the loop.
  const Token *before = start - 1;
  for (int depth = 0; before->is(Tok::RParen) || depth; --before)
    if (depth += before->is(Tok::RParen) - before->is(Tok::LParen); !depth) {
      if (before[-1].is(Tok::While) || before[-1].is(Tok::For))
        return complain(loc, "fallthrough annotation does not directly precede switch label");
      break;
    }
  const Token *p = t;
  while (p->is(Tok::RBrace) && p + 1 != switches.back().end)
    ++p;
  if (p != t ? !p->is(Tok::RBrace)
             : p->is(Tok::Case) || p->is(Tok::Default) || p->is(Tok::Else) || p->is(Tok::Attribute) ||
                   p->is(Tok::LBracket) || p->is(Tok::PragmaBegin) || (p->is(Tok::Identifier) && p[1].is(Tok::Colon)))
    return true;
  return complain(loc, "fallthrough annotation does not directly precede switch label");
}

NodeId Parser::parseExpressionStatement(bool is_value_wanted) {
  const SourceLoc loc = t->loc;
  NodeId e = parseExpression();
  expect(Tok::Semi);
  if (!is_cxx || failed())
    return e;
  if (is_value_wanted && at(Tok::RBrace))
    return fullExpression(typeOf(e)->isRecord() && node(e).isLValue()
                              ? convertCopy(typeOf(e).unqualified(), e, "copying", loc)
                              : rvalue(e));
  return fullExpression(toVoid(e));
}

NodeId Parser::parseIf() {
  const SourceLoc loc = t->loc;
  const uint32_t first_label = num_labels;
  next();
  accept(Tok::Constexpr);
  NodeId c = parseCondition();
  if (failed())
    return c;
  NodeId a = parseStatement(), b = NodeId::None;
  if (!failed() && accept(Tok::Else))
    b = parseStatement();
  NodeId s = statement(NodeKind::If, loc, c, a, b);
  if (num_labels != first_label)
    node(s).flags |= Node::HasLabel;
  return s;
}

NodeId Parser::parseSwitch() {
  const SourceLoc loc = t->loc;
  const uint32_t first_label = num_labels;
  next();
  expect(Tok::LParen);
  NodeId c = rvalue(parseExpression());
  expect(Tok::RParen);
  if (failed())
    return c;
  if (!typeOf(c)->isInteger()) {
    fail(loc, "statement requires expression of integer type ('" + print(typeOf(c)) + "' invalid)");
    return c;
  }
  c = withSizes(promote(c), 0);
  switches.push_back({typeOf(c), {}, NodeId::None, NodeId::None, false, region, afterStatement(t)});
  NodeId b = parseStatement();
  checkCases();
  NodeId s = statement(NodeKind::Switch, loc, c, b, switches.back().first_case);
  switches.pop_back();
  if (num_labels != first_label)
    node(s).flags |= Node::HasLabel;
  return s;
}

static std::string decimal(__int128 v) { return v > 0 ? std::to_string(uint64_t(v)) : std::to_string(int64_t(v)); }

// Reports values of the innermost switch that come twice.
void Parser::checkCases() {
  struct Range {
    __int128 low, high;
    SourceLoc loc;
  };
  std::vector<Range> ranges;
  for (NodeId i = switches.back().first_case; i != NodeId::None && !failed(); i = node(i).d) {
    const Node &n = node(i);
    __int128 low = 0, high = 0;
    if (n.b == NodeId::None || !constantInteger(n.b, low))
      continue;
    high = low;
    if (n.c != NodeId::None && !constantInteger(n.c, high))
      continue;
    if (low <= high)
      ranges.push_back({low, high, n.loc});
  }
  std::ranges::sort(ranges, {}, &Range::low);
  const Range *last = nullptr;
  for (const Range &r : ranges) {
    // Of a value and a range, the range is reported.
    const bool is_range = r.low != r.high, was_range = last && last->low != last->high;
    if (last && r.low <= last->high &&
        !complain(is_range == was_range ? std::max(r.loc, last->loc)
                  : is_range            ? r.loc
                                        : last->loc,
                  "duplicate case value '" + decimal(r.low) + "'"))
      return;
    if (!last || r.high > last->high)
      last = &r;
  }
}

NodeId Parser::parseCaseValue() {
  const SourceLoc loc = t->loc;
  const QualType type = switches.back().type, to = switches.back().condition_type;
  __int128 value = 0;
  if (!is_cxx)
    return parseConstant(value, "case value") ? constant(value, type, loc) : errorNode(loc);
  // A converted constant expression.
  NodeId e = parseConditionalExpression();
  if (!failed() && typeOf(e)->isRecord())
    e = contextualInteger(e);
  if (failed())
    return errorNode(loc);
  const QualType from = typeOf(e);
  const bool is_scoped = (from->isEnum() && from->enumeration->is_scoped) || to->isEnum();
  if (from->isReal() && !from->isInteger())
    fail(loc, "conversion from '" + print(from) + "' to '" + print(to) +
                  "' is not allowed in a converted constant expression");
  else if (!from->isInteger() || (is_scoped && !isSame(from.unqualified(), to.unqualified())))
    fail(loc, "value of type '" + print(from) + "' is not implicitly convertible to '" + print(to) + "'");
  else if (!constantInteger(e, value))
    fail(loc, "case value is not a constant expression");
  const NodeId result = constant(value, type, loc);
  __int128 converted = 0;
  if (!failed() && options.lang.standard >= LangOptions::CXX11 && !options.narrowing &&
      constantInteger(result, converted) && converted != value)
    complain(loc,
             "case value evaluates to " + decimal(value) + ", which cannot be narrowed to type '" + print(to) + "'");
  return result;
}

NodeId Parser::parseCase() {
  const SourceLoc loc = t->loc;
  const bool is_default = at(Tok::Default);
  next();
  if (switches.empty()) {
    fail(loc, is_default ? "'default' statement not in switch statement" : "'case' statement not in switch statement");
    return errorNode(loc);
  }
  if (region != switches.back().region && !complain(loc, "cannot jump from switch statement to this case label"))
    return errorNode(loc);
  NodeId low = NodeId::None, high = NodeId::None;
  if (is_default) {
    if (std::exchange(switches.back().has_default, true))
      fail(loc, "multiple default labels in one switch");
  } else {
    low = parseCaseValue();
    if (!failed() && accept(Tok::Ellipsis))
      high = parseCaseValue();
    if (failed())
      return errorNode(loc);
  }
  expect(Tok::Colon);
  ++num_labels;
  NodeId s = add(NodeKind::Case, types.voidType(), loc, NodeId::None, low, high, NodeId::None);
  if (switches.back().last_case == NodeId::None)
    switches.back().first_case = s;
  else
    node(switches.back().last_case).d = s;
  switches.back().last_case = s;
  const NodeId sub = parseLabeled(loc);
  node(s).a = sub;
  node(s).flags |= Node::HasLabel;
  return s;
}

const Token *Parser::afterAttributes(const Token *p) {
  while (p->is(Tok::Attribute) || (p->is(Tok::LBracket) && p[1].is(Tok::LBracket)))
    p = afterBracket(p->is(Tok::Attribute) ? p + 1 : p);
  return p;
}

// Behind a label. C23 allows a declaration or nothing there, and clang does before.
NodeId Parser::parseLabeled(SourceLoc loc) {
  const Token *const after = afterAttributes(t);
  // __attribute__ in front of a semicolon belongs to the label.
  const bool is_of_label = after->is(Tok::RBrace) || (at(Tok::Attribute) && after->is(Tok::Semi));
  if (!is_of_label && !isDeclarationStart(*after))
    return parseStatement();
  if (is_of_label) {
    Attributes ignored;
    parseAttributes(ignored, AttributePlaces::OnLabel);
  }
  return statement(NodeKind::Null, loc);
}

NodeId Parser::parseFor() {
  const SourceLoc loc = t->loc;
  const uint32_t first_label = num_labels, outer = scope, inner = enterStatementScope();
  ScopeGuard guard(*this);
  next();
  expect(Tok::LParen);
  NodeId init = NodeId::None, c = NodeId::None, step = NodeId::None;
  std::vector<NodeId> statements;
  if (isDeclarationStart(*t)) {
    parseLocalDeclaration(statements);
  } else {
    if (!at(Tok::Semi))
      statements.push_back(toVoid(parseExpression()));
    expect(Tok::Semi);
  }
  if (failed())
    return errorNode(loc);
  if (!statements.empty())
    init = statements.size() == 1 ? statements[0] : block(statements, inner, loc);
  if (!at(Tok::Semi))
    c = withSizes(condition(parseExpression()), 0);
  expect(Tok::Semi);
  if (!failed() && !at(Tok::RParen))
    step = withSizes(toVoid(parseExpression()), 0);
  expect(Tok::RParen);
  if (failed())
    return errorNode(loc);
  ++num_loops;
  NodeId b = parseStatement();
  --num_loops;
  scope = outer;
  NodeId s = statement(NodeKind::For, loc, init, c, step, b);
  if (num_labels != first_label)
    node(s).flags |= Node::HasLabel;
  statement(NodeKind::ForScope, loc, NodeId(inner));
  return s;
}

NodeId Parser::parseGoto() {
  const SourceLoc loc = t->loc;
  next();
  if (accept(Tok::Star)) {
    NodeId e = rvalue(parseExpression());
    expect(Tok::Semi);
    if (!failed())
      e = convert(e, types.pointerTo(types.voidType()), "a computed goto needs");
    body->has_computed_goto = true;
    return statement(NodeKind::IndirectGoto, loc, e);
  }
  if (!at(Tok::Identifier)) {
    fail(t->loc, "expected the name of a label");
    return errorNode(loc);
  }
  Label *label = labelNamed(t->ident, t->loc);
  next();
  expect(Tok::Semi);
  jumps.push_back({label, region, loc});
  NodeId s = statement(NodeKind::Goto, loc);
  node(s).decl = label;
  return s;
}

NodeId Parser::parseReturn() {
  const SourceLoc loc = t->loc;
  next();
  NodeId e = NodeId::None;
  QualType type = function->type.element();
  if (!at(Tok::Semi)) {
    e = parseExpression();
    if (failed())
      return e;
    if (type->isVoid()) {
      if (!typeOf(e)->isVoid()) {
        fail(loc, "void function '" + std::string(function->name->name) + "' should not return a value");
        return e;
      }
    } else {
      e = convert(e, type, "returning from a function with result type");
    }
    e = withSizes(e, 0);
  } else if (!type->isVoid() && !options.implicit_functions) {
    fail(loc, "non-void function '" + std::string(function->name->name) + "' should return a value");
  }
  expect(Tok::Semi);
  return statement(NodeKind::Return, loc, e);
}

//===----------------------------------------------------------------------===//
// Assembler
//===----------------------------------------------------------------------===//

void Parser::parseAsmOperands(std::vector<AsmOperand> &operands, bool is_output) {
  while (!failed() && !at(Tok::Colon) && !at(Tok::ColonColon) && !at(Tok::RParen)) {
    AsmOperand o{};
    if (accept(Tok::LBracket)) {
      if (!at(Tok::Identifier))
        return fail(t->loc, "expected the name of an operand");
      o.name = t->ident->name;
      next();
      expect(Tok::RBracket);
    }
    o.constraint = parseStringText();
    expect(Tok::LParen);
    NodeId e = parseExpression();
    expect(Tok::RParen);
    if (failed())
      return;
    // An operand in memory is an object.
    const bool is_memory = o.constraint.find_first_of("rqQRabcdSDAxXgi0123456789[nIJKLMNOeZstuf") == o.constraint.npos;
    __int128 value;
    if (is_output) {
      // An array can be in memory.
      if (!(typeOf(e)->isArray() && node(e).isLValue()) && !checkAssignable(e, locOf(e)))
        return;
    } else if (o.constraint.find_first_of("inIJKLMNOeZg") != o.constraint.npos && typeOf(e)->isInteger() &&
               constantInteger(e, value)) {
      e = constant(value, typeOf(e), locOf(e));
    } else if (!is_memory || !node(e).isLValue()) {
      e = rvalue(e);
    }
    o.value = e;
    operands.push_back(o);
    if (!accept(Tok::Comma))
      break;
  }
}

NodeId Parser::parseAsm() {
  const SourceLoc loc = t->loc;
  next();
  AsmStatement s{};
  for (;; next()) {
    if (at(Tok::Volatile))
      s.is_volatile = true;
    else if (at(Tok::Goto))
      s.is_goto = true;
    else if (!at(Tok::Inline))
      break;
  }
  expect(Tok::LParen);
  s.text = parseStringText();
  std::vector<AsmOperand> outputs, inputs;
  std::vector<std::string_view> clobbers;
  // "::" is one token in C23 and in C++.
  unsigned section = 0;
  while (!failed() && (at(Tok::Colon) || at(Tok::ColonColon))) {
    section += at(Tok::ColonColon) ? 2 : 1;
    next();
    if (section == 1)
      parseAsmOperands(outputs, true);
    else if (section == 2)
      parseAsmOperands(inputs, false);
    else if (section == 3)
      while (!failed() && at(Tok::String)) {
        clobbers.push_back(parseStringText());
        if (!accept(Tok::Comma))
          break;
      }
    else
      while (!failed() && at(Tok::Identifier)) {
        labelNamed(t->ident, t->loc);
        next();
        if (!accept(Tok::Comma))
          break;
      }
  }
  expect(Tok::RParen);
  expect(Tok::Semi);
  if (failed())
    return errorNode(loc);
  // Without outputs it is there for its effects.
  s.is_volatile |= outputs.empty();
  s.is_basic = !section;
  s.outputs = arena.copy(std::span<const AsmOperand>(outputs));
  s.inputs = arena.copy(std::span<const AsmOperand>(inputs));
  s.clobbers = arena.copy(std::span<const std::string_view>(clobbers));
  return statement(NodeKind::Asm, loc, NodeId(body->assembly.push(s)));
}
