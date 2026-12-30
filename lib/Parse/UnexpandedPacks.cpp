//===- UnexpandedPacks.cpp - Packs that nothing expands -------------------===//
// An instantiation finds them only if there is one. This goes over the tokens of each declaration of the file with a
// pack: what names one has to be in front of an ellipsis. Where the tokens can mean two things nothing is reported.
#include "Parse/Parser.h"

using namespace lamvil;
using namespace lamvil::hir;

namespace lamvil::hir {
class UnexpandedPacks {
  Parser &p;
  struct Name {
    const Identifier *name;
    // Something else with the name of a pack hides it.
    bool is_pack, is_type = false;
  };
  std::vector<Name> names;
  struct Use {
    const Token *token;
    // The index of the pack in `names`.
    size_t pack;
  };
  // Those that no ellipsis is behind so far.
  std::vector<Use> uses;
  // Packs before this one are declared outside of the innermost lambda: what is around it can expand them.
  size_t first_own = 0;
  unsigned num_blocks = 0;
  enum class Place { File, Class, Block };

public:
  explicit UnexpandedPacks(Parser &p) : p(p) {}
  void checkFile();

private:
  int64_t packOf(const Identifier *id) const {
    for (size_t i = names.size(); i--;)
      if (names[i].name == id)
        return names[i].is_pack ? int64_t(i) : -1;
    return -1;
  }
  void hide(const Token *name) {
    if (name && packOf(name->ident) >= 0)
      names.push_back({name->ident, false});
  }
  static bool isMemberName(const Token *q) {
    if (q[-1].is(Tok::Template))
      --q;
    return q[-1].is(Tok::Dot) || q[-1].is(Tok::Arrow) || q[-1].is(Tok::ColonColon) || q[-1].is(Tok::Goto);
  }
  const Token *afterArguments(const Token *q, bool *half = nullptr) {
    if (!p.mayOpenTemplateArgs(q) && !(q->is(Tok::Less) && p.isCastKeyword(q[-1].kind)))
      return nullptr;
    return p.afterTemplateArgs(q, half);
  }
  // `half`: it ends in the middle of the token there, which is ">>".
  const Token *afterGroup(const Token *q, bool *half = nullptr) {
    if (const Token *after = afterArguments(q, half))
      return after;
    return p.afterBracket(q) == q ? q + 1 : p.afterBracket(q);
  }
  const Token *afterConstraint(const Token *q) {
    p.t = q + 1;
    p.skipConstraint();
    return p.t;
  }
  bool isKeywordOfType(const Token &q) { return !q.is(Tok::Identifier) && p.isTypeStart(q); }
  bool isLambda(const Token *q);
  bool isCall(const Token *q, const Token *end);
  // Those that types cannot end with.
  static bool isFoldOperator(Tok k) {
    return k == Tok::Plus || k == Tok::Minus || k == Tok::Pipe || k == Tok::PipePipe || k == Tok::Slash;
  }
  void report(const char *what, const Token *start, size_t first);
  void checkUnit(const char *what, const Token *q, const Token *end);
  bool checkElement(const Token *&q, const Token *end, bool may_declare);
  void checkList(const Token *q, const Token *end, bool may_declare);
  const Token *checkLambda(const Token *q);
  const Token *checkRequires(const Token *q);
  const Token *declaredName(const Token *q, const Token *end);
  void checkParameters(const Token *open, bool is_nested = false);
  void checkTemplateParams(const Token *open, bool is_nested = false);
  void checkCondition(const Token *open);
  void checkBlock(const Token *open);
  const Token *checkStatement(const Token *q, const Token *end);
  bool isDeclaration(const Token *q, const Token *end);
  void checkDeclarations(const Token *q, const Token *end, Place place);
  void checkDeclaration(const Token *q, const Token *after, const Token *body, Place place);
  void checkDeclarators(const Token *q, const Token *end, Place place, bool is_function);
  void checkClass(const Token *q, const Token *open);
  void checkBody(const Token *q);
  void checkFrom(const Token *q, const Token *end, std::span<const Token *const> &packs);
};
} // namespace lamvil::hir

//===----------------------------------------------------------------------===//
// Expressions and types
//===----------------------------------------------------------------------===//

// Reports the uses from `first` on, except of packs that an ellipsis behind a lambda can expand.
void UnexpandedPacks::report(const char *what, const Token *start, size_t first) {
  std::vector<std::string> packs;
  bool is_known = false;
  for (size_t i = first; i < uses.size();) {
    if (uses[i].pack < first_own) {
      ++i;
      continue;
    }
    is_known |= p.unexpanded_packs.contains(uses[i].token->loc);
    const std::string name = "'" + std::string(uses[i].token->ident->name) + "'";
    if (!std::ranges::count(packs, name))
      packs.push_back(name);
    uses.erase(uses.begin() + i);
  }
  if (packs.empty() || is_known || p.failed())
    return;
  std::string text = packs.size() == 1 ? " " : "s ";
  for (size_t i = 0; i != std::min<size_t>(packs.size(), 2); ++i)
    text += (!i ? "" : packs.size() == 2 ? " and " : ", ") + packs[i];
  p.complain(start->loc,
             std::string(what) + " contains unexpanded parameter pack" + text + (packs.size() > 2 ? ", ..." : ""));
}

void UnexpandedPacks::checkUnit(const char *what, const Token *q, const Token *end) {
  const size_t first = uses.size();
  checkList(q, end, false);
  report(what, q, first);
}

bool UnexpandedPacks::isLambda(const Token *q) {
  if (!q->is(Tok::LBracket) || !p.isLambdaAt(q))
    return false;
  // new int *[]{x}
  const Token *type = q - 1;
  while (type->is(Tok::Star) || type->is(Tok::Const) || type->is(Tok::Volatile))
    --type;
  if ((type != q - 1 && (type->is(Tok::Identifier) || type->is(Tok::Greater))) || isKeywordOfType(*type))
    return false;
  const Token &before = q[-1];
  if (!before.is(Tok::RParen))
    return !before.is(Tok::Identifier) && !before.is(Tok::RBracket) && !before.is(Tok::This) &&
           !before.is(Tok::String) && !before.is(Tok::RBrace) && !before.is(Tok::Greater) && !before.is(Tok::Delete);
  // (void)[] {}, and not (a)[i].
  const Token *after = p.afterBracket(q);
  if (after->is(Tok::Less))
    return true;
  if (after->is(Tok::LParen))
    after = p.afterBracket(after);
  return after->is(Tok::LBrace) || after->is(Tok::Mutable) || after->is(Tok::Noexcept) || after->is(Tok::Constexpr);
}

// Up to a comma or semicolon. Returns whether it is an expansion.
bool UnexpandedPacks::checkElement(const Token *&q, const Token *end, bool may_declare) {
  bool is_expansion = false;
  const size_t first = uses.size();
  size_t num_left = 0;
  while (q < end && !q->is(Tok::Comma) && !q->is(Tok::Semi) && !p.failed()) {
    if (q->is(Tok::Sizeof) && q[1].is(Tok::Ellipsis)) {
      q = p.afterBracket(q + 2);
    } else if (q->is(Tok::Ellipsis)) {
      is_expansion = true;
      if (q[-1].kind == q[1].kind && isPunctuator(q[1].kind) && !q[1].is(Tok::RParen))
        num_left = uses.size() - first;
      if (may_declare && q[1].is(Tok::Identifier) && q + 1 < end)
        names.push_back({(++q)->ident, true, q[-2].is(Tok::Class) || q[-2].is(Tok::Typename)});
      ++q;
    } else if (q->is(Tok::Identifier)) {
      if (const int64_t pack = isMemberName(q) ? -1 : packOf(q->ident); pack >= 0)
        uses.push_back({q, size_t(pack)});
      ++q;
    } else if (q->is(Tok::Requires)) {
      q = checkRequires(q);
    } else if (q->is(Tok::Attribute) || (q->is(Tok::LBracket) && q[1].is(Tok::LBracket))) {
      q = q->is(Tok::Attribute) ? p.afterBracket(q + 1) : p.afterBracket(q);
    } else if (isLambda(q)) {
      q = checkLambda(q);
    } else if (q->is(Tok::LParen) && q[1].is(Tok::LBrace) && !q[-1].is(Tok::Identifier) && !q[-1].is(Tok::Greater)) {
      checkBlock(q + 1);
      q = p.afterBracket(q);
    } else {
      bool half = false;
      const Token *const after = afterGroup(q, &half);
      if (after != q + 1) {
        // T (&...x)[2], T (A::*...)()
        const Token *const last = after - 2;
        const bool is_declarator =
            q->is(Tok::LParen) &&
            (((q[1].is(Tok::Amp) || q[1].is(Tok::AmpAmp) || q[1].is(Tok::Star)) && q[2].is(Tok::Ellipsis)) ||
             (last->is(Tok::Ellipsis) &&
              (last[-1].is(Tok::Amp) || last[-1].is(Tok::AmpAmp) || last[-1].is(Tok::Star))));
        checkList(q + 1, std::min(half ? after : after - 1, end),
                  is_declarator || (may_declare && !q->is(Tok::LBracket)));
        is_expansion |= is_declarator;
      }
      q = after;
    }
  }
  q = std::min(q, end);
  if (num_left && uses.size() > first + num_left)
    p.complain(uses[first].token->loc, "binary fold expression has unexpanded parameter packs in both operands");
  return is_expansion;
}

// Whether it is surely an expression: f(int...) can be a type.
bool UnexpandedPacks::isCall(const Token *q, const Token *end) {
  if (!end[-1].is(Tok::RParen))
    return end[-1].is(Tok::RBrace);
  const Token &before = p.tokens[end[-1].match - 1];
  return before.is(Tok::RBrace) || before.is(Tok::RParen) || (q->is(Tok::Identifier) && before.is(Tok::Identifier));
}

void UnexpandedPacks::checkList(const Token *q, const Token *end, bool may_declare) {
  const Token *const start = q;
  // Of the element before.
  size_t previous = uses.size();
  const Token *before = q;
  bool is_left_fold = false;
  while (q < end && !p.failed()) {
    size_t first = uses.size();
    const Token *const element = q;
    if (checkElement(q, end, may_declare)) {
      // (x, ...) and (..., x)
      if (element->is(Tok::Ellipsis) && q == element + 1) {
        is_left_fold = element == start;
        first = previous;
        if (num_blocks && !is_left_fold && isCall(before, element - 1) && uses.size() == previous)
          p.complain(element->loc, "pack expansion does not contain any unexpanded parameter packs");
      } else if (num_blocks && uses.size() == first &&
                 ((q[-1].is(Tok::Ellipsis) && (isCall(element, q - 1) || isFoldOperator(q[-2].kind))) ||
                  (element->is(Tok::Ellipsis) && isFoldOperator(element[1].kind)))) {
        p.complain(q[-1].is(Tok::Ellipsis) ? q[-1].loc : element->loc,
                   "pack expansion does not contain any unexpanded parameter packs");
      }
      uses.resize(first);
    } else if (is_left_fold) {
      uses.resize(first);
    }
    previous = first, before = element;
    ++q;
  }
}

const Token *UnexpandedPacks::checkLambda(const Token *q) {
  const Token *const close = p.afterBracket(q) - 1;
  const size_t num_names = names.size();
  for (++q; q < close && !p.failed(); ++q) {
    const Token *const start = q;
    q = p.endOfElement(q, close);
    const Token *name = start + start->is(Tok::Amp);
    const bool is_pack = name->is(Tok::Ellipsis);
    name += is_pack;
    const bool has_value = name->is(Tok::Identifier) && name + 1 < q && !name[1].is(Tok::Ellipsis);
    if (is_pack && !has_value) {
      p.complain(start->loc, "ellipsis in pack capture must appear after the name of the capture");
      continue;
    }
    if (has_value && !is_pack && q[-1].is(Tok::Ellipsis))
      p.complain(start->loc, "ellipsis in pack init-capture must appear before the name of the capture");
    const size_t first = uses.size();
    const Token *element = has_value ? name + 1 : start;
    if (checkElement(element, q, false) || is_pack)
      uses.resize(first);
    if (has_value && is_pack)
      names.push_back({name->ident, true});
    else if (has_value)
      hide(name);
  }
  const size_t outer = std::exchange(first_own, num_names), first = uses.size();
  q = close + 1;
  if (q->is(Tok::Less)) {
    checkTemplateParams(q);
    q = p.afterTemplateArgs(q);
  }
  while (q && !q->is(Tok::LBrace) && !q->is(Tok::Semi) && !q->is(Tok::Eof) && !p.failed()) {
    if (q->is(Tok::LParen) && !q[-1].is(Tok::Noexcept) && !q[-1].is(Tok::Decltype)) {
      checkParameters(q);
      q = p.afterBracket(q);
      continue;
    }
    const Token *const next = q->is(Tok::Requires) ? afterConstraint(q) : afterGroup(q);
    checkList(q + q->is(Tok::Requires), next, false);
    q = next;
  }
  report("declaration type", close + 1, first);
  if (q && q->is(Tok::LBrace)) {
    checkBlock(q);
    q = p.afterBracket(q);
  }
  first_own = outer;
  names.resize(num_names);
  return q ? q : close + 1;
}

// Of an expression, not a clause.
const Token *UnexpandedPacks::checkRequires(const Token *q) {
  ++q;
  const size_t num_names = names.size();
  if (q->is(Tok::LParen) && p.afterBracket(q)->is(Tok::LBrace)) {
    checkParameters(q, true);
    q = p.afterBracket(q);
  }
  if (q->is(Tok::LBrace)) {
    checkList(q + 1, p.afterBracket(q) - 1, false);
    q = p.afterBracket(q);
  }
  names.resize(num_names);
  return q;
}

//===----------------------------------------------------------------------===//
// Declarations
//===----------------------------------------------------------------------===//

// The name behind a type, or null if there is no type in front of a name. "auto [a, b]": the bracket.
const Token *UnexpandedPacks::declaredName(const Token *q, const Token *end) {
  bool has_type = false, has_auto = false;
  for (; q < end; ++q) {
    if (q->isQualifier() || q->is(Tok::Static) || q->is(Tok::Extern) || q->is(Tok::Constexpr) ||
        q->is(Tok::Constinit) || q->is(Tok::ThreadLocal) || q->is(Tok::Thread) || q->is(Tok::Register) ||
        q->is(Tok::Typename) || q->is(Tok::Extension) || q->is(Tok::Struct) || q->is(Tok::Class) || q->is(Tok::Union) ||
        q->is(Tok::Enum) || q->is(Tok::Inline)) {
      continue;
    } else if (q->is(Tok::LBracket) && q[1].is(Tok::LBracket)) {
      q = p.afterBracket(q) - 1;
    } else if ((q->is(Tok::Attribute) || q->is(Tok::Alignas)) && q[1].is(Tok::LParen)) {
      q = p.afterBracket(q + 1) - 1;
    } else if (!has_type && (q->is(Tok::Identifier) || q->is(Tok::ColonColon) || q->is(Tok::Decltype))) {
      for (; q < end &&
             (q->is(Tok::Identifier) || q->is(Tok::ColonColon) || q->is(Tok::Template) || q->is(Tok::Decltype));) {
        const bool is_name = !q->is(Tok::ColonColon) && !q->is(Tok::Template);
        q = q->is(Tok::Decltype) ? p.afterBracket(q + 1) : q + 1;
        if (const Token *after = is_name ? afterArguments(q) : nullptr)
          q = after;
        if (is_name && !q->is(Tok::ColonColon))
          break;
      }
      --q;
      has_type = true;
    } else if (q->is(Tok::Auto) || (isKeyword(q->kind) && p.isTypeStart(*q))) {
      has_auto |= q->is(Tok::Auto);
      has_type = true;
    } else {
      break;
    }
  }
  while (q < end && (q->is(Tok::Star) || q->is(Tok::Amp) || q->is(Tok::AmpAmp) || q->isQualifier()))
    ++q;
  if (!has_type || q >= end)
    return nullptr;
  if (has_auto && q->is(Tok::LBracket))
    return q;
  if (q->is(Tok::LParen) && (q[1].is(Tok::Star) || q[1].is(Tok::Amp) || q[1].is(Tok::AmpAmp)) &&
      q[2].is(Tok::Identifier))
    return q + 2;
  const Tok after = q[1].kind;
  return q->is(Tok::Identifier) && (q + 1 == end || after == Tok::Equal || after == Tok::Semi || after == Tok::Comma ||
                                    after == Tok::RParen || after == Tok::Colon || after == Tok::LBrace ||
                                    after == Tok::LParen || after == Tok::LBracket)
             ? q
             : nullptr;
}

// `is_nested`: of an expression, which can be an expansion.
void UnexpandedPacks::checkParameters(const Token *open, bool is_nested) {
  const Token *const close = p.afterBracket(open) - 1;
  for (const Token *q = open + 1; q < close && !p.failed(); ++q) {
    const Token *const start = q;
    q = p.endOfElement(q, close);
    const Token *value = start;
    while (value < q && !value->is(Tok::Equal))
      value = afterGroup(value);
    const size_t first = uses.size();
    const Token *element = start;
    hide(declaredName(start, std::min(value, q)));
    if (checkElement(element, std::min(value, q), true)) {
      if (const Token *dots = value - 2; value == q && dots > start && dots->is(Tok::Ellipsis) &&
                                         dots[1].is(Tok::Identifier) && uses.size() == first &&
                                         !p.contains(start, dots, Tok::Auto) &&
                                         !(start->is(Tok::Identifier) && start->ident->name.starts_with("__")) &&
                                         !p.contains(start, dots, Tok::LParen))
        p.complain(dots->loc, "type '" + p.spellingOfName(start, dots) +
                                  "' of function parameter pack does not contain any unexpanded parameter packs");
      // T (&) ..., T x ...: like "..." of C.
      const bool is_unnamed =
          q[-2].is(Tok::RParen) && (q[-3].is(Tok::Amp) || q[-3].is(Tok::AmpAmp) || q[-3].is(Tok::Star));
      if (!q[-1].is(Tok::Ellipsis) || !(is_unnamed || declaredName(start, q - 1)))
        uses.resize(first);
    }
    if (!is_nested)
      report("declaration type", start, first);
    if (value < q)
      checkUnit("default argument", value + 1, q);
  }
}

// `is_nested`: of a template parameter, which can be an expansion.
void UnexpandedPacks::checkTemplateParams(const Token *open, bool is_nested) {
  const Token *const after = p.afterTemplateArgs(open);
  if (!after)
    return;
  for (const Token *q = open + 1; q < after - 1 && !p.failed(); ++q) {
    const Token *start = q;
    const size_t first = uses.size();
    q = p.endOfElement(q, after - 1);
    while (start->is(Tok::Template) && start[1].is(Tok::Less)) {
      const size_t num_names = names.size();
      checkTemplateParams(start + 1, true);
      names.resize(num_names);
      start = p.afterTemplateArgs(start + 1);
      if (!start)
        return;
    }
    const Token *value = start;
    while (value < q && !value->is(Tok::Equal))
      value = afterGroup(value);
    const Token *element = start;
    if ((start->is(Tok::Class) || start->is(Tok::Typename)) && start[1].is(Tok::Identifier) && start + 2 >= value)
      hide(start + 1);
    else
      hide(declaredName(start, std::min(value, q)));
    if (checkElement(element, std::min(value, q), true))
      uses.resize(first);
    if (!is_nested)
      report("non-type template parameter type", start, first);
    if (value < q && is_nested)
      checkList(value + 1, q, false);
    else if (value < q)
      checkUnit("default argument", value + 1, q);
  }
}

// Between the braces of a namespace or class.
void UnexpandedPacks::checkDeclarations(const Token *q, const Token *end, Place place) {
  // The bodies of functions see all members.
  for (const Token *a = q, *body, *after; place == Place::Class && a < end; a = after == a ? a + 1 : after) {
    after = p.endOfMember(a, body);
    hide(declaredName(a, body ? body : after - 1));
  }
  while (q < end && !p.failed()) {
    const Token *body, *const after = p.endOfMember(q, body);
    checkDeclaration(q, std::min(after, end), body, place);
    q = after == q ? q + 1 : after;
  }
}

// `after`: behind the semicolon or brace. `body`: that of a function, or null.
void UnexpandedPacks::checkDeclaration(const Token *q, const Token *after, const Token *body, Place place) {
  const size_t num_names = names.size();
  while (q < after && !p.failed()) {
    if (q->is(Tok::Template) && q[1].is(Tok::Less)) {
      checkTemplateParams(q + 1);
      q = p.afterTemplateArgs(q + 1);
      if (!q)
        break;
      if (q->is(Tok::Requires)) {
        const Token *const start = q + 1;
        q = afterConstraint(q);
        checkUnit("requires clause", start, q);
      }
    } else if (q->is(Tok::LBracket) && q[1].is(Tok::LBracket)) {
      q = p.afterBracket(q);
    } else if (q->is(Tok::PragmaBegin)) {
      while (q < after && !q->is(Tok::PragmaEnd))
        ++q;
      ++q;
    } else {
      break;
    }
  }
  if (!q || q >= after || p.failed()) {
    names.resize(num_names);
    return;
  }
  const Token *const end = body ? body : after - 1;
  const Token *open = nullptr;
  for (const Token *a = q; !body && !open && a < end && !a->is(Tok::Equal); a = afterGroup(a)) {
    if (a->is(Tok::LParen) && !a[-1].is(Tok::Alignas) && !a[-1].is(Tok::Attribute))
      break;
    open = p.openOfClass(a);
  }
  const Token *kept = nullptr;
  switch (q->kind) {
  case Tok::Public:
  case Tok::Private:
  case Tok::Protected:
  case Tok::Namespace:
  case Tok::Asm:
    break;
  case Tok::StaticAssert:
    checkUnit("static assertion", q + 1, end);
    break;
  case Tok::Using:
    if (q[1].is(Tok::Identifier) && !q[2].is(Tok::ColonColon)) {
      while (q < end && !q->is(Tok::Equal))
        ++q;
      checkUnit("declaration type", q + 1, end);
    } else if (!q[1].is(Tok::Namespace)) {
      checkUnit("using declaration", q + 1, end);
    }
    break;
  case Tok::Enum:
    for (; q < end && !q->is(Tok::LBrace); ++q)
      ;
    if (q < end)
      for (const Token *const close = p.afterBracket(q++) - 1; q < close && !p.failed(); ++q) {
        const Token *const start = q;
        q = p.endOfElement(q, close);
        checkUnit("enumerator value", start, q);
      }
    break;
  case Tok::Friend:
    if (!body && !p.contains(q, end, Tok::LParen)) {
      checkUnit("friend declaration", q + 1, end);
      break;
    }
    [[fallthrough]];
  default:
    if (open) {
      checkClass(q, open);
      break;
    }
    if (place == Place::Block)
      kept = declaredName(q, end);
    checkDeclarators(q, end, place, body);
    if (body && !p.failed())
      checkBody(body);
  }
  names.resize(num_names);
  // The rest of the block sees what it declares.
  if (kept && kept->is(Tok::LBracket)) {
    for (const Token *a = kept, *const close = p.afterBracket(kept); a < close; ++a)
      if (a->is(Tok::Identifier))
        names.push_back({a->ident, a[-1].is(Tok::Ellipsis)});
  } else {
    hide(kept);
  }
}

// From the type on, up to the semicolon or body.
void UnexpandedPacks::checkDeclarators(const Token *q, const Token *end, Place place, bool is_function) {
  const char *const what =
      place == Place::Class && !p.contains(q, end, Tok::LParen) ? "data member type" : "declaration type";
  bool has_params = false;
  hide(declaredName(q, end));
  while (q < end && !p.failed()) {
    // The type and what is declared.
    const Token *const start = q;
    const size_t first = uses.size();
    const Token *part = q;
    while (q < end && !q->is(Tok::Comma) && !q->is(Tok::Colon) && !q->is(Tok::LBrace) && !q->is(Tok::Requires) &&
           (!q->is(Tok::Equal) || q[-1].is(Tok::Operator))) {
      if (q->is(Tok::LParen) && !has_params &&
          (q[-1].is(Tok::Identifier) || q[-1].is(Tok::RParen) || q[-1].is(Tok::Greater) ||
           (q[-2].is(Tok::Operator) || q[-1].is(Tok::RBracket)))) {
        // T x(y)
        if (place == Place::Block && !is_function && !declaredName(q + 1, p.afterBracket(q) - 1))
          break;
        has_params = true;
        checkList(part, q, false);
        report(what, start, first);
        checkParameters(q);
        part = q = p.afterBracket(q);
        continue;
      }
      q = q->is(Tok::Sizeof) && q[1].is(Tok::Ellipsis) ? p.afterBracket(q + 2) : afterGroup(q);
    }
    checkList(part, q, false);
    report(what, start, first);
    const Token *const value = q;
    const bool is_width = q->is(Tok::Colon), is_requires = q->is(Tok::Requires);
    if (q >= end || is_requires) {
      if (is_requires)
        checkUnit("requires clause", q + 1, end);
      return;
    }
    if (!q->is(Tok::Comma)) {
      q = p.endOfElement(q, end);
      const size_t before = uses.size();
      checkList(value, q, false);
      report(is_width ? "bit-field size" : "initializer", value + !value->is(Tok::LBrace), before);
    }
    ++q;
  }
}

// `q`: the first word.
void UnexpandedPacks::checkClass(const Token *q, const Token *open) {
  for (; q < open && !q->is(Tok::Colon); q = afterGroup(q))
    if (q->is(Tok::Alignas))
      checkUnit("expression", q + 2, p.afterBracket(q + 1) - 1);
  while (q < open && !p.failed()) {
    const Token *const start = ++q;
    q = p.endOfElement(q, open);
    checkUnit("base type", start, q);
  }
  checkDeclarations(open + 1, p.afterBracket(open) - 1, Place::Class);
}

// Of a function, from the initializers of a constructor on.
void UnexpandedPacks::checkBody(const Token *q) {
  const bool is_try = q->is(Tok::Try);
  q += is_try;
  while ((q->is(Tok::Colon) || q->is(Tok::Comma)) && !p.failed()) {
    const Token *const start = ++q;
    while (!q->is(Tok::LParen) && !q->is(Tok::LBrace) && !q->is(Tok::Eof))
      q = afterGroup(q);
    q = p.afterBracket(q);
    q += q->is(Tok::Ellipsis);
    // A member can have the name of a parameter.
    const int64_t pack = start->is(Tok::Identifier) && !start[1].is(Tok::Less) ? packOf(start->ident) : -1;
    checkUnit("initializer", start + (pack >= 0 && !names[pack].is_type), q);
  }
  if (!q->is(Tok::LBrace))
    return;
  checkBlock(q);
  q = p.afterBracket(q);
  while (is_try && q->is(Tok::Catch) && !p.failed()) {
    checkUnit("exception type", q + 2, p.afterBracket(q + 1) - 1);
    q = p.afterBracket(q + 1);
    checkBlock(q);
    q = p.afterBracket(q);
  }
}

//===----------------------------------------------------------------------===//
// Statements
//===----------------------------------------------------------------------===//

bool UnexpandedPacks::isDeclaration(const Token *q, const Token *end) {
  switch (q->kind) {
  case Tok::StaticAssert:
  case Tok::Using:
  case Tok::Typedef:
  case Tok::Struct:
  case Tok::Class:
  case Tok::Union:
  case Tok::Enum:
  case Tok::Template:
  case Tok::Namespace:
  case Tok::Static:
  case Tok::Extern:
    return true;
  default:
    return declaredName(q, end);
  }
}

void UnexpandedPacks::checkBlock(const Token *open) {
  const size_t num_names = names.size();
  const Token *const end = p.afterBracket(open) - 1;
  ++num_blocks;
  for (const Token *q = open + 1; q < end && !p.failed();)
    q = checkStatement(q, end);
  --num_blocks;
  names.resize(num_names);
}

// What is between the parentheses of a condition or loop.
void UnexpandedPacks::checkCondition(const Token *open) {
  const Token *const end = p.afterBracket(open) - 1;
  for (const Token *q = open + 1; q < end && !p.failed(); ++q) {
    const Token *const start = q;
    while (q < end && !q->is(Tok::Semi))
      q = afterGroup(q);
    const Token *colon = start;
    while (colon < q && !colon->is(Tok::Colon) && !colon->is(Tok::Question))
      colon = afterGroup(colon);
    if (colon < q && colon->is(Tok::Colon)) {
      checkUnit("expression", colon + 1, q);
      checkDeclaration(start, colon + 1, nullptr, Place::Block);
    } else if (isDeclaration(start, q)) {
      checkDeclaration(start, q + 1, nullptr, Place::Block);
    } else {
      checkUnit("expression", start, q);
    }
  }
}

const Token *UnexpandedPacks::checkStatement(const Token *q, const Token *end) {
  while (q->is(Tok::LBracket) && q[1].is(Tok::LBracket))
    q = p.afterBracket(q);
  if (q->is(Tok::PragmaBegin)) {
    while (q < end && !q->is(Tok::PragmaEnd))
      ++q;
    return q + 1;
  }
  const Token *const start = q, *const after = std::min(p.afterStatement(q), end);
  const size_t num_names = names.size();
  switch (q->kind) {
  case Tok::LBrace:
    checkBlock(q);
    return after;
  case Tok::If:
  case Tok::While:
  case Tok::For:
  case Tok::Switch:
    while (q < end && !q->is(Tok::LParen) && !q->is(Tok::LBrace))
      ++q;
    if (q->is(Tok::LParen)) {
      checkCondition(q);
      q = p.afterBracket(q);
    }
    q = checkStatement(q, end);
    if (start->is(Tok::If) && q->is(Tok::Else))
      q = checkStatement(q + 1, end);
    names.resize(num_names);
    return after;
  case Tok::Do:
    q = checkStatement(q + 1, end);
    if (q->is(Tok::While))
      checkCondition(q + 1);
    return after;
  case Tok::Try:
    checkBody(q);
    return after;
  case Tok::Case:
  case Tok::Default:
    for (++q; q < end && !q->is(Tok::Colon);)
      q = q->is(Tok::Question) ? q + 3 : afterGroup(q);
    checkUnit("expression", start + 1, q);
    return q + 1 < end ? checkStatement(q + 1, end) : end;
  case Tok::Goto:
  case Tok::Break:
  case Tok::Continue:
  case Tok::Asm:
  case Tok::Semi:
    return after;
  case Tok::Return:
  case Tok::CoReturn:
    checkUnit("expression", q + 1, after - 1);
    return after;
  default:
    if (q->is(Tok::Identifier) && q[1].is(Tok::Colon))
      return q + 2 < end ? checkStatement(q + 2, end) : end;
    if (isDeclaration(q, after - 1))
      checkDeclaration(q, after, nullptr, Place::Block);
    else
      checkUnit("expression", q, after - 1);
    return after;
  }
}

//===----------------------------------------------------------------------===//
// The file
//===----------------------------------------------------------------------===//

// Goes to the declarations in `packs`, the places in the file that declare a pack.
void UnexpandedPacks::checkFrom(const Token *q, const Token *end, std::span<const Token *const> &packs) {
  while (q < end && !packs.empty() && !p.failed()) {
    const Token *open = q;
    if (q->is(Tok::PragmaBegin)) {
      while (q < end && !q->is(Tok::PragmaEnd))
        ++q;
      ++q;
      continue;
    }
    while (open->is(Tok::Inline))
      ++open;
    if (open->is(Tok::Namespace) || (open->is(Tok::Extern) && open[1].is(Tok::String))) {
      while (!open->is(Tok::LBrace) && !open->is(Tok::Semi) && !open->is(Tok::Eof) && !open->is(Tok::LParen))
        ++open;
      if (open->is(Tok::LBrace)) {
        checkFrom(open + 1, p.afterBracket(open) - 1, packs);
        q = p.afterBracket(open);
        continue;
      }
    }
    const Token *body, *const after = p.endOfMember(q, body);
    if (packs[0] < after)
      checkDeclaration(q, after, body, Place::File);
    q = after == q ? q + 1 : after;
    while (!packs.empty() && packs[0] < q)
      packs = packs.subspan(1);
  }
}

void UnexpandedPacks::checkFile() {
  std::vector<const Token *> packs;
  for (const Token &a : std::span(p.tokens.begin(), p.tokens.end() - 1))
    if (a.is(Tok::Ellipsis) && (&a)[1].is(Tok::Identifier) && !p.diags.sources.isSystem(a.loc))
      packs.push_back(&a);
  std::span<const Token *const> rest = packs;
  checkFrom(p.tokens.begin(), p.tokens.end() - 1, rest);
}

void Parser::checkUnexpandedPacks() { UnexpandedPacks(*this).checkFile(); }
