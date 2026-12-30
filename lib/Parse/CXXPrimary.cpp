//===- CXXPrimary.cpp - Primary expressions and constants of C++ ----------===//
#include "Parse/Parser.h"

using namespace lamvil;
using namespace lamvil::hir;

//===----------------------------------------------------------------------===//
// Types or expressions
//===----------------------------------------------------------------------===//

// Whether the parenthesis at the parser holds a type: a cast, or the operand of sizeof and the like.
bool Parser::isCastAt(bool is_operand) {
  const Token *first = &peek();
  const BracketGuard bracket_guard(*this);
  if (ellipsisOfFold(first, afterBracket(t) - 1) || !isTypeName(*first) || failed())
    return false;
  if (!first->is(Tok::Identifier) && !first->is(Tok::ColonColon)) {
    if (first[1].is(Tok::RParen) || first[1].is(Tok::Star))
      return true;
  } else {
    const Token *here = std::exchange(t, first);
    const bool half = is_half_read;
    parseTypeOfName(false);
    const Token *after = t;
    t = here, is_half_read = half;
    if (after->is(Tok::RParen) || after->is(Tok::Star) || after->is(Tok::Amp) || after->is(Tok::AmpAmp) ||
        after->isQualifier())
      return true;
    if (!after->is(Tok::LParen) && !after->is(Tok::LBracket) && !after->is(Tok::ColonColon) &&
        !after->is(Tok::Identifier))
      return false;
  }
  // (T(x)) is an expression, (T(*)()) is not. (T()) is one only where a cast could be.
  Trial trial(*this);
  next();
  const QualType type = parseTypeName();
  return !failed() && at(Tok::RParen) && (is_operand || !type->isFunction());
}

NodeId Parser::parseIdentifierCXX() {
  const SourceLoc loc = t->loc;
  const Token &after = peek();
  if (!after.is(Tok::ColonColon) && !after.is(Tok::Less)) {
    if (t->ident->builtin && after.is(Tok::LParen) && t->ident->name.starts_with("__") && isTypeTrait(t->ident->name))
      return parseTypeTrait();
    Decl *d = lookupUnqualified(t->ident);
    if (failed())
      return errorNode(loc);
    if (!d && (t->ident->name == "__builtin_operator_new" || t->ident->name == "__builtin_operator_delete"))
      d = find(global_names, specialName(t->ident->name.ends_with("new") ? "operator new" : "operator delete"));
    if (!d && t->ident->name == "__null") {
      next();
      return constant(0, types.get(TypeKind::Long), loc);
    }
    if (d) {
      Decl *target = targetOf(d);
      const bool is_other =
          !isTypeLikeDecl(d) &&
          !(target->kind == DeclKind::Template && static_cast<Template *>(target)->template_kind != Template::Function);
      if (is_other) {
        QualifiedName q;
        q.loc = loc, q.name = t->ident, q.decl = d;
        next();
        return nameDecl(d, q, NodeId::None, std::exchange(is_address_operand, false), loc);
      }
    } else if (after.is(Tok::LParen) && isTypeTrait(t->ident->name)) {
      return parseTypeTrait();
    }
  }
  return parsePrimaryCXX();
}

NodeId Parser::parsePrimaryCXX() {
  const SourceLoc loc = t->loc;
  switch (t->kind) {
  case Tok::This:
    next();
    return thisPointer(loc);
  case Tok::LBracket:
    return parseLambda();
  case Tok::StaticCast:
  case Tok::ConstCast:
  case Tok::ReinterpretCast:
  case Tok::DynamicCast:
    return parseNamedCast();
  case Tok::Typeid:
    return parseTypeid();
  case Tok::Requires:
    return parseRequires();
  case Tok::BuiltinBitCast:
    return parseBitCast();
  case Tok::Operator:
    return parseNameCXX();
  case Tok::Decltype:
    if (!afterBracket(t + 1)->is(Tok::ColonColon))
      break;
    [[fallthrough]];
  case Tok::Identifier:
  case Tok::ColonColon: {
    const QualType type = parseNamedType();
    if (failed())
      return errorNode(loc);
    if (!type)
      return parseNameCXX();
    is_address_operand = false;
    if (at(Tok::LParen) || at(Tok::LBrace))
      return parseConstruction(type, loc);
    fail(t->loc, "unexpected type name '" + print(type) + "': expected expression");
    return errorNode(loc);
  }
  default:
    break;
  }
  if (!isTypeStart(*t)) {
    if (at(Tok::Template) && peek().is(Tok::For))
      unsupported(loc, "'template for'");
    if (!failed())
      fail(loc,
           at(Tok::Template) ? "templates can only be declared in namespace or class scope" : "expected expression");
    return errorNode(loc);
  }
  DeclSpec spec;
  parseSpecifiers(spec, /*is_type_only=*/true);
  if (failed())
    return errorNode(loc);
  if (!at(Tok::LParen) && !at(Tok::LBrace)) {
    fail(t->loc, "expected '(' for function-style cast or type construction");
    return errorNode(loc);
  }
  return parseConstruction(spec.type, loc);
}

//===----------------------------------------------------------------------===//
// Literals with a suffix of the program
//===----------------------------------------------------------------------===//

NodeId Parser::literalOperator(std::string_view suffix, std::span<const NodeId> args, SourceLoc loc) {
  const std::string name = "operator\"\"" + std::string(suffix);
  std::vector<Decl *> found;
  if (Decl *d = lookupUnqualified(specialName(name)))
    collectOverloads(d, found);
  if (found.empty()) {
    if (!failed())
      fail(loc, "no matching literal operator for a literal with the suffix '" + std::string(suffix) + "'");
    return errorNode(loc);
  }
  // template <A a> auto operator""_x(), if A can be made of the string.
  if (args.size() == 2)
    for (Decl *d : found) {
      const Template *tmpl = d->kind == DeclKind::Template ? static_cast<const Template *>(d) : nullptr;
      if (!tmpl || tmpl->params.size() != 1 || tmpl->params[0].kind != TemplateParam::Value || tmpl->params[0].is_pack)
        continue;
      Trial trial(*this);
      std::vector<TemplateArg> value;
      {
        const UnevaluatedGuard guard(*this);
        value.push_back(templateArgOf(&tmpl->params[0], args[0], loc));
      }
      std::vector<NodeId> none;
      if (trial.succeed())
        return callCXX(overloadSet(d, NodeId::None, &value, 0, loc), none, loc);
    }
  // A string can become the arguments of a template: the type of the characters, and those.
  const bool takes_string = args.size() == 2 && std::any_of(found.begin(), found.end(), [&](const Decl *d) {
                              return d->kind == DeclKind::Function && d->type->params.size() == 2 &&
                                     isReferenceRelated(d->type->params[0].element(), typeOf(args[0]).element());
                            });
  if (args.size() == 2 && !takes_string)
    for (Decl *d : found)
      if (d->kind == DeclKind::Template && static_cast<const Template *>(d)->function->params.empty()) {
        const Node s = node(args[0]);
        const QualType character = typeOf(args[0]).element().unqualified();
        const StringLiteral text = body->strings[uint32_t(s.a)];
        std::vector<TemplateArg> characters{TemplateArg::ofType(character)};
        for (size_t i = 0; i + text.char_size < text.bytes.size(); i += text.char_size) {
          uint32_t c = 0;
          memcpy(&c, &text.bytes[i], text.char_size);
          characters.push_back(TemplateArg::ofInteger(character, c));
        }
        std::vector<NodeId> none;
        return callCXX(overloadSet(d, NodeId::None, &characters, 0, loc), none, loc);
      }
  Function *f = resolve(found, NodeId::None, args, {}, false, name, loc);
  return f ? buildCall(*f, NodeId::None, args, loc) : errorNode(loc);
}

NodeId Parser::literalOperatorOfNumber(const std::string &text, SourceLoc loc) {
  // The suffix begins behind the digits.
  const bool is_hex = text.size() > 1 && text[0] == '0' && (text[1] | 32) == 'x';
  const bool is_binary = text.size() > 1 && text[0] == '0' && (text[1] | 32) == 'b';
  size_t i = is_hex || is_binary ? 2 : 0;
  bool is_float = false;
  for (; i != text.size(); ++i) {
    const char c = text[i];
    if (c == '\'')
      continue;
    if (c == '.') {
      is_float = true;
    } else if (is_hex ? (c | 32) == 'p' : (c | 32) == 'e') {
      // An exponent has a digit.
      const size_t digit = i + 1 + (i + 1 < text.size() && (text[i + 1] == '+' || text[i + 1] == '-'));
      if (digit >= text.size() || !isdigit(text[digit]))
        break;
      is_float = true;
      i = digit;
    } else if (!(is_hex && !is_float ? isxdigit(c) : isdigit(c))) {
      break;
    }
  }
  const std::string digits = text.substr(0, i), suffix = text.substr(i);
  if (suffix.empty() || i == 0) {
    fail(loc, "invalid number '" + text + "'");
    return errorNode(loc);
  }
  const std::string name = "operator\"\"" + suffix;
  std::vector<Decl *> found;
  if (Decl *d = lookupUnqualified(specialName(name)))
    collectOverloads(d, found);
  if (found.empty()) {
    fail(loc, "invalid suffix '" + suffix + "' on a literal");
    return errorNode(loc);
  }
  const QualType wanted = types.get(is_float ? TypeKind::LongDouble : TypeKind::ULongLong);
  std::string plain = digits;
  std::erase(plain, '\'');
  for (Decl *d : found) {
    if (d->kind != DeclKind::Function || d->type->params.size() != 1 ||
        d->type->params[0]->canonical != wanted->canonical)
      continue;
    NodeId value;
    if (is_float) {
      unsigned __int128 bits;
      if (!SoftFloat(formatOf(wanted)).parse(plain, bits))
        break;
      value = floatConstant(bits, wanted, loc);
    } else {
      const unsigned base = is_hex ? 16 : is_binary ? 2 : plain[0] == '0' ? 8 : 10;
      errno = 0;
      const uint64_t number = strtoull(plain.c_str() + (is_hex || is_binary ? 2 : 0), nullptr, base);
      if (errno == ERANGE && !complain(loc, "integer literal is too large to be represented in any integer type"))
        return errorNode(loc);
      value = constant(number, wanted, loc);
    }
    return buildCall(static_cast<Function &>(*d), NodeId::None, {&value, 1}, loc);
  }
  // As a string, or as the arguments of a template.
  for (Decl *d : found) {
    if (d->kind == DeclKind::Function && d->type->params.size() == 1 && d->type->params[0]->isPointer()) {
      std::span<const uint8_t> bytes(reinterpret_cast<const uint8_t *>(digits.c_str()), digits.size() + 1);
      NodeId s = stringNode(bytes, types.charType().with(QualType::Const), loc);
      return buildCall(static_cast<Function &>(*d), NodeId::None, {&s, 1}, loc);
    }
  }
  for (Decl *d : found) {
    if (d->kind == DeclKind::Template && static_cast<const Template *>(d)->params.size() == 1) {
      std::vector<TemplateArg> args;
      for (char c : digits)
        args.push_back(TemplateArg::ofInteger(types.charType(), c));
      std::vector<NodeId> none;
      return callCXX(overloadSet(d, NodeId::None, &args, 0, loc), none, loc);
    }
  }
  fail(loc, "no matching literal operator for '" + text + "'");
  return errorNode(loc);
}

//===----------------------------------------------------------------------===//
// Others
//===----------------------------------------------------------------------===//

// Behind "offsetof(type,".
NodeId Parser::parseOffsetofCXX(QualType type, SourceLoc loc) {
  const UnevaluatedGuard guard(*this);
  NodeId object = dereference(opaque(types.pointerTo(type), loc), loc);
  bool is_first = true;
  while (!failed()) {
    if (is_first || accept(Tok::Dot)) {
      is_first = false;
      object = parseMemberCXX(object, false);
    } else if (accept(Tok::LBracket)) {
      std::vector<NodeId> index{parseExpression()};
      expect(Tok::RBracket);
      object = subscriptCXX(object, index, loc);
    } else {
      break;
    }
  }
  expect(Tok::RParen);
  if (failed())
    return errorNode(loc);
  int64_t offset = 0;
  if (!offsetIn(object, offset)) {
    fail(loc, "invalid operand of offsetof");
    return errorNode(loc);
  }
  return constant(offset, types.sizeType(), loc);
}

// The place of an object in the one that an Opaque points to.
bool Parser::offsetIn(NodeId object, int64_t &offset) {
  const Node n = node(object);
  switch (n.kind) {
  case NodeKind::Deref:
    if (node(n.a).is(NodeKind::Opaque))
      return true;
    if (node(n.a).is(NodeKind::PointerAdd)) {
      const Node add_node = node(n.a);
      __int128 index = 0;
      if (!node(add_node.a).is(NodeKind::Decay) || !constantInteger(add_node.b, index))
        return false;
      offset += index * sizeOf(n.type);
      return offsetIn(node(add_node.a).a, offset);
    }
    if (node(n.a).is(NodeKind::Decay)) // [0]
      return offsetIn(node(n.a).a, offset);
    return false;
  case NodeKind::Member: {
    const auto *f = static_cast<const Field *>(n.decl);
    if (f->is_bit_field)
      return false;
    offset += f->offset;
    return offsetIn(n.a, offset);
  }
  case NodeKind::ToBase: {
    const BaseClass &b = typeOf(n.a)->record->bases[uint32_t(n.b)];
    offset += b.offset;
    return !b.is_virtual && offsetIn(n.a, offset);
  }
  default:
    return false;
  }
}

NodeId Parser::parseBitCast() {
  const SourceLoc loc = t->loc;
  const BracketGuard bracket_guard(*this);
  next();
  expect(Tok::LParen);
  const QualType type = parseTypeName();
  expect(Tok::Comma);
  NodeId e = resolveName(parseAssignment());
  expect(Tok::RParen);
  if (failed() || !requireComplete(type, loc))
    return errorNode(loc);
  if (sizeOf(type) != sizeOf(typeOf(e))) {
    fail(loc, "size of '__builtin_bit_cast' source type does not match destination type");
    return errorNode(loc);
  }
  // The bytes of the object, seen as another one.
  e = objectOf(typeOf(e)->isRecord() || typeOf(e)->isArray() ? e : rvalue(e), loc);
  NodeId object = dereference(cast(addressOfObject(e, loc), types.pointerTo(types.unqualified(type)), false), loc);
  NodeId r = add(NodeKind::Load, types.unqualified(type), loc, object);
  node(r).extra = 1;
  return r;
}
