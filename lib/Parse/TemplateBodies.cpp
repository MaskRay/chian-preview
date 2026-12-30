//===- TemplateBodies.cpp - Errors in templates that nothing has to use ---===//
// An instantiation reads the tokens of a template with arguments, which finds all errors of that instance. What is
// wrong for every argument is found here, once everything is emitted: statements that do not depend on parameters go
// through the parser like others, and of the rest the names have to exist.
#include "Parse/Parser.h"
#include "Parse/Templates.h"

namespace lamvil {
using namespace hir;

namespace hir {
class TemplateBodyChecker {
  Parser &p;
  using ScopeGuard = Parser::ScopeGuard;
  using Recovery = Parser::Recovery;
  using IdentifierSet = std::unordered_set<const Identifier *>;
  // Of a class template: names in its members that are declared somehow. With a base that is not known nothing is
  // wrong.
  IdentifierSet members;
  std::vector<const Record *> bases;
  // The same for the names in front of the body, and those of declarations that are not understood.
  IdentifierSet locals;
  // Variables whose type is known, but not the value.
  std::unordered_set<const Decl *> without_value;
  bool is_member = false, has_unknown_result = false;
  // Something brings names that nobody knows.
  bool has_unknown_names = false;
  // The members of *this are not all known.
  bool has_unknown_members = true;
  std::string class_name;
  // The parentheses behind the name of a function, or null if the class has it more than once or as a template.
  struct Parameters {
    const Token *open, *member;
  };
  // The functions of the class, and its destructor.
  std::unordered_map<const Identifier *, Parameters> parameters[2];
  // The class template that is read: its members are types without "typename".
  const Template *current = nullptr;

public:
  explicit TemplateBodyChecker(Parser &p) : p(p) {}
  void checkFunction(const Template &tmpl, const Template *first);
  void checkClass(const Template &tmpl);

private:
  Decl *find(const Token *q) {
    const bool outer = std::exchange(p.is_probing_names, true);
    Decl *d = p.findUnqualified(q->ident);
    p.is_probing_names = outer;
    return d;
  }
  // &&label
  static bool isLabelAddress(const Token *q) {
    return q->is(Tok::AmpAmp) && q[1].is(Tok::Identifier) && isPunctuator(q[-1].kind) && !q[-1].is(Tok::RParen) &&
           !q[-1].is(Tok::RBracket) && !q[-1].is(Tok::RBrace) && !q[-1].is(Tok::Greater) && !q[-1].is(Tok::Ellipsis) &&
           !q[-1].is(Tok::PlusPlus) && !q[-1].is(Tok::MinusMinus);
  }
  static bool isName(const Token *q) {
    return q->is(Tok::Identifier) && !q[-1].is(Tok::Dot) && !q[-1].is(Tok::Arrow) && !q[-1].is(Tok::ColonColon) &&
           !q[-1].is(Tok::Goto) && !isLabelAddress(q - 1) &&
           !(q[-1].is(Tok::Template) && (q[-2].is(Tok::Dot) || q[-2].is(Tok::Arrow) || q[-2].is(Tok::ColonColon))) &&
           !(q[-1].is(Tok::Tilde) && (q[-2].is(Tok::Dot) || q[-2].is(Tok::Arrow) || q[-2].is(Tok::ColonColon)));
  }
  // They hide names outside of the class.
  bool isMember(const Identifier *id) const {
    return members.contains(id) || std::ranges::any_of(bases, [&](const Record *r) {
             return p.lookupMember(const_cast<Record &>(*r), const_cast<Identifier *>(id));
           });
  }
  bool isKnown(const Identifier *id) const { return has_unknown_names || locals.contains(id) || isMember(id); }
  bool isDependent(const Token *q, const Token *end);
  const Token *findEnd(const Token *q, const Token *end, Tok k);
  bool isCastOfLambda(const Token *q);
  const Token *afterLambda(const Token *q);
  void checkNames(const Token *q, const Token *end);
  void checkQualified(const Token *&q, const Decl &d);
  template <class Fn> void parse(const Token *end, Fn fn);
  void addLocals(const Token *q, const Token *end);
  void bind(Identifier *name, SourceLoc loc, QualType type);
  bool isPlain(const Token *q, const Token *end);
  void checkStatement();
  bool isDeclaration();
  const Token *afterDependentName(const Token *q);
  bool checkTypename(const Token *q, const Token *end);
  void checkBlock();
  bool declaresName(const Token *q);
  void checkShadowing(const Token *q, const Token *end, TemplateParams params);
  enum class Use { Discarded, Condition, Integer, Any };
  void checkExpression(const Token *end, Use use);
  void checkParts(const Token *end, Use use);
  void checkDeclaration(const Token *end, bool is_handler = false);
  const Token *afterType(const Token *q, const Token *end);
  static const Token *findNext(const Token *q, const Token *end, Tok k) {
    for (; q < end; ++q)
      if (q->is(k))
        return q;
    return nullptr;
  }
  bool hasParameters(const Token *open);
  bool bindTypes(const Token *q, const Token *end);
  void checkDeclarators(const Token *first, const DeclSpec &spec, const Token *end);
  void checkBody(uint32_t token);
  void checkMembers(const Token *q, const Token *end);
  void checkMember(const Token *q, const Token *after, const Token *body);
  void checkDefinition(const MemberDefinition &d);
  void noteParameters(const Token *q, const Token *end);
  std::string exceptionsOf(const Token *open, TemplateParams params);
  void checkExceptions(const Template &tmpl, const MemberDefinition &d);
  void noteMembers(const Token *q, const Token *end);
  const Token *classBody(const Token *q, const Token *end);
  bool noteBases(const Token *q);
  bool checkIsMember(const MemberDefinition &d);
  bool readsBases(const Token *q);
};
} // namespace hir

//===----------------------------------------------------------------------===//
// Names
//===----------------------------------------------------------------------===//

bool TemplateBodyChecker::isDependent(const Token *q, const Token *end) {
  for (; q < end; ++q) {
    if ((is_member && (q->is(Tok::This) || q->is(Tok::Operator))) || q->is(Tok::FuncName) || q->is(Tok::FunctionName) ||
        q->is(Tok::PrettyFunction))
      return true;
    // The result of a lambda looks like a member of something.
    if (q->is(Tok::Identifier) && q[-1].is(Tok::Arrow) && !q[-2].is(Tok::Identifier) && !q[-2].is(Tok::This))
      if (const Decl *d = find(q); p.dependentDecl(q) || (d && isTypeLikeDecl(d) && d->type->is_dependent))
        return true;
    if (!isName(q))
      continue;
    if (p.dependentDecl(q))
      return true;
    const Decl *d = find(q);
    // Base::f can be a member of the object.
    if (is_member && d && q[1].is(Tok::ColonColon) && isTypeLikeDecl(d))
      return true;
    const bool is_local = d && d->depth;
    if (is_local ? without_value.contains(d) : d ? isMember(q->ident) || locals.contains(q->ident) : isKnown(q->ident))
      return true;
  }
  return false;
}

// The first `k` outside of brackets, or `end`.
const Token *TemplateBodyChecker::findEnd(const Token *q, const Token *end, Tok k) {
  int num_questions = 0;
  while (q < end) {
    if (q->is(k) && !(k == Tok::Colon && num_questions-- > 0))
      return q;
    num_questions += q->is(Tok::Question);
    q = q->is(Tok::LParen) || q->is(Tok::LBracket) || q->is(Tok::LBrace) ? p.afterBracket(q) : q + 1;
  }
  return end;
}

// (void)[] {}, and not (a)[i].
bool TemplateBodyChecker::isCastOfLambda(const Token *q) {
  const Token *after = p.afterBracket(q);
  if (after->is(Tok::Less))
    return true;
  if (after->is(Tok::LParen))
    after = p.afterBracket(after);
  return after->is(Tok::LBrace) || after->is(Tok::Mutable) || after->is(Tok::Noexcept) || after->is(Tok::Constexpr);
}

// Behind the lambda at `q`, or null if the bracket is something else.
const Token *TemplateBodyChecker::afterLambda(const Token *q) {
  const Token &before = q[-1];
  if (before.is(Tok::RParen) && !isCastOfLambda(q))
    return nullptr;
  if (before.is(Tok::Identifier) || before.is(Tok::RBracket) || before.is(Tok::This) || before.is(Tok::String) ||
      before.is(Tok::RBrace) || before.is(Tok::Greater) || before.is(Tok::Delete))
    return nullptr;
  q = p.afterBracket(q);
  while (!q->is(Tok::LBrace) && !q->is(Tok::Semi) && !q->is(Tok::Eof))
    q = q->is(Tok::LParen) ? p.afterBracket(q) : q + 1;
  return q->is(Tok::LBrace) ? p.afterBracket(q) : nullptr;
}

// N::x, where N is a namespace.
void TemplateBodyChecker::checkQualified(const Token *&q, const Decl &d) {
  const Decl *scope = targetOf(const_cast<Decl *>(&d));
  while (scope && scope->kind == DeclKind::Namespace && q[1].is(Tok::ColonColon) && q[2].is(Tok::Identifier)) {
    const auto &ns = static_cast<const NamespaceDecl &>(*scope);
    Decl *found = p.lookupInScopeOf(const_cast<DeclScope &>(ns.members), q[2].ident);
    if (!found && !q[2].ident->builtin && !q[2].ident->name.starts_with("__"))
      return p.fail(q[2].loc,
                    "no member named '" + std::string(q[2].ident->name) + "' in namespace '" + qualifiedName(ns) + "'");
    q += 2;
    scope = found ? targetOf(found) : nullptr;
  }
}

// An expression that depends on parameters: all names that do not have to be members of something exist.
void TemplateBodyChecker::checkNames(const Token *q, const Token *end) {
  const Token *args_end = q;
  while (q < end && !p.failed()) {
    if (const Token *after = q[-1].is(Tok::Identifier) && q->is(Tok::Less) ? p.afterTemplateArgs(q) : nullptr)
      args_end = std::max(args_end, after);
    if (q->is(Tok::LBracket) && q[1].is(Tok::LBracket)) {
      q = p.afterBracket(q);
      continue;
    }
    if (const Token *after = q->is(Tok::LBracket) ? afterLambda(q) : nullptr) {
      q = after;
      continue;
    }
    if (q->is(Tok::Attribute) || q->is(Tok::Alignas) || q->is(Tok::BuiltinOffsetof)) {
      q = q[1].is(Tok::LParen) ? p.afterBracket(q + 1) : q + 1;
      continue;
    }
    if (q->is(Tok::Requires)) {
      ++q;
      if (q->is(Tok::LParen))
        q = p.afterBracket(q);
      if (q->is(Tok::LBrace))
        q = p.afterBracket(q);
      continue;
    }
    // A statement as an expression, or a class.
    if (q->is(Tok::LParen) && q[1].is(Tok::LBrace)) {
      q = p.afterBracket(q);
      continue;
    }
    if (q->is(Tok::This) && q[1].is(Tok::Arrow) && q[2].is(Tok::Identifier) && !has_unknown_members &&
        !isKnown(q[2].ident) && !p.failed())
      return p.fail(q[2].loc, "no member named '" + std::string(q[2].ident->name) + "' in '" + class_name + "'");
    if (!isName(q)) {
      ++q;
      continue;
    }
    // The name of a parameter in a type: function<void(T &x)>.
    if (q < args_end && (q[1].is(Tok::RParen) || q[1].is(Tok::Comma)) && !q[-1].is(Tok::Comma) &&
        (q[-1].is(Tok::Amp) || q[-1].is(Tok::AmpAmp) || q[-1].is(Tok::Star) || !isPunctuator(q[-1].kind)) && !find(q)) {
      ++q;
      continue;
    }
    const std::string_view name = q->ident->name;
    if (name.starts_with("__") || q->ident->builtin) {
      ++q;
      continue;
    }
    const Decl *d = find(q);
    if (d && !p.failed())
      checkQualified(q, *d);
    // The types of the arguments can find a function.
    const bool is_call = q[1].is(Tok::LParen) || q[1].is(Tok::Less);
    const bool may_find = is_call && !(q[1].is(Tok::LParen) && q[2].is(Tok::RParen));
    if (!d && !may_find && !isKnown(q->ident) && !p.failed())
      return p.fail(q->loc, "use of undeclared identifier '" + std::string(name) + "'");
    ++q;
  }
}

void TemplateBodyChecker::addLocals(const Token *q, const Token *end) {
  for (; q < end; ++q)
    if (q->is(Tok::Identifier))
      locals.insert(q->ident);
}

void TemplateBodyChecker::bind(Identifier *name, SourceLoc loc, QualType type) {
  if (const Decl *other = p.lookupInScope(name);
      other && other->kind == DeclKind::Variable && name->name != "_" && !locals.contains(name))
    return p.fail(loc, "redefinition of '" + std::string(name->name) + "'");
  Variable *v = p.createLocal(type, name, loc);
  v->function = p.function;
  p.bind(v);
}

// Whether the name follows a type or a keyword that only declarations have. After "*", "&" and ">" it may be a value.
bool TemplateBodyChecker::declaresName(const Token *q) {
  if (q[1].is(Tok::ColonColon) || q[1].is(Tok::Less))
    return false;
  const Token &before = q[q[-1].is(Tok::Ellipsis) ? -2 : -1];
  if (before.is(Tok::Using) || before.is(Tok::Namespace))
    return q[1].is(Tok::Equal);
  if (before.is(Tok::ColonColon)) {
    const Identifier *const name = q->ident;
    while (!q->is(Tok::Semi) && !q->is(Tok::LBrace) && !q->is(Tok::RBrace) && !q->is(Tok::Using))
      // "using T::T" and "using T<int>::T" inherit constructors.
      if ((--q)->is(Tok::Identifier) && q->ident == name && (q[1].is(Tok::ColonColon) || q[1].is(Tok::Less)))
        return false;
    return q->is(Tok::Using) && !(q[1].is(Tok::Identifier) && q[2].is(Tok::Equal));
  }
  return before.is(Tok::Identifier) || p.isTypeStart(before);
}

// Reports declarations with the name of one of the parameters.
void TemplateBodyChecker::checkShadowing(const Token *q, const Token *end, TemplateParams params) {
  auto check = [&](const Token *name) {
    if (name->is(Tok::Identifier))
      p.checkOwnParams(name->ident, name->loc, params);
  };
  for (; q < end && !p.failed(); ++q) {
    if (q->is(Tok::Identifier) && q->ident->names_parameter && declaresName(q))
      check(q);
    if (!q->is(Tok::Enum))
      continue;
    const Token *open = q;
    while (open < end && !open->is(Tok::LBrace) && !open->is(Tok::Semi) && !open->is(Tok::LParen))
      ++open;
    if (open >= end || !open->is(Tok::LBrace))
      continue;
    check(open + 1);
    for (const Token *a = open + 1, *const close = p.afterBracket(open) - 1; a < close;) {
      if (a->is(Tok::Comma))
        check(a + 1);
      const Token *const after = a->is(Tok::Less) ? p.afterTemplateArgs(a) : nullptr;
      a = after ? after : a->is(Tok::LParen) || a->is(Tok::LBrace) || a->is(Tok::LBracket) ? p.afterBracket(a) : a + 1;
    }
  }
}

//===----------------------------------------------------------------------===//
// Statements
//===----------------------------------------------------------------------===//

// Lets the parser read what is up to `end`. An error does not end the work if there may be more.
template <class Fn> void TemplateBodyChecker::parse(const Token *end, Fn fn) {
  if (p.failed())
    return;
  {
    Recovery recovery(p);
    fn();
    p.forgetUnsupported();
    if (p.failed())
      recovery.recover(/*stays=*/true);
  }
  p.known_name = {};
  if (!p.failed())
    p.t = end;
}

// Whether the parser can read the statement as if there were no template.
bool TemplateBodyChecker::isPlain(const Token *q, const Token *end) {
  bool has_switch = false;
  for (const Token *a = q; a < end; ++a) {
    has_switch |= a->is(Tok::Switch);
    if (a->is(Tok::StaticAssert) || a->is(Tok::CoReturn) || a->is(Tok::CoAwait) || a->is(Tok::CoYield) ||
        a->is(Tok::PragmaBegin) || a->is(Tok::Goto) || isLabelAddress(a) ||
        (a->is(Tok::Return) && has_unknown_result) || ((a->is(Tok::Case) || a->is(Tok::Default)) && !has_switch))
      return false;
  }
  return !(q->is(Tok::Identifier) && q[1].is(Tok::Colon)) && !isDependent(q, end);
}

void TemplateBodyChecker::checkBlock() {
  const Token *const end = p.afterBracket(p.t);
  const ScopeGuard scope(p);
  p.next();
  while (!p.failed() && p.t < end - 1)
    checkStatement();
  if (!p.failed())
    p.t = end;
}

void TemplateBodyChecker::checkStatement() {
  const Token *const start = p.t, *const end = p.afterStatement(start);
  if (start->is(Tok::PragmaBegin)) {
    while (!p.at(Tok::PragmaEnd) && !p.at(Tok::Eof))
      ++p.t;
    ++p.t;
    return;
  }
  if (!start->is(Tok::LBrace) && isPlain(start, end))
    return parse(end, [&] {
      std::vector<NodeId> out;
      const Token *q = start;
      while (q->is(Tok::Extension))
        ++q;
      if (p.isDeclarationStart(*q))
        p.parseLocalDeclaration(out);
      else
        p.parseStatement();
    });
  auto body = [&](int num_loops) {
    p.num_loops += num_loops;
    {
      const ScopeGuard scope(p);
      checkStatement();
    }
    p.num_loops -= num_loops;
  };
  switch (start->kind) {
  case Tok::LBrace:
    return checkBlock();
  case Tok::Semi:
    return p.next();
  case Tok::LBracket:
    if (!start[1].is(Tok::LBracket))
      break;
    p.t = p.afterBracket(start);
    return checkStatement();
  case Tok::If: {
    const ScopeGuard scope(p);
    p.next();
    p.accept(Tok::Exclaim), p.accept(Tok::Constexpr), p.accept(Tok::Consteval);
    if (p.at(Tok::LParen)) {
      const Token *const after = p.afterBracket(p.t);
      p.next();
      checkParts(after - 1, Use::Condition);
      p.t = p.failed() ? p.t : after;
    }
    if (!p.failed())
      body(0);
    if (!p.failed() && p.accept(Tok::Else))
      body(0);
    return;
  }
  case Tok::While:
  case Tok::Switch:
  case Tok::For: {
    const ScopeGuard scope(p);
    p.next();
    if (!p.at(Tok::LParen))
      return p.expect(Tok::LParen);
    const Token *const after = p.afterBracket(p.t);
    p.next();
    checkParts(after - 1, start->is(Tok::Switch) ? Use::Integer : Use::Condition);
    if (p.failed())
      return;
    p.t = after;
    // For the attributes of statements in it.
    if (start->is(Tok::Switch))
      p.switches.push_back({{}, {}, NodeId::None, NodeId::None, false, p.region, end});
    body(1);
    if (start->is(Tok::Switch))
      p.switches.pop_back();
    return;
  }
  case Tok::Do: {
    p.next();
    body(1);
    if (p.failed() || !p.accept(Tok::While) || !p.at(Tok::LParen))
      return;
    const Token *const after = p.afterBracket(p.t);
    p.next();
    checkExpression(after - 1, Use::Condition);
    p.t = p.failed() ? p.t : end;
    return;
  }
  case Tok::Try:
    p.next();
    checkBlock();
    while (!p.failed() && p.accept(Tok::Catch)) {
      const ScopeGuard scope(p);
      const Token *const after = p.afterBracket(p.t);
      p.next();
      if (!p.at(Tok::Ellipsis))
        checkDeclaration(after - 1, /*is_handler=*/true);
      if (p.failed())
        return;
      p.t = after;
      checkBlock();
    }
    return;
  case Tok::Case:
  case Tok::Default: {
    p.next();
    const Token *const colon = findEnd(p.t, end, Tok::Colon);
    checkNames(p.t, colon);
    if (p.failed())
      return;
    p.t = colon + 1;
    return p.at(Tok::RBrace) ? void() : checkStatement();
  }
  case Tok::Return:
    p.next();
    if (!p.at(Tok::Semi)) {
      if (p.at(Tok::LBrace))
        checkNames(p.t, end - 1);
      else
        checkExpression(end - 1, Use::Any);
    }
    p.t = p.failed() ? p.t : end;
    return;
  case Tok::StaticAssert:
    // It only fails in an instance.
    parse(end, [&] { checkNames(start + 1, end); });
    return;
  case Tok::Goto:
    parse(end, [&] { checkNames(start + 1, end); });
    return;
  case Tok::Break:
  case Tok::Continue:
  case Tok::Asm:
  case Tok::CoReturn:
    p.t = end;
    return;
  case Tok::Identifier:
    if (start[1].is(Tok::Colon)) {
      p.t += 2;
      return p.at(Tok::RBrace) ? void() : checkStatement();
    }
    break;
  default:
    break;
  }
  const bool is_declaration = isDeclaration();
  if (const Token *after = is_declaration && start[1].is(Tok::Less) ? afterDependentName(start) : nullptr;
      after && after < end) {
    // V<T>::type x: without "typename" the statement is an expression that ends here.
    if (p.complain(after->loc, "expected ';' after expression") &&
        (!after->isQualifier() || p.complain(after->loc, "a type specifier is required for all declarations")))
      p.t = after->isQualifier() ? end : after;
    return;
  }
  is_declaration ? checkDeclaration(end - 1) : checkExpression(end - 1, Use::Discarded);
  if (!p.failed())
    p.t = end;
}

// Without an error: what the statement is may depend on names that are only known to exist.
bool TemplateBodyChecker::isDeclaration() {
  const bool outer = std::exchange(p.is_signature, true);
  const Token *const start = p.t;
  bool result = false;
  {
    Parser::Trial trial(p);
    result = p.isDeclarationStart(*start);
    if (!trial.succeed())
      result = start->is(Tok::Typename);
  }
  // Two names, of which the first is only known to exist.
  if (!result && (start->is(Tok::Identifier) || start->is(Tok::ColonColon) || start->is(Tok::Decltype))) {
    const Token *q = afterType(start, p.tokens.end() - 1);
    const bool has_operator = q->is(Tok::Star) || q->is(Tok::Amp) || q->is(Tok::AmpAmp);
    bool is_type = q[-1].is(Tok::Greater) || q[-1].is(Tok::RParen) || (isDependent(start, start + 1) && !find(start));
    for (; q->is(Tok::Star) || q->is(Tok::Amp) || q->is(Tok::AmpAmp) || q->is(Tok::Const); ++q)
      is_type |= q->is(Tok::Const);
    const Tok after = q[1].kind;
    result = q->is(Tok::Identifier) &&
             (!has_operator || (is_type && (after == Tok::Semi || after == Tok::Equal || after == Tok::Comma ||
                                            after == Tok::Colon || after == Tok::LParen || after == Tok::LBrace)));
    // T (A::*p)()
    if (q->is(Tok::LParen))
      for (const Token *a = q, *const close = p.afterBracket(q); a != close; ++a)
        result |= a->is(Tok::ColonColon) && a[1].is(Tok::Star) && a[2].is(Tok::Identifier);
  }
  p.is_signature = outer;
  p.t = start;
  return result;
}

// Behind the qualified name at `q`, if that is no type for lack of "typename"; or null.
const Token *TemplateBodyChecker::afterDependentName(const Token *q) {
  if (!q->is(Tok::ColonColon) && !(q->is(Tok::Identifier) && (q[1].is(Tok::ColonColon) || q[1].is(Tok::Less))))
    return nullptr;
  const Token *const outer = std::exchange(p.t, q);
  const bool was_signature = std::exchange(p.is_signature, true);
  const Token *after = nullptr;
  {
    Parser::Trial trial(p);
    const QualType type = p.parseImpliedTypename();
    after = p.t;
    QualType scope = type;
    while (scope && scope->kind == TypeKind::DependentName)
      scope = scope.element();
    // The parser does not know the members of the class itself, nor what a name of it stands for.
    if (!trial.succeed() || !type || scope->kind == TypeKind::Dependent || (current && scope->decl == current))
      after = nullptr;
  }
  p.is_signature = was_signature;
  p.t = outer;
  return after;
}

// The type of the declaration at `q`. Returns false if nothing more can be said about it.
bool TemplateBodyChecker::checkTypename(const Token *q, const Token *end) {
  while (q < end && (q->isQualifier() || q->is(Tok::Static) || q->is(Tok::Extern) || q->is(Tok::Constexpr) ||
                     q->is(Tok::ThreadLocal) || q->is(Tok::Thread) || q->is(Tok::Register)))
    ++q;
  const Token *const after = afterDependentName(q);
  if (!after || after > end)
    return true;
  return p.complain(q->loc, "missing 'typename' prior to dependent type name '" + p.spellingOfName(q, after) + "'");
}

void TemplateBodyChecker::checkExpression(const Token *end, Use use) {
  const Token *const start = p.t;
  if (start == end || p.failed())
    return;
  if (isDependent(start, end))
    return parse(end, [&] { checkNames(start, end); });
  parse(end, [&] {
    NodeId e = p.parseExpression();
    if (p.failed())
      return;
    if (use == Use::Condition)
      e = p.contextualBool(e);
    else if (use == Use::Integer)
      e = p.contextualInteger(e);
    else if (use == Use::Discarded)
      e = p.toVoid(e);
    if (!p.failed() && p.t != end)
      p.expect(end->kind);
  });
}

// What is between the parentheses of a condition or loop.
void TemplateBodyChecker::checkParts(const Token *end, Use use) {
  bool is_first = true;
  while (p.t <= end && !p.failed()) {
    const Token *const semi = findEnd(p.t, end, Tok::Semi);
    if (p.t < semi && isDeclaration()) {
      const Token *const colon = semi == end ? findEnd(p.t, semi, Tok::Colon) : semi;
      const Token *const start = p.t;
      if (colon != semi) {
        // The range does not see the variable.
        p.t = colon + 1;
        p.at(Tok::LBrace) ? checkNames(p.t, semi) : checkExpression(semi, Use::Any);
        p.t = p.failed() ? p.t : start;
      }
      if (!p.failed())
        checkDeclaration(colon);
    } else {
      // Only the second part of "for" is a condition.
      const bool is_value = semi == end ? is_first || use == Use::Integer : use == Use::Condition && !is_first;
      checkExpression(semi, is_value ? use : Use::Any);
    }
    if (p.failed() || semi == end)
      return;
    p.t = semi + 1;
    is_first = false;
  }
}

const Token *TemplateBodyChecker::classBody(const Token *q, const Token *end) {
  for (; q < end; ++q)
    if (const Token *open = p.openOfClass(q))
      return open < end ? open : nullptr;
  return nullptr;
}

//===----------------------------------------------------------------------===//
// Declarations
//===----------------------------------------------------------------------===//

// Declarations of types. Returns false if it is another one.
bool TemplateBodyChecker::bindTypes(const Token *q, const Token *end) {
  const Token *const start = q;
  auto bind_type = [&](const Token *name) {
    p.bind(p.create<Decl>(DeclKind::Typedef, name->loc, name->ident, p.types.get(TypeKind::Dependent)));
  };
  if (q->is(Tok::Using) && !findNext(q, end, Tok::Equal)) {
    Parser::Trial trial(p);
    p.t = q;
    std::vector<NodeId> out;
    p.parseLocalDeclaration(out);
    has_unknown_names |= !trial.succeed();
    return true;
  }
  if (q->is(Tok::Using) && q[1].is(Tok::Identifier) && !q[2].is(Tok::ColonColon)) {
    bind_type(q + 1);
    checkNames(q + 2, end);
    return true;
  }
  if (q->is(Tok::Typedef) && end[-1].is(Tok::Identifier) && findEnd(q, end, Tok::Comma) == end &&
      findEnd(q, end, Tok::LBrace) == end) {
    if (!checkTypename(q + 1, end))
      return true;
    checkNames(q + 1, end - 1);
    bind_type(end - 1);
    return true;
  }
  for (; q < end; ++q)
    if (q->is(Tok::Using) || q->is(Tok::Typedef) || q->is(Tok::Struct) || q->is(Tok::Class) || q->is(Tok::Union) ||
        q->is(Tok::Enum) || q->is(Tok::Namespace)) {
      addLocals(start, end);
      has_unknown_members |= classBody(start, end) != nullptr;
      if ((q->is(Tok::Struct) || q->is(Tok::Class) || q->is(Tok::Union) || q->is(Tok::Enum)) &&
          q[1].is(Tok::Identifier) && (q[2].is(Tok::LBrace) || q[2].is(Tok::Colon) || q[2].is(Tok::Semi)))
        bind_type(q + 1);
      return true;
    }
  return false;
}

// Behind the words of a type in front of a declarator.
const Token *TemplateBodyChecker::afterType(const Token *q, const Token *end) {
  // int x: the name is not a part of it.
  bool has_type = false;
  while (q < end) {
    if (has_type && q->is(Tok::Identifier))
      return q;
    if (q->is(Tok::Identifier) || q->is(Tok::ColonColon)) {
      while (q < end && (q->is(Tok::Identifier) || q->is(Tok::ColonColon) || q->is(Tok::Template))) {
        const bool is_name = q->is(Tok::Identifier);
        ++q;
        if (const Token *after = is_name && q->is(Tok::Less) ? p.afterTemplateArgs(q) : nullptr)
          q = after;
        if (is_name && !q->is(Tok::ColonColon))
          break;
      }
      while (q->isQualifier())
        ++q;
      return q;
    }
    if (q->is(Tok::Decltype) && q[1].is(Tok::LParen)) {
      q = p.afterBracket(q + 1);
      if (!q->is(Tok::ColonColon))
        return q;
      continue;
    }
    if ((q->is(Tok::Alignas) || q->is(Tok::Attribute)) && q[1].is(Tok::LParen)) {
      q = p.afterBracket(q + 1);
      continue;
    }
    if (!isKeyword(q->kind))
      return q;
    has_type = !(q->isQualifier() || q->is(Tok::Static) || q->is(Tok::Extern) || q->is(Tok::Constexpr) ||
                 q->is(Tok::Constinit) || q->is(Tok::ThreadLocal) || q->is(Tok::Thread) || q->is(Tok::Register) ||
                 q->is(Tok::Typename) || q->is(Tok::Extension) || q->is(Tok::Struct) || q->is(Tok::Class) ||
                 q->is(Tok::Union) || q->is(Tok::Enum)) ||
               has_type;
    ++q;
  }
  return q;
}

// One that depends on parameters: its names are bound. The parser is behind the first token of a statement.
void TemplateBodyChecker::checkDeclaration(const Token *end, bool is_handler) {
  const Token *const start = p.t;
  parse(end, [&] {
    while (p.at(Tok::LBracket) && p.peek().is(Tok::LBracket))
      p.t = p.afterBracket(p.t);
    if (bindTypes(p.t, end) || (!is_handler && !checkTypename(p.t, end)))
      return;
    DeclSpec spec;
    bool is_known = true;
    {
      const bool outer = std::exchange(p.is_signature, true);
      Parser::Trial trial(p);
      p.parseSpecifiers(spec);
      // A member can have the name of a type outside.
      is_known = trial.succeed() && !isDependent(start, std::min(p.t, end));
      p.is_signature = outer;
    }
    if (!is_known || spec.is_implicit_int || p.t > end) {
      p.t = afterType(start, end);
      if (p.t >= end)
        return addLocals(start, end);
      spec.type = p.types.get(TypeKind::Dependent);
    }
    checkNames(start, p.t);
    if (!p.failed())
      checkDeclarators(start, spec, end);
  });
}

// Whether the parentheses belong to a function, or may do so.
bool TemplateBodyChecker::hasParameters(const Token *open) {
  Parser::Trial trial(p);
  const Token *const start = p.t;
  const bool result = p.isParameterClause(open);
  const bool is_known = trial.succeed();
  p.t = start;
  return result || !is_known;
}

void TemplateBodyChecker::checkDeclarators(const Token *first, const DeclSpec &spec, const Token *end) {
  const QualType unknown = p.types.get(TypeKind::Dependent);
  const bool is_simple = !spec.type->is_dependent && !p.containsAuto(spec.type) && !spec.type->isAuto() &&
                         spec.type->kind != TypeKind::TemplateId && !spec.is_constexpr;
  while (p.t < end && !p.failed()) {
    QualType type = is_simple ? spec.type : unknown;
    bool is_plain = is_simple && !type.isConst();
    for (;; ++p.t) {
      if (p.at(Tok::Star) && is_simple)
        type = p.types.pointerTo(type);
      else if (p.at(Tok::Const) || p.at(Tok::Amp) || p.at(Tok::AmpAmp))
        is_plain = false;
      else if (!p.at(Tok::Star) && !p.t->isQualifier())
        break;
    }
    const Token *const start = p.t;
    const bool is_reference = start[-1].is(Tok::Amp) || start[-1].is(Tok::AmpAmp);
    if (p.at(Tok::LBracket)) {
      for (++p.t; p.t < end && !p.at(Tok::RBracket) && !p.failed(); ++p.t)
        if (p.at(Tok::Identifier) && p.checkShadow(p.t->ident, p.t->loc))
          bind(p.t->ident, p.t->loc, unknown);
      if (!p.failed())
        ++p.t;
    } else if (p.at(Tok::LParen)) {
      const Token *q = p.t;
      while (q < end && (!q->is(Tok::Identifier) || q[1].is(Tok::ColonColon) || q[-1].is(Tok::ColonColon)))
        ++q;
      if (q >= end)
        return addLocals(start, end);
      bind(q->ident, q->loc, unknown);
      p.t = p.failed() ? p.t : p.afterBracket(start);
    } else if (p.at(Tok::Identifier) && !p.peek().is(Tok::ColonColon) && !p.peek().is(Tok::Less)) {
      const Token *const name = p.t++;
      while (p.at(Tok::LBracket) && p.peek().is(Tok::LBracket))
        p.t = p.afterBracket(p.t);
      is_plain &= !p.at(Tok::LBracket);
      // These can be declared again.
      if (spec.storage == Storage::Extern || (p.at(Tok::LParen) && hasParameters(p.t)))
        locals.insert(name->ident);
      else
        bind(name->ident, name->loc, is_plain ? type : unknown);
    } else {
      return p.at(Tok::Ellipsis) || p.t >= end ? void() : addLocals(start, end);
    }
    for (; !p.failed() && p.t < end && (p.at(Tok::LBracket) || p.at(Tok::LParen) || p.at(Tok::LBrace));
         p.t = p.failed() ? p.t : p.afterBracket(p.t))
      if (p.at(Tok::LParen) && hasParameters(p.t))
        return;
      else if (const Token *const close = p.afterBracket(p.t) - 1;
               p.at(Tok::LBracket) && p.t + 1 != close && start->is(Tok::Identifier) && !isDependent(p.t + 1, close))
        parse(p.t, [&] {
          p.next();
          p.arrayBound(p.parseAssignment(), start->ident);
        });
      else
        checkNames(p.t + 1, close);
    if (p.failed())
      return;
    if (p.t <= start + 3 && (p.at(Tok::Semi) || p.at(Tok::Comma)) && !first->is(Tok::Extern) &&
        spec.storage != Storage::Extern && start->is(Tok::Identifier)) {
      const std::string name(p.spellingOf(*start));
      if (is_reference && p.t == start + 1)
        return p.fail(start->loc, "declaration of reference variable '" + name + "' requires an initializer");
      if (start[1].is(Tok::LBracket) && start[2].is(Tok::RBracket))
        return p.fail(start->loc, "definition of variable with array type needs an explicit size or an initializer");
    }
    const Token *const value = p.t;
    p.skipInitializer();
    const Token *const after = std::min(p.t, end);
    checkNames(value, after);
    if (p.failed())
      return;
    p.t = after;
    if (!p.accept(Tok::Comma))
      return;
  }
}

//===----------------------------------------------------------------------===//
// Functions and classes
//===----------------------------------------------------------------------===//

// From the initializers of a constructor or the brace on. The names in front of it are visible.
void TemplateBodyChecker::checkBody(uint32_t token) {
  p.t = &p.tokens[token];
  p.body->scopes.push({0, 0});
  p.result_pattern = p.types.voidType();
  const bool is_try = p.accept(Tok::Try);
  if (p.accept(Tok::Colon))
    do {
      while (!p.at(Tok::LParen) && !p.at(Tok::LBrace) && !p.at(Tok::Eof))
        ++p.t;
      if (p.at(Tok::Eof))
        return;
      const Token *const after = p.afterBracket(p.t);
      parse(after, [&] { checkNames(p.t + 1, after - 1); });
      if (p.failed())
        return;
      p.accept(Tok::Ellipsis);
    } while (p.accept(Tok::Comma));
  if (!p.at(Tok::LBrace))
    return;
  checkBlock();
  while (is_try && !p.failed() && p.accept(Tok::Catch)) {
    const ScopeGuard scope(p);
    const Token *const after = p.afterBracket(p.t);
    p.next();
    if (!p.at(Tok::Ellipsis))
      checkDeclaration(after - 1, /*is_handler=*/true);
    if (p.failed())
      return;
    p.t = after;
    checkBlock();
  }
}

void TemplateBodyChecker::checkFunction(const Template &tmpl, const Template *first) {
  Function &f = *tmpl.function;
  std::vector<TemplateArg> args;
  for (const TemplateParam &param : tmpl.params)
    args.push_back(p.dependentArg(param, 0, args.size()));
  DeclScope *scope = p.bindArguments(tmpl.outer, tmpl.params, args);
  Parser::InstantiationGuard guard(p, tmpl.body_token, scope, /*is_immediate=*/false);
  p.function = &f, p.substituted = first;
  const QualType result = f.type.element();
  has_unknown_result = result->is_dependent || p.containsAuto(result);
  const ScopeGuard scope_guard(p);
  if (f.parent && !p.completeRecord(*f.parent))
    return;
  p.createThis(f);
  for (Variable *v : f.params)
    v->function = &f;
  p.bindParameters(f);
  const Token *body;
  checkShadowing(p.t, p.endOfMember(&p.tokens[tmpl.first_token], body), tmpl.params);
  if (!p.failed())
    checkBody(tmpl.body_token);
}

// The members of a class are not known before there is an instance: only names that are nowhere at all are wrong.
// All names between the braces that no function has for itself.
void TemplateBodyChecker::noteMembers(const Token *q, const Token *end) {
  while (q < end) {
    const Token *body, *const after = p.endOfMember(q, body);
    const Token *const stop = body ? body : after, *const inner = body ? nullptr : classBody(q, after);
    int depth = 0;
    const bool has_values =
        !body && !inner && !q->is(Tok::Template) && !q->is(Tok::Using) && !findNext(q, stop, Tok::Enum);
    for (const Token *a = q; a < stop; ++a) {
      if (has_values && a->is(Tok::Equal))
        a = findEnd(a, stop, Tok::Comma);
      if (a == inner) {
        a = p.afterBracket(inner);
        noteMembers(inner + 1, a - 1);
      }
      depth += body && a->is(Tok::LParen);
      depth -= body && a->is(Tok::RParen);
      if (a->is(Tok::Identifier) && !depth)
        members.insert(a->ident);
    }
    if (after == q)
      return;
    q = after;
  }
}

void TemplateBodyChecker::checkMembers(const Token *q, const Token *end) {
  while (q < end && !p.failed()) {
    const Token *body, *const after = p.endOfMember(q, body);
    if (q->is(Tok::Template) && !classBody(q, body ? body : after))
      if (const Token *const word = findNext(q, body ? body : after, Tok::Virtual);
          word && !p.complain(word->loc, "'virtual' cannot be specified on member function templates"))
        return;
    if (const Token *inner = body ? nullptr : classBody(q, after)) {
      const Token *colon = inner;
      while (!colon->is(Tok::Struct) && !colon->is(Tok::Class) && !colon->is(Tok::Union) && !colon->is(Tok::Colon))
        --colon;
      if (readsBases(colon))
        checkMembers(inner + 1, p.afterBracket(inner) - 1);
    } else {
      checkMember(q, after, body);
    }
    if (after == q)
      return;
    q = after;
  }
}

// A function, or the values of variables and fields.
void TemplateBodyChecker::checkMember(const Token *q, const Token *after, const Token *body) {
  const bool outer = has_unknown_members;
  locals.clear(), has_unknown_names = false;
  const ScopeGuard scope(p);
  if (body) {
    addLocals(q, body);
    checkBody(body - p.tokens.begin());
  } else if (!q->is(Tok::Template) && !q->is(Tok::Using) && !q->is(Tok::Enum) && !q->is(Tok::Friend)) {
    for (const Token *a = q; (a = findEnd(a, after, Tok::Equal)) < after && !p.failed();) {
      const Token *const end = std::min(findEnd(a, after, Tok::Comma), after - 1);
      if (!a[-1].is(Tok::Operator) && !a[1].is(Tok::Default) && !a[1].is(Tok::Delete) && !a[1].is(Tok::LBrace))
        parse(end, [&] { checkNames(a + 1, end); });
      a = end;
    }
  }
  has_unknown_members = outer;
}

// One outside of the class, whose parameters can have other names.
void TemplateBodyChecker::checkDefinition(const MemberDefinition &d) {
  DeclScope *scope = p.names;
  for (size_t level = 0; level != d.lists.size(); ++level) {
    std::vector<TemplateArg> args;
    for (const TemplateParam &param : d.lists[level])
      args.push_back(p.dependentArg(param, level, args.size()));
    scope = p.bindArguments(scope, d.lists[level], args);
  }
  Parser::InstantiationGuard guard(p, d.is_class ? d.body_token : d.first_token, scope, /*is_immediate=*/false);
  // Whose friend the member is, an instance shows.
  p.ignores_access = true;
  const Token *const start = p.t;
  const Token *body, *const after = p.endOfMember(start, body);
  for (const TemplateParams params : d.lists)
    checkShadowing(start, after, params);
  if (p.failed())
    return;
  if (!d.is_class) {
    return checkMember(start, after, body);
  }
  const Token *open = start;
  while (!open->is(Tok::LBrace) && !open->is(Tok::Eof))
    ++open;
  if (readsBases(start) && open->is(Tok::LBrace))
    checkMembers(open + 1, p.afterBracket(open) - 1);
}

// From the colon to the brace. Returns false if one cannot be read.
bool TemplateBodyChecker::noteBases(const Token *q) {
  if (q->is(Tok::Identifier) && q->ident->name == "final")
    ++q;
  if (!q->is(Tok::Colon))
    return true;
  do {
    ++q;
    while (q->is(Tok::Virtual) || q->is(Tok::Public) || q->is(Tok::Protected) || q->is(Tok::Private) ||
           q->is(Tok::Typename))
      ++q;
    const Token *const start = q;
    for (; !q->is(Tok::Comma) && !q->is(Tok::LBrace) && !q->is(Tok::Eof);)
      if (const Token *after = q->is(Tok::Less) ? p.afterTemplateArgs(q) : nullptr)
        q = after;
      else
        ++q;
    if (std::any_of(start, q, [&](const Token &a) { return p.dependentDecl(&a); })) {
      has_unknown_members = true;
      continue;
    }
    p.t = start;
    const QualType type = p.parseTypeOfName(true);
    if (p.failed() || !type || !type->isRecord() || !p.completeRecord(*type->record))
      return false;
    bases.push_back(type->record);
  } while (q->is(Tok::Comma));
  return q->is(Tok::LBrace);
}

bool TemplateBodyChecker::readsBases(const Token *q) {
  Parser::Trial trial(p);
  const bool is_known = noteBases(q);
  return trial.succeed() && is_known;
}

void TemplateBodyChecker::noteParameters(const Token *q, const Token *end) {
  while (q < end) {
    const Token *body, *const after = p.endOfMember(q, body), *const stop = body ? body : after;
    if (!q->is(Tok::Using) && !q->is(Tok::Friend) && !classBody(q, stop))
      for (const Token *a = q; a < stop; a = a->is(Tok::LParen) || a->is(Tok::LBrace) ? p.afterBracket(a) : a + 1)
        if (a->is(Tok::Identifier) && a[1].is(Tok::LParen)) {
          const Token *const open = q->is(Tok::Template) ? nullptr : a + 1;
          auto [it, is_new] = parameters[a[-1].is(Tok::Tilde)].try_emplace(a->ident, Parameters{open, q});
          if (!is_new && it->second.member != q)
            it->second.open = nullptr;
        }
    if (after == q)
      break;
    q = after;
  }
}

// What the function with these parameters says about exceptions.
std::string TemplateBodyChecker::exceptionsOf(const Token *open, TemplateParams params) {
  const Token *q = p.afterBracket(open);
  while (q->is(Tok::Const) || q->is(Tok::Volatile) || q->is(Tok::Amp) || q->is(Tok::AmpAmp))
    ++q;
  if (q->is(Tok::Throw) && q[1].is(Tok::LParen))
    return q[2].is(Tok::RParen) ? "noexcept" : "throw";
  if (!q->is(Tok::Noexcept))
    return "";
  return "noexcept" + (q[1].is(Tok::LParen) ? p.textWithNumbers(q + 1, p.afterBracket(q + 1), params) : "");
}

void TemplateBodyChecker::checkExceptions(const Template &tmpl, const MemberDefinition &d) {
  if (d.is_class || d.lists.size() != 1 || d.path.size() != 1)
    return;
  const Token *a = &p.tokens[d.first_token];
  while (!a->is(Tok::Semi) && !a->is(Tok::LBrace) && !a->is(Tok::LParen) && !a->is(Tok::Eof))
    ++a;
  if (!a->is(Tok::LParen) || !a[-1].is(Tok::Identifier))
    return;
  const bool is_tilde = a[-2].is(Tok::Tilde);
  if (!is_tilde && !a[-2].is(Tok::ColonColon))
    return;
  const auto declared = parameters[is_tilde].find(a[-1].ident);
  if (declared == parameters[is_tilde].end() || !declared->second.open)
    return;
  const std::string was = exceptionsOf(declared->second.open, tmpl.params), is = exceptionsOf(a, d.lists[0]);
  if (was == is || (is_tilde && is.empty()))
    return;
  p.complain(a[is_tilde ? -2 : -1].loc,
             is.empty() ? "'" + std::string(p.spellingOf(a[-1])) + "' is missing exception specification '" + was + "'"
                        : "exception specification in declaration does not match previous declaration");
}

// Whether the class names what is defined outside of it.
bool TemplateBodyChecker::checkIsMember(const MemberDefinition &d) {
  const Identifier *const name = d.path[0];
  if (members.contains(name) || !(isalpha(name->name[0]) || name->name[0] == '_') || name->name.starts_with("operator"))
    return true;
  const Token *q = &p.tokens[d.is_class && d.body_token ? d.body_token : d.first_token];
  // The last name before the parameters or the value.
  if (!d.is_class)
    while (!q->is(Tok::Eof) && !q->is(Tok::Semi) &&
           !(q->is(Tok::Identifier) && q->ident == name && q[-1].is(Tok::ColonColon)))
      ++q;
  return p.complain(q->loc, d.path.size() > 1 || d.is_class
                                ? "no member named '" + std::string(name->name) + "' in '" + class_name + "'"
                                : "out-of-line definition of '" + std::string(name->name) +
                                      "' does not match any declaration in '" + class_name + "'");
}

void TemplateBodyChecker::checkClass(const Template &tmpl) {
  std::vector<TemplateArg> args;
  for (const TemplateParam &param : tmpl.params)
    args.push_back(p.dependentArg(param, 0, args.size()));
  DeclScope *scope = p.bindArguments(tmpl.outer, tmpl.params, args);
  Parser::InstantiationGuard guard(p, tmpl.body_token, scope, /*is_immediate=*/false);
  Function *f = p.create<Function>(DeclKind::Function, tmpl.loc, p.specialName("{template}"),
                                   p.types.function(p.types.voidType(), {}, true, false));
  p.function = f, p.ignores_access = true;
  is_member = has_unknown_result = true, current = tmpl.primary ? tmpl.primary : &tmpl;
  const Token *open = p.t;
  has_unknown_members = false;
  class_name = std::string(tmpl.name->name);
  if (tmpl.pattern_token) {
    const Token *const args = &p.tokens[tmpl.pattern_token];
    for (const Token *q = args, *const after = p.afterTemplateArgs(args); q && q < after; ++q)
      class_name += (q->is(Tok::Star) || q->is(Tok::Amp) || q->is(Tok::AmpAmp)
                         ? (isPunctuator(q[-1].kind) ? "" : " ")
                         : (q[-1].is(Tok::Comma) || (!isPunctuator(q[-1].kind) && !isPunctuator(q->kind)) ? " " : "")) +
                    std::string(p.spellingOf(*q));
  } else {
    class_name += "<";
    for (const TemplateParam &param : tmpl.params)
      class_name += (class_name.back() == '<' ? "" : ", ") + std::string(param.name ? param.name->name : "");
    class_name += ">";
  }
  if (!readsBases(open))
    return;
  while (!open->is(Tok::LBrace) && !open->is(Tok::Eof))
    ++open;
  if (open->is(Tok::Eof))
    return;
  const Token *const end = p.afterBracket(open) - 1;
  checkShadowing(open + 1, end, tmpl.params);
  members.insert(tmpl.name);
  noteMembers(open + 1, end);
  for (const MemberDefinition *d = tmpl.definitions; d; d = d->next)
    if (!checkIsMember(*d))
      return;
  for (const MemberDefinition *d = tmpl.definitions; d; d = d->next)
    if (const Token *q = &p.tokens[d->first_token]; q->is(Tok::Enum)) {
      for (; !q->is(Tok::Semi) && !q->is(Tok::Eof); ++q)
        if (q->is(Tok::Identifier))
          members.insert(q->ident);
    } else if (q = &p.tokens[d->body_token]; d->is_class) {
      while (!q->is(Tok::LBrace) && !q->is(Tok::Eof))
        ++q;
      noteMembers(q + 1, p.afterBracket(q) - 1);
    }
  checkMembers(open + 1, end);
  if (tmpl.definitions)
    noteParameters(open + 1, end);
  for (const MemberDefinition *d = tmpl.definitions; d && !p.failed(); d = d->next) {
    checkExceptions(tmpl, *d);
    if (!p.failed())
      checkDefinition(*d);
  }
}

void Parser::noteTemplateBody(const Template &tmpl, const Template &first, const DeclScope &scope) {
  if (!options.reads_all || diags.sources.isSystem(tmpl.loc))
    return;
  for (const DeclScope *s = &scope; s; s = s->parent)
    if (s->kind == DeclScope::Template ||
        (s->kind == DeclScope::Class && isInTemplate(*static_cast<const Record *>(s->owner))))
      return;
  unread_templates.push_back({&tmpl, &first});
}

void Parser::checkTemplateBodies() {
  for (size_t i = 0; i != unread_templates.size() && !failed(); ++i) {
    const Template &tmpl = *unread_templates[i].first, *const first = unread_templates[i].second;
    Recovery recovery(*this);
    TemplateBodyChecker checker(*this);
    tmpl.template_kind == Template::Function ? checker.checkFunction(tmpl, first) : checker.checkClass(tmpl);
    forgetUnsupported();
    if (failed())
      recovery.recover(/*stays=*/true);
  }
  unread_templates.clear();
}
} // namespace lamvil
