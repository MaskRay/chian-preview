//===- Packs.cpp - Expansions of packs ------------------------------------===//
// An expansion reads its pattern once for each element: while it does, the names of packs stand for that element.
#include "Parse/Parser.h"

using namespace lamvil;
using namespace lamvil::hir;

// Whether "<" is behind the name of a template, or the captures of a lambda.
bool Parser::mayOpenTemplateArgs(const Token *p) const {
  if (!p->is(Tok::Less))
    return false;
  if (!p[-1].is(Tok::RBracket))
    return p[-1].is(Tok::Identifier);
  const Token &before = tokens[p[-1].match - 1];
  return !before.is(Tok::Identifier) && !before.is(Tok::RParen) && !before.is(Tok::RBracket) && !before.is(Tok::This) &&
         !before.is(Tok::String);
}

void Parser::setPackIndex(int32_t index) {
  if (index == pack_index)
    return;
  pack_index = index;
  known_name = {};
}

Decl *Parser::elementOfPack(Decl *d) {
  if (is_probing_names)
    return d;
  const std::span<Decl *> elements = static_cast<PackDecl *>(d)->elements;
  if (pack_index >= 0 && size_t(pack_index) < elements.size()) {
    Decl *e = elements[pack_index];
    // Of "x..." the pattern: what is made of it is an expansion again.
    if (e->kind == DeclKind::Typedef && e->type->kind == TypeKind::PackExpansion)
      return create<Decl>(DeclKind::Typedef, e->loc, e->name, e->type.element());
    if (e->kind == DeclKind::Value && static_cast<ValueDecl *>(e)->arg.is_expansion) {
      auto *v = create<ValueDecl>(DeclKind::Value, e->loc, e->name, e->type);
      v->arg = static_cast<ValueDecl *>(e)->arg;
      v->arg.is_expansion = false;
      return v;
    }
    return e;
  }
  if (pack_index < 0 && !trial_depth)
    unexpanded_packs.insert(t->loc);
  fail(t->loc, pack_index < 0 ? "expression contains unexpanded parameter pack '" + std::string(d->name->name) + "'"
                              : "pack expansion contains parameter packs that have different lengths");
  return nullptr;
}

// The end of an element of a list in brackets.
const Token *Parser::endOfElement(const Token *p, const Token *list_end) {
  while (p < list_end && !p->is(Tok::Comma) && !p->is(Tok::Semi)) {
    if (p->is(Tok::LParen) || p->is(Tok::LBracket) || p->is(Tok::LBrace)) {
      p = afterBracket(p);
      continue;
    }
    if (p->is(Tok::Less) && (p[-1].is(Tok::Identifier) || p[-1].is(Tok::Template)))
      if (const Token *after = afterTemplateArgs(p); after && after <= list_end) {
        p = after;
        continue;
      }
    ++p;
  }
  return std::min(p, list_end);
}

// The packs that `p` to `end` name, except those of expansions inside of it.
void Parser::findPacks(const Token *p, const Token *end, std::vector<const PackDecl *> &found) {
  auto find_in_list = [&](const Token *q, const Token *list_end) {
    while (q < list_end) {
      const Token *e = endOfElement(q, list_end);
      if (e == q) {
        ++q;
        continue;
      }
      // One of "[...x = pattern]" is an expansion too.
      if (!e[-1].is(Tok::Ellipsis) && !q->is(Tok::Ellipsis) && !(q->is(Tok::Amp) && q[1].is(Tok::Ellipsis)))
        findPacks(q, e, found);
      q = e + 1;
    }
  };
  while (p < end) {
    if (p->is(Tok::LParen) || p->is(Tok::LBracket) || p->is(Tok::LBrace)) {
      const Token *after = afterBracket(p);
      find_in_list(p + 1, after - 1);
      p = after;
      continue;
    }
    bool half = false;
    if (mayOpenTemplateArgs(p))
      if (const Token *after = afterTemplateArgs(p, &half); after && after <= end) {
        find_in_list(p + 1, half ? after : after - 1);
        p = after;
        continue;
      }
    if (p->is(Tok::Sizeof) && p[1].is(Tok::Ellipsis)) {
      p = afterBracket(p + 2);
      continue;
    }
    if (p->is(Tok::Identifier) && !p[-1].is(Tok::Dot) && !p[-1].is(Tok::Arrow) && !p[-1].is(Tok::ColonColon)) {
      const bool outer = std::exchange(is_probing_names, true);
      const Decl *d = findUnqualified(p->ident);
      is_probing_names = outer;
      if (d && d->kind == DeclKind::Pack)
        found.push_back(static_cast<const PackDecl *>(d));
    }
    ++p;
  }
}

// The ellipsis behind the element of a list that begins at `start`, or null.
const Token *Parser::ellipsisAfter(const Token *start) {
  if (!num_packs)
    return nullptr;
  // Behind "[...](...)" comes the body of a lambda, and not that of a constructor.
  bool is_lambda = false;
  for (const Token *p = start; !p->is(Tok::Eof);) {
    is_lambda |= p->is(Tok::LBracket);
    switch (p->kind) {
    case Tok::Sizeof:
      p = p[1].is(Tok::Ellipsis) ? afterBracket(p + 2) : p + 1;
      continue;
    case Tok::Ellipsis:
      return p;
    case Tok::LParen:
    case Tok::LBracket:
    case Tok::LBrace:
      if (p != start && p->is(Tok::LBrace) && (p[-1].is(Tok::RParen) || p[-1].is(Tok::RBrace)) && !is_lambda)
        return nullptr;
      p = afterBracket(p);
      continue;
    case Tok::RParen:
    case Tok::RBracket:
    case Tok::RBrace:
    case Tok::Semi:
    case Tok::Comma:
      return nullptr;
    case Tok::Greater:
    case Tok::GreaterGreater:
      if (is_greater_end)
        return nullptr;
      break;
    case Tok::Less:
      if (p > start && (mayOpenTemplateArgs(p) || isCastKeyword(p[-1].kind)))
        if (const Token *after = afterTemplateArgs(p)) {
          p = after;
          continue;
        }
      break;
    default:
      break;
    }
    ++p;
  }
  return nullptr;
}

// The number of elements of the packs from `start` to `end`; fails if there are none.
size_t Parser::packSize(const Token *start, const Token *end) {
  std::vector<const PackDecl *> found;
  findPacks(start, end, found);
  if (found.empty()) {
    fail(start->loc, "pack expansion does not contain any unexpanded parameter packs");
    return 0;
  }
  // A pack that an expansion around this one goes through has a type for each of its elements, but no pack in it.
  for (const PackDecl *p : found)
    if (p->elements.size() != found[0]->elements.size()) {
      fail(start->loc, "pack expansion contains parameter packs '" + std::string(found[0]->name->name) + "' and '" +
                           std::string(p->name->name) + "' that have different lengths");
      return 0;
    }
  return found[0]->elements.size();
}

NodeId Parser::parseSizeofPack() {
  const SourceLoc loc = t->loc;
  next();
  expect(Tok::LParen);
  if (!at(Tok::Identifier)) {
    fail(t->loc, "expected the name of a pack");
    return errorNode(loc);
  }
  const bool outer = std::exchange(is_probing_names, true);
  const Decl *d = findUnqualified(t->ident);
  is_probing_names = outer;
  if (!d || d->kind != DeclKind::Pack) {
    fail(t->loc, "'" + std::string(t->ident->name) + "' does not refer to the name of a parameter pack");
    return errorNode(loc);
  }
  next();
  expect(Tok::RParen);
  return constant(static_cast<const PackDecl *>(d)->elements.size(), types.sizeType(), loc);
}

// The ellipsis of a fold that is in parentheses from `p` to `close`, or null.
const Token *Parser::ellipsisOfFold(const Token *p, const Token *close) {
  while (num_packs && p < close) {
    if (p->is(Tok::Ellipsis) && !p[-1].is(Tok::Sizeof))
      return p;
    const Token *after = mayOpenTemplateArgs(p) ? afterTemplateArgs(p) : nullptr;
    p = after ? after : p->is(Tok::LParen) || p->is(Tok::LBracket) || p->is(Tok::LBrace) ? afterBracket(p) : p + 1;
  }
  return nullptr;
}

// Behind "(": an expression, or one of (... op pack), (pack op ...), (init op ... op pack), (pack op ... op init).
// The parentheses of a fold do not count for its only element: `paren` becomes 0.
NodeId Parser::parseFoldOrExpression(unsigned &paren) {
  const Token *const close = afterBracket(t - 1) - 1, *const dots = ellipsisOfFold(t, close);
  if (!dots)
    return parseExpression();
  const SourceLoc loc = t->loc;
  const bool begins = dots == t, ends = dots + 1 == close;
  if (begins && ends) {
    fail(loc, "expected expression");
    return errorNode(loc);
  }
  const Tok op = (begins ? dots + 1 : dots - 1)->kind;
  if (!begins && !ends && dots[1].kind != op) {
    fail(dots->loc, "operators in fold expression must be the same");
    return errorNode(loc);
  }
  const Token *const left = t, *const right = dots + 2;
  auto combine = [&](NodeId a, NodeId b) {
    if (failed())
      return errorNode(loc);
    if (op == Tok::Comma)
      return commaCXX(a, b, loc);
    if (op == Tok::Equal)
      return assignCXX(a, b, loc);
    if (assignmentOperator(op) != NodeKind::Null)
      return compoundAssignCXX(op, a, b, loc);
    return binaryOperator(op, a, b, loc);
  };
  // The operands are cast-expressions.
  auto parse_at = [&](const Token *p, int32_t index) {
    const PackIndexGuard guard(*this, index);
    t = p;
    return parseCast();
  };
  NodeId result = NodeId::None;
  std::vector<const PackDecl *> in_left;
  if (!begins)
    findPacks(left, dots - 1, in_left);
  const bool is_right = !begins && !in_left.empty();
  const Token *const pattern = is_right ? left : right;
  const Token *const pattern_end = is_right ? dots - 1 : close;
  const size_t size = packSize(pattern, pattern_end);
  if (failed())
    return errorNode(loc);
  if (is_right) {
    // (x1 op (x2 op init)), but evaluated from the left.
    std::vector<NodeId> values;
    for (size_t i = 0; i != size && !failed(); ++i)
      values.push_back(parse_at(left, i));
    if (!ends)
      values.push_back(parse_at(right, pack_index));
    for (size_t i = values.size(); i-- && !failed();)
      result = result == NodeId::None ? values[i] : combine(values[i], result);
  } else {
    if (!begins)
      result = parse_at(left, pack_index);
    for (size_t i = 0; i != size && !failed(); ++i) {
      NodeId value = parse_at(right, i);
      result = result == NodeId::None ? value : combine(result, value);
    }
  }
  t = close;
  if (failed())
    return errorNode(loc);
  if (size == 1 && (begins || ends))
    paren = 0;
  if (result != NodeId::None)
    return result;
  if (op == Tok::AmpAmp || op == Tok::PipePipe)
    return constant(op == Tok::AmpAmp, types.get(TypeKind::Bool), loc);
  if (op == Tok::Comma)
    return toVoid(constant(0, types.intType(), loc));
  fail(loc, "unary fold expression has empty expansion for an operator with no fallback value");
  return errorNode(loc);
}
