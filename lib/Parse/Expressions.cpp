//===- Expressions.cpp - The grammar of expressions -----------------------===//
#include "Parse/Parser.h"

using namespace lamvil;
using namespace lamvil::hir;

BinaryOperator Parser::operatorInfo(Tok k) {
  switch (k) {
  case Tok::DotStar:
  case Tok::ArrowStar:
    return {12, NodeKind::MemberAccess};
  case Tok::Star:
    return {11, NodeKind::Mul};
  case Tok::Slash:
    return {11, NodeKind::Div};
  case Tok::Percent:
    return {11, NodeKind::Rem};
  case Tok::Plus:
    return {10, NodeKind::Add};
  case Tok::Minus:
    return {10, NodeKind::Sub};
  case Tok::LessLess:
    return {9, NodeKind::Shl};
  case Tok::GreaterGreater:
    return {9, NodeKind::Shr};
  case Tok::Spaceship:
    return {8, NodeKind::ThreeWay};
  case Tok::Less:
    return {7, NodeKind::Less};
  case Tok::Greater:
    return {7, NodeKind::Greater};
  case Tok::LessEqual:
    return {7, NodeKind::LessEqual};
  case Tok::GreaterEqual:
    return {7, NodeKind::GreaterEqual};
  case Tok::EqualEqual:
    return {6, NodeKind::Equal};
  case Tok::ExclaimEqual:
    return {6, NodeKind::NotEqual};
  case Tok::Amp:
    return {5, NodeKind::And};
  case Tok::Caret:
    return {4, NodeKind::Xor};
  case Tok::Pipe:
    return {3, NodeKind::Or};
  case Tok::AmpAmp:
    return {2, NodeKind::LogicalAnd};
  case Tok::PipePipe:
    return {1, NodeKind::LogicalOr};
  default:
    return {0, NodeKind::Null};
  }
}

// The operator of a compound assignment; Null if `k` is none.
NodeKind Parser::assignmentOperator(Tok k) {
  switch (k) {
  case Tok::StarEqual:
    return NodeKind::Mul;
  case Tok::SlashEqual:
    return NodeKind::Div;
  case Tok::PercentEqual:
    return NodeKind::Rem;
  case Tok::PlusEqual:
    return NodeKind::Add;
  case Tok::MinusEqual:
    return NodeKind::Sub;
  case Tok::LessLessEqual:
    return NodeKind::Shl;
  case Tok::GreaterGreaterEqual:
    return NodeKind::Shr;
  case Tok::AmpEqual:
    return NodeKind::And;
  case Tok::CaretEqual:
    return NodeKind::Xor;
  case Tok::PipeEqual:
    return NodeKind::Or;
  default:
    return NodeKind::Null;
  }
}

NodeId Parser::parseExpression() {
  NodeId e = parseAssignment();
  while (at(Tok::Comma)) {
    SourceLoc loc = t->loc;
    next();
    if (is_cxx) {
      e = commaCXX(e, parseAssignment(), loc);
      continue;
    }
    NodeId right = rvalue(parseAssignment());
    e = add(NodeKind::Comma, typeOf(right), loc, toVoid(e), right);
  }
  return e;
}

// Behind the condition, if there is a question mark.
NodeId Parser::parseConditional(NodeId e) {
  const SourceLoc loc = t->loc;
  if (!accept(Tok::Question))
    return e;
  if (accept(Tok::Colon))
    return is_cxx ? conditionalOrObject(e, parseAssignment(), loc) : conditionalOrValue(e, parseAssignment(), loc);
  const bool outer_end = std::exchange(is_greater_end, false);
  NodeId a = parseExpression();
  is_greater_end = outer_end;
  expect(Tok::Colon);
  NodeId b = parseAssignment();
  if (failed())
    return errorNode(loc);
  // Only the assignment has a lower precedence, and it needs an object on its left.
  return is_cxx ? conditionalCXX(e, a, b, loc) : conditional(e, a, b, loc);
}

NodeId Parser::parseConditionalExpression() { return parseConditional(parseBinary(1)); }

NodeId Parser::parseAssignment() {
  if (at(Tok::Throw))
    return parseThrow();
  NodeId e = parseBinary(1);
  const SourceLoc loc = t->loc;
  if (at(Tok::Question))
    return parseConditional(e);
  if (at(Tok::Equal)) {
    next();
    if (is_cxx)
      return assignCXX(e, parseInitializerClause(), loc);
    return assign(e, parseAssignment(), loc);
  }
  if (NodeKind op = assignmentOperator(t->kind); op != NodeKind::Null) {
    const Tok k = t->kind;
    next();
    if (is_cxx)
      return compoundAssignCXX(k, e, parseInitializerClause(), loc);
    return compoundAssign(op, e, parseAssignment(), loc);
  }
  return e;
}

NodeId Parser::parseBinary(unsigned min_precedence) {
  NodeId left = parseCast();
  for (;;) {
    const Tok k = t->kind;
    const BinaryOperator op = operatorInfo(k);
    if (op.precedence < min_precedence || !op.precedence)
      return left;
    if (is_greater_end && (k == Tok::Greater || k == Tok::GreaterGreater))
      return left;
    SourceLoc loc = t->loc;
    next();
    // Nothing is evaluated behind "false &&", but templates want to know that it could be.
    NodeId right = parseBinary(op.precedence + 1);
    if (failed())
      return left;
    left = is_cxx ? binaryOperator(k, left, right, loc) : binary(op.kind, left, right, loc);
  }
}

NodeId Parser::withSizes(NodeId e, size_t first) {
  if (pending_sizes.size() == first)
    return e;
  NodeId value = rvalue(e);
  for (size_t i = pending_sizes.size(); i-- != first;)
    value = add(NodeKind::Comma, typeOf(value), locOf(value), pending_sizes[i], value);
  pending_sizes.resize(first);
  return value;
}

NodeId Parser::parseCast() {
  if (!at(Tok::LParen) || !(is_cxx ? isCastAt() : isTypeName(peek())))
    return parseUnary();
  const SourceLoc loc = t->loc;
  next();
  size_t first_size = pending_sizes.size();
  const bool outer_end = std::exchange(is_greater_end, false);
  QualType type = parseTypeName();
  is_greater_end = outer_end;
  expect(Tok::RParen);
  if (at(Tok::LBrace)) {
    if (is_cxx)
      return parsePostfix(objectOf(parseConstruction(type, loc), loc));
    return parsePostfix(parseCompoundLiteral(type, loc));
  }
  NodeId e = parseCast();
  if (failed())
    return e;
  if (is_cxx)
    return castCXX(e, type, loc);
  return withSizes(explicitCast(e, type, loc), first_size);
}

NodeId Parser::parseUnary() {
  const Tok op = t->kind;
  const SourceLoc loc = t->loc;
  switch (op) {
  case Tok::Amp:
  case Tok::Star:
  case Tok::Plus:
  case Tok::Minus:
  case Tok::Tilde:
  case Tok::Exclaim:
  case Tok::Real:
  case Tok::Imag: {
    next();
    is_address_operand = op == Tok::Amp && (at(Tok::Identifier) || at(Tok::ColonColon));
    NodeId e = parseCast();
    if (is_cxx)
      return unaryCXX(op, e, loc);
    return failed() ? e : unary(op, e, loc);
  }
  case Tok::PlusPlus:
  case Tok::MinusMinus: {
    next();
    NodeId e = parseUnary();
    if (failed())
      return e;
    if (is_cxx)
      return updateCXX(op, e, loc, /*is_postfix=*/false);
    if (!checkIncrement(e, op, loc))
      return errorNode(loc);
    return compoundAssign(op == Tok::PlusPlus ? NodeKind::Add : NodeKind::Sub, e, constant(1, types.intType(), loc),
                          loc);
  }
  case Tok::AmpAmp: {
    next();
    if (!at(Tok::Identifier) || !function) {
      fail(t->loc, "expected a label");
      return errorNode(loc);
    }
    Label *label = labelNamed(t->ident, t->loc, /*is_use=*/false);
    if (!std::exchange(label->is_address_taken, true)) {
      body->taken_labels.push(label);
      label->number = body->taken_labels.size();
    }
    next();
    NodeId e = add(NodeKind::LabelAddress, types.pointerTo(types.voidType()), loc);
    node(e).decl = label;
    return e;
  }
  case Tok::Sizeof:
  case Tok::Alignof:
    next();
    return parseSizeof(op == Tok::Alignof);
  case Tok::Extension:
    next();
    return parseCast();
  case Tok::New:
    return parseNew(/*is_global=*/false);
  case Tok::Delete:
    return parseDelete(/*is_global=*/false);
  case Tok::ColonColon:
    if (peek().is(Tok::New) || peek().is(Tok::Delete)) {
      next();
      return at(Tok::New) ? parseNew(/*is_global=*/true) : parseDelete(/*is_global=*/true);
    }
    return parsePostfix(parsePrimary());
  case Tok::Noexcept:
    return parseNoexcept();
  case Tok::CoAwait:
  case Tok::CoYield:
    unsupported(loc, "coroutine");
    return errorNode(loc);
  default:
    return parsePostfix(parsePrimary());
  }
}

NodeId Parser::parseSizeof(bool is_alignof) {
  const SourceLoc loc = t[-1].loc;
  size_t first_size = pending_sizes.size();
  QualType type;
  uint32_t align = 0;
  if (is_cxx && at(Tok::Ellipsis))
    return parseSizeofPack();
  const UnevaluatedGuard guard(*this);
  if (at(Tok::LParen) && (is_cxx ? isCastAt(true) : isTypeName(peek()))) {
    next();
    const bool outer_end = std::exchange(is_greater_end, false);
    type = parseTypeName();
    is_greater_end = outer_end;
    expect(Tok::RParen);
    if (at(Tok::LBrace))
      type = typeOf(parsePostfix(parseCompoundLiteral(type, loc)));
  } else {
    // The operand is not evaluated, except for the sizes of its type.
    const uint32_t start = body->nodes.size();
    NodeId e = parseUnary();
    if (is_cxx)
      e = resolveName(e), checkTemporaries(start);
    const Node &n = node(e);
    type = n.type;
    if (n.is(NodeKind::Member)) {
      const auto *f = static_cast<const Field *>(n.decl);
      if (f->is_bit_field)
        fail(loc, "invalid application of 'sizeof' to bit-field");
      align = f->align;
    } else if (n.is(NodeKind::DeclRef) && n.decl->kind != DeclKind::EnumConstant) {
      align = static_cast<const Entity *>(n.decl)->attrs.align;
    }
    if (!isVariable(type))
      pending_sizes.resize(first_size);
  }
  if (failed())
    return errorNode(loc);
  if (type->isReference())
    type = type.element();
  if (type->isRecord())
    completeRecord(*type->record);
  // GNU C counts bytes. In C++ it makes a template not viable.
  if (is_cxx && (type->isVoid() || type->isFunction())) {
    fail(loc, type->isVoid() ? "invalid application of 'sizeof' to an incomplete type 'void'"
                             : std::string("invalid application of 'sizeof' to a function type"));
    return errorNode(loc);
  }
  if (!is_alignof && !type->isVoid() && !type->isFunction() && !isVariable(type) &&
      !requireComplete(type, loc, "invalid application of 'sizeof' to an incomplete type"))
    return errorNode(loc);
  if (!is_alignof)
    return withSizes(sizeOfNode(type, loc), first_size);
  pending_sizes.resize(first_size);
  while (type->isArray())
    type = type.element();
  if (type->isRecord())
    completeRecord(*type->record);
  if (!type->isVoid() && !type->isFunction() &&
      !requireComplete(type, loc, "invalid application of 'alignof' to an incomplete type"))
    return errorNode(loc);
  return constant(std::max(align, type->isFunction() ? 4 : alignOf(type)), types.sizeType(), loc);
}

void Parser::parseArguments(std::vector<NodeId> &args) {
  const bool outer_end = std::exchange(is_greater_end, false);
  if (!at(Tok::RParen))
    do {
      if (is_cxx)
        parseExpandable(args, [&] { return parseInitializerClause(); });
      else
        args.push_back(parseAssignment());
    } while (!failed() && accept(Tok::Comma));
  is_greater_end = outer_end;
  expect(Tok::RParen);
}

NodeId Parser::parseCall(NodeId callee, SourceLoc loc) {
  std::vector<NodeId> args;
  parseArguments(args);
  if (failed())
    return errorNode(loc);
  return is_cxx ? callCXX(callee, args, loc) : call(callee, args, loc);
}

NodeId Parser::parsePostfix(NodeId e) {
  for (;;) {
    if (failed())
      return e;
    const SourceLoc loc = t->loc;
    switch (t->kind) {
    case Tok::LParen:
      next();
      e = parseCall(e, node(e).loc ? node(e).loc : loc);
      break;
    case Tok::LBracket: {
      // Attributes behind a constraint.
      if (is_cxx && peek().is(Tok::LBracket))
        return e;
      next();
      if (is_cxx) {
        std::vector<NodeId> index;
        const bool outer_end = std::exchange(is_greater_end, false);
        const bool has_list = options.lang.standard >= LangOptions::CXX23;
        while (!failed() && !at(Tok::RBracket)) {
          parseExpandable(index,
                          [&] { return at(Tok::LBrace) || has_list ? parseInitializerClause() : parseExpression(); });
          if (!accept(Tok::Comma))
            break;
        }
        is_greater_end = outer_end;
        expect(Tok::RBracket);
        e = subscriptCXX(e, index, loc);
        break;
      }
      NodeId index = parseExpression();
      expect(Tok::RBracket);
      if (!failed())
        e = subscript(e, index, node(e).loc);
      break;
    }
    case Tok::Dot:
    case Tok::Arrow: {
      bool is_arrow = at(Tok::Arrow);
      next();
      if (is_cxx) {
        e = parseMemberCXX(e, is_arrow);
        break;
      }
      if (!at(Tok::Identifier) && !isKeyword(t->kind)) {
        fail(t->loc, "expected the name of a member");
        return e;
      }
      SourceLoc name_loc = t->loc;
      Identifier *name = t->ident;
      next();
      e = member(e, name, is_arrow, name_loc);
      break;
    }
    case Tok::PlusPlus:
    case Tok::MinusMinus: {
      NodeKind op = at(Tok::PlusPlus) ? NodeKind::Add : NodeKind::Sub;
      next();
      if (is_cxx) {
        e = updateCXX(t[-1].kind, e, loc, /*is_postfix=*/true);
        break;
      }
      if (!checkIncrement(e, t[-1].kind, loc))
        return errorNode(loc);
      e = compoundAssign(op, e, constant(1, types.intType(), loc), loc, /*is_postfix=*/true);
      break;
    }
    default:
      return e;
    }
  }
}

NodeId Parser::parseParenthesized() {
  const SourceLoc loc = t->loc;
  next();
  if (at(Tok::LBrace)) {
    NodeId e = parseStatementExpression();
    expect(Tok::RParen);
    return e;
  }
  const bool outer_end = std::exchange(is_greater_end, false);
  unsigned paren = Node::Paren;
  NodeId e = is_cxx ? parseFoldOrExpression(paren) : parseExpression();
  is_greater_end = outer_end;
  expect(Tok::RParen);
  if (failed())
    return errorNode(loc);
  node(e).flags |= paren;
  // (&C::f) is a pointer to a member, &(C::f) is not.
  if (node(e).is(NodeKind::OverloadSet) && !(node(e).extra & AddressTaken))
    node(e).extra |= Parenthesized;
  return e;
}

NodeId Parser::parsePrimary() {
  const SourceLoc loc = t->loc;
  switch (t->kind) {
  case Tok::Identifier:
    return is_cxx ? parseIdentifierCXX() : parseIdentifier();
  case Tok::Number:
    return parseNumber();
  case Tok::Char:
    return parseCharacter();
  case Tok::String:
    return parseString();
  case Tok::LParen:
    return parseParenthesized();
  case Tok::Generic:
    return parseGeneric();
  case Tok::True:
  case Tok::False: {
    bool value = at(Tok::True);
    next();
    return constant(value, types.get(TypeKind::Bool), loc);
  }
  case Tok::Nullptr:
    next();
    return constant(0, types.get(TypeKind::NullPtr), loc);
  case Tok::FuncName:
  case Tok::FunctionName:
  case Tok::PrettyFunction: {
    std::string name;
    if (function && is_cxx) {
      name = t->kind == Tok::PrettyFunction ? prettyFunction(*function) : plainName(*function);
    } else if (function && t->kind == Tok::PrettyFunction) {
      name = print(function->type);
      // The name goes in front of the parameters.
      size_t paren = name.find('(');
      name = name.substr(0, paren) + std::string(function->name->name) + name.substr(paren);
      if (size_t space = name.find(std::string(function->name->name));
          space && name[space - 1] != ' ' && name[space - 1] != '*')
        name.insert(space, " ");
    } else if (function) {
      name = function->name->name;
    }
    next();
    std::span<const uint8_t> bytes(reinterpret_cast<const uint8_t *>(name.c_str()), name.size() + 1);
    return stringNode(bytes, types.charType().with(QualType::Const), loc);
  }
  case Tok::BuiltinVaArg:
    return parseVAArg();
  case Tok::BuiltinOffsetof:
    return parseOffsetof();
  case Tok::BuiltinTypesCompatible:
    return parseTypesCompatible();
  case Tok::BuiltinChooseExpr:
    return parseChooseExpr();
  case Tok::BuiltinConvertVector:
    return parseConvertVector();
  default:
    if (is_cxx)
      return parsePrimaryCXX();
    fail(loc, "expected expression");
    return errorNode(loc);
  }
}

NodeId Parser::parseIdentifier() {
  Identifier *id = t->ident;
  const SourceLoc loc = t->loc;
  next();
  Decl *d = lookup(id);
  if (!d) {
    const uint16_t builtin = id->builtin;
    if (!at(Tok::LParen)) {
      fail(loc, "use of undeclared identifier '" + std::string(id->name) + "'");
      return errorNode(loc);
    }
    const bool is_reserved = id->name.starts_with("__");
    if (builtin && (is_reserved || options.implicit_functions)) {
      Function *f = builtinFunction(builtin, id, loc);
      return f ? reference(f, loc) : errorNode(loc);
    }
    if (!options.implicit_functions) {
      if (is_reserved)
        unsupported(loc, "'" + std::string(id->name) + "'");
      fail(loc, "call to undeclared function '" + std::string(id->name) + "'");
      return errorNode(loc);
    }
    // int name(), which later declarations at file scope must match.
    Function *f;
    if (auto it = block_externals.find(id); it != block_externals.end() && it->second->kind == DeclKind::Function) {
      f = static_cast<Function *>(it->second);
    } else {
      f = create<Function>(DeclKind::Function, loc, id, types.function(types.intType(), {}, false, false));
      f->linkage = Linkage::External;
      f->is_extern_inline = true;
      block_externals[id] = f;
    }
    bind(f);
    return reference(f, loc);
  }
  switch (d->kind) {
  case DeclKind::EnumConstant:
    return constant(static_cast<EnumConstant *>(d)->value, d->type, loc);
  case DeclKind::Variable:
  case DeclKind::Function:
    return reference(d, loc);
  default:
    fail(loc, "unexpected type name '" + std::string(id->name) + "'");
    return errorNode(loc);
  }
}

//===----------------------------------------------------------------------===//
// Literals
//===----------------------------------------------------------------------===//

NodeId Parser::parseNumber() {
  const SourceLoc loc = t->loc;
  const std::string source(textOf(*t));
  std::string text = source;
  std::erase(text, '\'');
  next();
  auto invalid = [&] {
    if (is_cxx)
      return literalOperatorOfNumber(source, loc);
    fail(loc, "invalid number '" + text + "'");
    return errorNode(loc);
  };
  // The suffixes of std::complex come before those for the imaginary numbers of C.
  if (const size_t i = text.find('i'); is_cxx && i != text.npos && options.lang.standard >= LangOptions::CXX14)
    if (const std::string suffix = text.substr(i); suffix == "i" || suffix == "il" || suffix == "if")
      if (lookupUnqualified(specialName("operator\"\"" + suffix)))
        return invalid();
  const bool is_hex = text.size() > 1 && text[0] == '0' && (text[1] | 32) == 'x';
  const bool is_binary = text.size() > 1 && text[0] == '0' && (text[1] | 32) == 'b';
  const bool is_float = text.find('.') != text.npos || (is_hex      ? text.find_first_of("pP")
                                                        : is_binary ? text.npos
                                                                    : text.find_first_of("eE")) != text.npos;
  size_t end = is_hex || is_binary ? 2 : 0;
  if (is_float) {
    for (; end != text.size(); ++end) {
      char c = text[end];
      bool is_exponent = (c | 32) == (is_hex ? 'p' : 'e');
      if (is_exponent && end + 1 != text.size() && (text[end + 1] == '+' || text[end + 1] == '-'))
        ++end;
      else if (!is_exponent && c != '.' && !(is_hex ? isxdigit(c) : isdigit(c)))
        break;
      if (is_exponent) {
        for (++end; end != text.size() && isdigit(text[end]);)
          ++end;
        break;
      }
    }
    TypeKind kind = TypeKind::Double;
    bool is_imaginary = false;
    std::string suffix = text.substr(end);
    for (char &c : suffix)
      c |= 32;
    for (char i : {'i', 'j'})
      if (size_t at = suffix.find(i); at != suffix.npos)
        suffix.erase(at, 1), is_imaginary = true;
    if (suffix == "f" || suffix == "f32")
      kind = TypeKind::Float;
    else if (suffix == "l" || suffix == "f64x")
      kind = TypeKind::LongDouble;
    else if (suffix == "q" || suffix == "f128")
      kind = TypeKind::Float128;
    else if (suffix == "f16")
      kind = TypeKind::Float16;
    else if (!suffix.empty() && suffix != "f64" && suffix != "f32x")
      return invalid();
    QualType type = types.get(kind);
    unsigned __int128 bits;
    if (!SoftFloat(formatOf(type)).parse(std::string_view(text).substr(0, end), bits))
      return invalid();
    NodeId value = floatConstant(bits, type, loc);
    if (is_imaginary)
      return add(NodeKind::MakeComplex, types.complexOf(type), loc, floatConstant(0, type, loc), value);
    return value;
  }

  const unsigned base = is_hex ? 16 : is_binary ? 2 : text[0] == '0' ? 8 : 10;
  unsigned __int128 value = 0;
  bool is_too_large = false;
  for (; end != text.size(); ++end) {
    char c = text[end];
    unsigned digit = isdigit(c) ? c - '0' : is_hex && isxdigit(c) ? (c | 32) - 'a' + 10 : 99;
    if (digit >= base) {
      if (digit != 99)
        return invalid();
      break;
    }
    value = value * base + digit;
    is_too_large |= value >> 64 != 0;
  }
  if (const std::string_view suffix = std::string_view(text).substr(end);
      options.lang.standard == LangOptions::C23 && suffix.find_first_of("wW") != suffix.npos) {
    unsupported(loc, "_BitInt");
    return errorNode(loc);
  }
  // An operator can take the digits.
  if (is_too_large && !(is_cxx && end != text.size() && text[end] == '_')) {
    fail(loc, "integer literal is too large to be represented in any integer type");
    return errorNode(loc);
  }
  bool is_unsigned = false, is_imaginary = false;
  unsigned num_long = 0;
  for (; end != text.size(); ++end) {
    char c = text[end] | 32;
    if (c == 'u' && !is_unsigned)
      is_unsigned = true;
    else if (c == 'l' && !num_long)
      num_long = end + 1 != text.size() && text[end + 1] == text[end] ? (++end, 2) : 1;
    else if ((c == 'i' || c == 'j') && !is_imaginary)
      is_imaginary = true;
    else if (c == 'z' && !num_long &&
             (options.lang.standard == LangOptions::C23 || options.lang.standard >= LangOptions::CXX23))
      num_long = 1;
    else
      return invalid();
  }
  TypeKind kind = TypeKind::ULongLong;
  constexpr TypeKind candidates[] = {TypeKind::Int,   TypeKind::UInt,     TypeKind::Long,
                                     TypeKind::ULong, TypeKind::LongLong, TypeKind::ULongLong};
  for (unsigned i = 2 * num_long; i != std::size(candidates); ++i) {
    bool candidate_unsigned = i & 1;
    // A decimal number without u does not become unsigned, except for one that nothing else holds.
    if (is_unsigned ? !candidate_unsigned : candidate_unsigned && base == 10 && i != 5)
      continue;
    unsigned width = i < 2 ? 32 : 64;
    if (value >> (width - !candidate_unsigned))
      continue;
    kind = candidates[i];
    break;
  }
  if (!is_unsigned && base == 10 && value >> 63)
    kind = TypeKind::ULongLong;
  NodeId result = constant(value, types.get(kind), loc);
  if (is_imaginary) {
    QualType type = types.get(kind);
    return add(NodeKind::MakeComplex, types.complexOf(type), loc, constant(0, type, loc), result);
  }
  return result;
}

TypeKind Parser::characterType(Encoding e, bool is_c23) const {
  switch (e) {
  case Encoding::Wide:
    return is_cxx ? TypeKind::WChar : TypeKind::Int;
  case Encoding::UTF16:
    return is_cxx ? TypeKind::Char16 : TypeKind::UShort;
  case Encoding::UTF32:
    return is_cxx ? TypeKind::Char32 : TypeKind::UInt;
  case Encoding::UTF8:
    if (is_cxx)
      return options.lang.standard >= LangOptions::CXX20 ? TypeKind::Char8 : TypeKind::Char;
    return is_c23 ? TypeKind::UChar : TypeKind::Char;
  case Encoding::None:
    break;
  }
  return TypeKind::Char;
}

NodeId Parser::parseCharacter() {
  const SourceLoc loc = t->loc;
  TextLiteral literal;
  literal.encoding = encodingOf(textOf(*t));
  decodeLiteral(textOf(*t), literal);
  next();
  if (literal.error) {
    fail(loc, literal.error);
    return errorNode(loc);
  }
  int64_t value = characterValue(literal);
  if (is_cxx) {
    const bool is_plain = literal.encoding == Encoding::None;
    const TypeKind kind = is_plain && literal.units.size() > 1 ? TypeKind::Int : characterType(literal.encoding, true);
    NodeId c =
        constant(value, types.get(kind == TypeKind::Char && options.unsigned_char ? TypeKind::UChar : kind), loc);
    return literal.suffix.empty() ? c : literalOperator(literal.suffix, {&c, 1}, loc);
  }
  if (literal.encoding == Encoding::None) {
    if (options.unsigned_char && literal.units.size() == 1)
      value = uint8_t(value);
    return constant(value, types.intType(), loc);
  }
  if (literal.encoding == Encoding::UTF8)
    return constant(uint8_t(value), types.get(TypeKind::UChar), loc);
  return constant(value, types.get(characterType(literal.encoding, true)), loc);
}

bool Parser::decodeStrings(TextLiteral &literal) {
  for (const Token *s = t; s->is(Tok::String); ++s)
    if (Encoding e = encodingOf(textOf(*s)); e != Encoding::None) {
      if (literal.encoding != Encoding::None && literal.encoding != e) {
        fail(s->loc, "concatenation of strings with different encodings");
        return false;
      }
      literal.encoding = e;
    }
  for (; at(Tok::String); next()) {
    decodeLiteral(textOf(*t), literal);
    if (literal.error) {
      fail(t->loc, literal.error);
      return false;
    }
  }
  return true;
}

NodeId Parser::parseString() {
  const SourceLoc loc = t->loc;
  TextLiteral literal;
  if (!decodeStrings(literal))
    return errorNode(loc);
  literal.units.push_back(0);
  const unsigned size = literal.unitSize();
  std::vector<uint8_t> bytes(literal.units.size() * size);
  for (size_t i = 0; i != literal.units.size(); ++i)
    memcpy(&bytes[i * size], &literal.units[i], size);
  const QualType type = types.get(characterType(literal.encoding, options.lang.standard == LangOptions::C23));
  if (!is_cxx)
    return stringNode(bytes, type, loc);
  NodeId s = stringNode(bytes, type.with(QualType::Const), loc);
  body->strings[uint32_t(node(s).a)].is_utf8 = literal.encoding == Encoding::UTF8;
  if (literal.suffix.empty())
    return s;
  const NodeId args[] = {s, constant(literal.units.size() - 1, types.sizeType(), loc)};
  return literalOperator(literal.suffix, args, loc);
}

std::string_view Parser::parseStringText() {
  TextLiteral literal;
  if (!at(Tok::String)) {
    fail(t->loc, "expected a string");
    return {};
  }
  if (!decodeStrings(literal))
    return {};
  std::string text(literal.units.begin(), literal.units.end());
  return arena.save(std::string_view(text));
}

//===----------------------------------------------------------------------===//
// Other primary expressions
//===----------------------------------------------------------------------===//

NodeId Parser::parseStatementExpression() {
  const SourceLoc loc = t->loc;
  const BracketGuard bracket_guard(*this);
  if (!function || body->scopes.empty()) {
    fail(loc, "statement expression not allowed at file scope");
    return errorNode(loc);
  }
  NodeId value = NodeId::None;
  uint32_t outer = scope, inner = enterStatementScope();
  NodeId statements;
  {
    ScopeGuard guard(*this);
    protect();
    statements = parseBlockItems(loc, inner, &value);
  }
  scope = outer;
  if (failed())
    return errorNode(loc);
  if (value != NodeId::None)
    value = is_cxx && typeOf(value)->isRecord() ? convertCopy(typeOf(value).unqualified(), value, "copying", loc)
                                                : rvalue(value);
  QualType type = value == NodeId::None ? types.voidType() : typeOf(value).unqualified();
  return add(NodeKind::StatementExpr, type, loc, statements, value);
}

NodeId Parser::parseGeneric() {
  const SourceLoc loc = t->loc;
  const BracketGuard bracket_guard(*this);
  next();
  expect(Tok::LParen);
  QualType type;
  bool is_type = isTypeName(*t);
  if (is_type && is_cxx) {
    // T{} is an expression.
    Trial trial(*this);
    parseTypeName();
    is_type = !failed() && at(Tok::Comma);
  }
  if (is_type) {
    type = parseTypeName();
  } else {
    type = typeOf(rvalue(parseAssignment()));
    type = type.unqualified();
  }
  NodeId result = NodeId::None, other = NodeId::None;
  while (!failed() && accept(Tok::Comma)) {
    if (accept(Tok::Default)) {
      expect(Tok::Colon);
      other = parseAssignment();
      continue;
    }
    QualType candidate = parseTypeName(/*place=*/"");
    expect(Tok::Colon);
    NodeId value = parseAssignment();
    if (!failed() && types.composite(candidate, type)) {
      if (result != NodeId::None)
        fail(loc, "two associations of _Generic have compatible types");
      result = value;
    }
  }
  expect(Tok::RParen);
  if (result == NodeId::None)
    result = other;
  if (result == NodeId::None) {
    fail(loc, "no association of _Generic is compatible with type '" + print(type) + "'");
    return errorNode(loc);
  }
  return result;
}

NodeId Parser::vaListAddress(NodeId list, SourceLoc loc) {
  if (!va_list_type->isArray())
    return node(list).isLValue() && typeOf(list)->canonical == va_list_type->canonical ? addressOf(list, loc)
                                                                                       : NodeId::None;
  list = rvalue(list);
  const Type *type = typeOf(list)->canonical;
  return type == types.pointerTo(va_list_type.element())->canonical ||
                 type == types.pointerTo(va_list_type.element().with(QualType::Const))->canonical
             ? list
             : NodeId::None;
}

NodeId Parser::parseVAArg() {
  const SourceLoc loc = t->loc;
  next();
  expect(Tok::LParen);
  NodeId list = parseAssignment();
  expect(Tok::Comma);
  QualType type = parseTypeName();
  expect(Tok::RParen);
  if (failed())
    return errorNode(loc);
  list = vaListAddress(list, loc);
  if (list == NodeId::None || !requireComplete(type, loc)) {
    fail(loc, "the first argument of va_arg is not a va_list");
    return errorNode(loc);
  }
  if (type->isArray()) {
    unsupported(loc, "va_arg of an array");
    return errorNode(loc);
  }
  return add(NodeKind::VAArg, type.unqualified(), loc, list);
}

NodeId Parser::parseOffsetof() {
  const SourceLoc loc = t->loc;
  const BracketGuard bracket_guard(*this);
  next();
  expect(Tok::LParen);
  QualType type = parseTypeName();
  expect(Tok::Comma);
  if (failed() || !requireComplete(type, loc))
    return errorNode(loc);
  if (is_cxx)
    return parseOffsetofCXX(type, loc);
  NodeId offset = constant(0, types.sizeType(), loc);
  QualType size_type = types.sizeType();
  bool is_first = true;
  while (!failed()) {
    if (is_first || accept(Tok::Dot)) {
      is_first = false;
      std::vector<const Field *> path;
      if (!at(Tok::Identifier) || !type->isRecord() || !findField(*type->record, t->ident, path)) {
        fail(t->loc, "expected a member of '" + print(type) + "'");
        break;
      }
      next();
      for (const Field *f : path) {
        if (f->is_bit_field)
          fail(loc, "cannot compute the offset of a bit-field");
        offset = arithmetic(NodeKind::Add, offset, constant(f->offset, size_type, loc), size_type, loc);
        type = f->type;
      }
    } else if (accept(Tok::LBracket)) {
      NodeId index = rvalue(parseExpression());
      expect(Tok::RBracket);
      if (failed() || !type->isArray() || !typeOf(index)->isInteger()) {
        fail(loc, "invalid subscript in offsetof");
        break;
      }
      type = type.element();
      index = arithmetic(NodeKind::Mul, cast(index, size_type), constant(sizeOf(type), size_type, loc), size_type, loc);
      offset = arithmetic(NodeKind::Add, offset, index, size_type, loc);
    } else {
      break;
    }
  }
  expect(Tok::RParen);
  return offset;
}

NodeId Parser::parseTypesCompatible() {
  const SourceLoc loc = t->loc;
  const BracketGuard bracket_guard(*this);
  next();
  expect(Tok::LParen);
  QualType a = parseTypeName();
  expect(Tok::Comma);
  QualType b = parseTypeName();
  expect(Tok::RParen);
  if (failed())
    return errorNode(loc);
  a = types.unqualified(a), b = types.unqualified(b);
  // Different enumerations are different, and so is their underlying type.
  bool result = a->isEnum() == b->isEnum() && types.areCompatible(a, b);
  return constant(result, types.intType(), loc);
}

NodeId Parser::parseChooseExpr() {
  const SourceLoc loc = t->loc;
  const BracketGuard bracket_guard(*this);
  next();
  expect(Tok::LParen);
  __int128 value = 0;
  parseConstant(value, "the first argument of __builtin_choose_expr");
  expect(Tok::Comma);
  NodeId a = parseAssignment();
  expect(Tok::Comma);
  NodeId b = parseAssignment();
  expect(Tok::RParen);
  return failed() ? errorNode(loc) : value ? a : b;
}

NodeId Parser::parseConvertVector() {
  const SourceLoc loc = t->loc;
  next();
  expect(Tok::LParen);
  NodeId e = rvalue(parseAssignment());
  expect(Tok::Comma);
  QualType type = parseTypeName();
  expect(Tok::RParen);
  if (failed())
    return errorNode(loc);
  if (!typeOf(e)->isVector() || !type->isVector() || typeOf(e)->count != type->count) {
    fail(loc, "invalid operands of __builtin_convertvector");
    return errorNode(loc);
  }
  return builtinNode(Builtin::ConvertVector, type.unqualified(), {&e, 1}, loc);
}
