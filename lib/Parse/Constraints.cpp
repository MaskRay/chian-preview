//===- Constraints.cpp - Concepts and requirements ------------------------===//
#include "Parse/Templates.h"

using namespace lamvil;
using namespace lamvil::hir;

//===----------------------------------------------------------------------===//
// Skipping
//===----------------------------------------------------------------------===//

// A call is no primary expression, but others take it. Behind "C<T>" is the parameter list of a lambda.
bool Parser::isCallInClause() {
  if (!at(Tok::LParen))
    return false;
  if (!t[-1].is(Tok::Greater))
    return t[-1].is(Tok::Identifier) && isTypeTrait(t[-1].ident->name);
  return peek().is(Tok::RParen) && !t[2].is(Tok::LBrace) && !t[2].is(Tok::Arrow) && !t[2].is(Tok::Mutable) &&
         !t[2].is(Tok::Noexcept);
}

// `is_clause`: behind "requires" of a declaration, where only primary expressions may be.
void Parser::skipAtom(bool is_clause) {
  if (is_clause) {
    if (at(Tok::LParen)) {
      t = afterBracket(t);
      return;
    }
    if (accept(Tok::Requires)) {
      if (at(Tok::LParen))
        t = afterBracket(t);
      if (at(Tok::LBrace))
        t = afterBracket(t);
      return;
    }
    accept(Tok::ColonColon);
    do {
      accept(Tok::Template);
      if (at(Tok::Decltype))
        next(), t = afterBracket(t);
      else
        next();
      if (at(Tok::Less))
        if (const Token *after = afterTemplateArgs(t))
          t = after;
    } while (accept(Tok::ColonColon));
    while (isCallInClause())
      t = afterBracket(t);
    return;
  }
  while (!at(Tok::AmpAmp) && !at(Tok::PipePipe) && !at(Tok::Semi) && !at(Tok::RParen) && !at(Tok::RBrace) &&
         !at(Tok::Comma) && !at(Tok::Eof)) {
    if (at(Tok::LParen) || at(Tok::LBracket) || at(Tok::LBrace))
      t = afterBracket(t);
    else if (const Token *after = at(Tok::Less) && t[-1].is(Tok::Identifier) ? afterTemplateArgs(t) : nullptr)
      t = after;
    else
      next();
  }
}

// The parser is behind "requires".
void Parser::skipConstraint() {
  do
    skipAtom(/*is_clause=*/true);
  while (accept(Tok::AmpAmp) || accept(Tok::PipePipe));
}

//===----------------------------------------------------------------------===//
// Evaluation
//===----------------------------------------------------------------------===//

bool Parser::evaluateConstraint(bool is_clause) {
  bool value = evaluateConjunction(is_clause, false);
  while (!failed() && accept(Tok::PipePipe))
    value |= evaluateConjunction(is_clause, value);
  return value && !failed();
}

bool Parser::evaluateConjunction(bool is_clause, bool is_skipped) {
  bool value = evaluateAtom(is_clause, is_skipped);
  while (!failed() && accept(Tok::AmpAmp))
    value &= evaluateAtom(is_clause, is_skipped || !value);
  return value;
}

// Whether the parentheses at `p` have a fold-expression, a conditional one, or a comma between them.
bool Parser::isAtomInParentheses(const Token *p) {
  const Token *const end = afterBracket(p) - 1;
  for (++p; p < end; ++p) {
    if (p->is(Tok::Question) || p->is(Tok::Comma) || (p->is(Tok::Ellipsis) && num_packs))
      return true;
    if (const Token *after = mayOpenTemplateArgs(p) ? afterTemplateArgs(p) : nullptr)
      p = after - 1;
    if (p->is(Tok::LParen) || p->is(Tok::LBrace))
      p = afterBracket(p) - 1;
  }
  return false;
}

bool Parser::evaluateAtom(bool is_clause, bool is_skipped) {
  if (is_skipped) {
    skipAtom(is_clause);
    return false;
  }
  const Token *const start = t;
  if (at(Tok::LParen)) {
    const Token *after = afterBracket(t);
    // The end of the constraint, if nothing goes on with this value.
    if (!isAtomInParentheses(t) && (is_clause || after->is(Tok::AmpAmp) || after->is(Tok::PipePipe) ||
                                    after->is(Tok::Semi) || after->is(Tok::RParen))) {
      next();
      const bool value = evaluateConstraint(false);
      expect(Tok::RParen);
      return value;
    }
  }
  bool value = false;
  skipAtom(is_clause);
  const Token *const end = std::exchange(t, start);
  {
    Trial trial(*this);
    const UnevaluatedGuard guard(*this);
    checks_types = true;
    const SourceLoc loc = t->loc;
    NodeId e = is_clause ? parsePrimary() : parseBinary(operatorInfo(Tok::AmpAmp).precedence + 1);
    // What is behind the clause can look like a call.
    if (is_clause && t != end && !failed())
      e = parsePostfix(e);
    if (!failed())
      e = resolveName(e);
    __int128 number = 0;
    if (!failed() && !typeOf(rvalue(e))->isBool())
      fail(loc, "atomic constraint must be of type 'bool'");
    if (!failed() && !constantInteger(e, number)) {
      trial_depth = 0;
      fail(loc, "a constraint is not a constant expression" + evaluationNote());
    }
    if (trial.succeed())
      return number;
    value = false;
  }
  if (is_fatal)
    return false;
  t = end;
  return value;
}

// The parser is at the name of a concept, whose first argument is `type`.
bool Parser::checkTypeConstraint(QualType type) {
  QualifiedName q;
  if (!parseScope(q))
    return false;
  q.name = t->ident;
  Template *tmpl = templateAmong(lookupName(q));
  if (!tmpl || tmpl->template_kind != Template::Concept) {
    fail(t->loc, "expected the name of a concept");
    return false;
  }
  const SourceLoc loc = t->loc;
  next();
  std::vector<TemplateArg> args{TemplateArg::ofType(type)};
  if (at(Tok::Less) && !parseTemplateArgs(args))
    return false;
  return isSatisfied(*tmpl, args, loc);
}

bool Parser::isSatisfied(Template &tmpl, std::span<const TemplateArg> args, SourceLoc loc) {
  std::vector<TemplateArg> all;
  if (!completeArgs(tmpl, args, all, loc))
    return false;
  if (auto it = instances.find({&tmpl, all}); it != instances.end())
    return it->second;
  bool value;
  {
    InstantiationGuard guard(*this, tmpl.first_token, bindArguments(tmpl.outer, tmpl.params, all), false);
    value = evaluateConstraint(/*is_clause=*/false);
    if (!failed() && !at(Tok::Semi))
      fail(t->loc, "expected ';' after the definition of a concept");
  }
  if (failed())
    return false;
  instances[{&tmpl, arena.copy(std::span<const TemplateArg>(all))}] = value;
  return value;
}

// The constraint at `token` with the names of `scope` and the parameters of `f`, if it is not null.
bool Parser::checkConstraintAt(uint32_t token, DeclScope *scope, Function *f) {
  InstantiationGuard guard(*this, token, scope, /*is_immediate=*/false);
  if (!f)
    return evaluateConstraint(/*is_clause=*/true);
  function = f;
  // The clause does not see the function, nor what is behind it in the class.
  is_in_order = true;
  ScopeGuard scope_guard(*this);
  createThis(*f);
  bindParameters(*f);
  is_unevaluated = true;
  return evaluateConstraint(/*is_clause=*/true);
}

// Whether the arguments fulfil what the list of parameters demands.
bool Parser::satisfiesParams(const Template &tmpl, std::span<const TemplateArg> args, DeclScope *scope) {
  for (size_t i = 0; i != tmpl.params.size() && tmpl.has_constraint; ++i) {
    const TemplateParam &p = tmpl.params[i];
    if (!p.has_constraint)
      continue;
    const std::span<const TemplateArg> list = p.is_pack ? args[i].elements() : std::span(&args[i], 1);
    for (const TemplateArg &a : list) {
      InstantiationGuard guard(*this, p.declaration, scope, /*is_immediate=*/false);
      is_greater_end = true;
      Trial trial(*this);
      const bool is_satisfied = checkTypeConstraint(a.type);
      if (!trial.succeed() || !is_satisfied)
        return false;
    }
  }
  return !tmpl.requires_token || checkConstraintAt(tmpl.requires_token, scope, nullptr);
}

// The clause behind the parameters of a function.
bool Parser::satisfiesConstraints(const Function &cf) {
  auto &f = const_cast<Function &>(cf);
  if (!f.requires_token || failed())
    return true;
  if (!f.is_constraint_known) {
    f.is_constraint_satisfied = checkConstraintAt(f.requires_token, f.body_scope ? f.body_scope : f.scope, &f);
    f.is_constraint_known = !failed();
  }
  return f.is_constraint_satisfied;
}

//===----------------------------------------------------------------------===//
// requires-expressions
//===----------------------------------------------------------------------===//

// Whether each requirement makes sense.
NodeId Parser::parseRequires() {
  const SourceLoc loc = t->loc;
  next();
  const Token *open = at(Tok::LParen) ? afterBracket(t) : t;
  if (!open->is(Tok::LBrace)) {
    fail(open->loc, "expected '{' after requires");
    return errorNode(loc);
  }
  const Token *const end = afterBracket(open);
  bool value = true;
  {
    Trial trial(*this);
    const UnevaluatedGuard guard(*this);
    ScopeGuard scope_guard(*this);
    const bool outer_end = std::exchange(is_greater_end, false);
    if (at(Tok::LParen)) {
      std::vector<Variable *> params;
      std::vector<QualType> param_types;
      std::vector<PackDecl *> packs;
      const bool outer_free = std::exchange(is_free_function, false);
      parseParameterList(params, param_types, packs);
      is_free_function = outer_free;
      for (Variable *p : params)
        p->function = function;
    }
    if (!failed())
      next();
    while (!failed() && value && !at(Tok::RBrace)) {
      const SourceLoc requirement_loc = t->loc;
      if (at(Tok::Typename) && !peek(2).is(Tok::LParen)) {
        next();
        const QualType type = parseTypeOfName(true);
        if (!failed() && !type)
          fail(requirement_loc, "expected a type");
      } else if (accept(Tok::Requires)) {
        if (at(Tok::LBrace) || (at(Tok::LParen) && afterBracket(t)->is(Tok::LBrace))) {
          --t;
          value = evaluateConstraint(false);
        } else {
          value = evaluateConstraint(false);
        }
      } else if (accept(Tok::LBrace)) {
        const uint32_t first_node = body->nodes.size();
        NodeId e = resolveName(parseExpression());
        expect(Tok::RBrace);
        if (!failed() && accept(Tok::Noexcept))
          value = !throwsSince(first_node) && isDestroyedQuietly(e);
        if (!failed() && accept(Tok::Arrow)) {
          const Node n = node(e);
          const QualType type = n.isXValue()                           ? types.referenceTo(n.type, true)
                                : n.isLValue() || n.type->isFunction() ? types.referenceTo(n.type, false)
                                                                       : n.type;
          value &= checkTypeConstraint(type);
        }
      } else {
        resolveName(parseExpression());
      }
      if (!failed() && value)
        expect(Tok::Semi);
    }
    is_greater_end = outer_end;
    if (!trial.succeed())
      value = false;
  }
  if (is_fatal)
    return errorNode(loc);
  t = end;
  return constant(value, types.get(TypeKind::Bool), loc);
}

//===----------------------------------------------------------------------===//
// Which constraint is stronger
//===----------------------------------------------------------------------===//

// What stands for a parameter of a concept, in terms of the parameters of the declaration. "..." ends a pack.
struct Parser::ParamText {
  const Identifier *name;
  bool is_pack;
  std::vector<std::string> texts;
};

// The end of the template argument at `p`.
const Token *Parser::endOfTemplateArg(const Token *p) {
  while (!p->is(Tok::Comma) && !p->is(Tok::Greater) && !p->is(Tok::GreaterGreater) && !p->is(Tok::Eof)) {
    if (p->is(Tok::LParen) || p->is(Tok::LBracket) || p->is(Tok::LBrace))
      p = afterBracket(p);
    else if (const Token *after = p->is(Tok::Less) ? afterTemplateArgs(p) : nullptr)
      p = after;
    else
      ++p;
  }
  return p;
}

// The declaration that the name at `p` stands for, with namespaces in front of it or not; moves behind it. The same
// one has other spellings elsewhere.
const Decl *Parser::declOfText(const Token *&p, const Token *end) {
  const Token *q = p;
  const bool is_global = q->is(Tok::ColonColon);
  q += is_global;
  if (!q->is(Tok::Identifier) || (!is_global && (p[-1].is(Tok::ColonColon) || p[-1].is(Tok::Dot) ||
                                                 p[-1].is(Tok::Arrow) || p[-1].is(Tok::Template))))
    return nullptr;
  const bool outer = std::exchange(is_probing_names, true);
  Decl *d = is_global ? find(global_names, q->ident) : findUnqualified(q->ident);
  for (++q; d && targetOf(d)->kind == DeclKind::Namespace; ++q) {
    if (q + 1 >= end || !q->is(Tok::ColonColon) || !q[1].is(Tok::Identifier))
      d = nullptr;
    else
      d = lookupInScopeOf(static_cast<NamespaceDecl *>(targetOf(d))->members, (++q)->ident);
  }
  is_probing_names = outer;
  if (d)
    p = q;
  return d ? targetOf(d) : nullptr;
}

// Appends the text of the template argument from `p` to `end`, or those of its expansion.
void Parser::addArgTexts(const Token *p, const Token *end, std::span<const ParamText> params,
                         std::vector<std::string> &texts) {
  auto param_at = [&](const Token *q) {
    auto it = std::find_if(params.begin(), params.end(),
                           [&](const ParamText &x) { return q->is(Tok::Identifier) && x.name == q->ident; });
    return it == params.end() ? nullptr : &*it;
  };
  const bool is_expansion = p != end && end[-1].is(Tok::Ellipsis);
  end -= is_expansion;
  size_t count = 1;
  for (const Token *q = p; q != end && is_expansion; ++q)
    if (const ParamText *x = param_at(q); x && x->is_pack)
      count = x->texts.size();
  for (size_t i = 0; i != count; ++i) {
    std::string text;
    bool is_pack = false;
    for (const Token *q = p; q != end; ++q) {
      const ParamText *x = param_at(q);
      if (!x) {
        const Token *after = q;
        if (const Decl *d = declOfText(after, end)) {
          text += '@' + std::to_string(reinterpret_cast<uintptr_t>(d));
          q = after - 1;
        } else {
          text += spellingOf(*q);
        }
        text += ' ';
      } else if (is_expansion && x->is_pack && i < x->texts.size()) {
        const std::string_view element = x->texts[i];
        const bool is_open = element.ends_with("...");
        text += element.substr(0, element.size() - 3 * is_open);
        is_pack |= is_open;
      } else {
        for (const std::string &element : x->texts)
          text += x->is_pack ? element + ',' : element;
      }
    }
    texts.push_back(is_pack ? text + "..." : text);
  }
}

// The normal form of concept `tmpl`, whose arguments are `texts`.
Parser::NormalForm Parser::normalizeConcept(const Template &tmpl, std::span<const std::string> texts) {
  std::vector<ParamText> params;
  const NamesGuard guard(*this, tmpl.outer);
  for (size_t i = 0; i != tmpl.params.size(); ++i) {
    const TemplateParam &p = tmpl.params[i];
    ParamText x{p.name, p.is_pack, {}};
    if (p.is_pack)
      x.texts.assign(texts.begin() + std::min(i, texts.size()), texts.end());
    else if (i < texts.size())
      x.texts.push_back(texts[i]);
    else if (p.default_token)
      addArgTexts(&tokens[p.default_token], endOfTemplateArg(&tokens[p.default_token]), params, x.texts);
    params.push_back(std::move(x));
  }
  return normalize(tmpl.first_token, /*is_clause=*/false, params);
}

// The texts of the arguments between `p`, the start of the name of a concept, and `after`.
void Parser::addConceptArgs(const Token *p, const Token *after, std::span<const ParamText> params,
                            std::vector<std::string> &texts) {
  while (p != after && !p->is(Tok::Less))
    ++p;
  if (p == after || p[1].is(Tok::Greater))
    return;
  do {
    const Token *const end = endOfTemplateArg(++p);
    addArgTexts(p, end, params, texts);
    p = end;
  } while (p->is(Tok::Comma));
}

// [temp.constr.normal]. `params`: the names that the constraint at `token` uses.
Parser::NormalForm Parser::normalize(uint32_t token, bool is_clause, std::span<const ParamText> params) {
  const Token *const outer = std::exchange(t, &tokens[token]);
  NormalForm all{NormalForm::Or, {}, {}};
  do {
    NormalForm conjunction{NormalForm::And, {}, {}};
    do {
      const Token *after = nullptr;
      auto is_whole = [&](const Token *p) {
        return is_clause || p->is(Tok::AmpAmp) || p->is(Tok::PipePipe) || p->is(Tok::Semi) || p->is(Tok::RParen);
      };
      if (const Template *tmpl = conceptAt(t, after); tmpl && is_whole(after)) {
        std::vector<std::string> texts;
        addConceptArgs(t, after, params, texts);
        t = after;
        conjunction.parts.push_back(normalizeConcept(*tmpl, texts));
      } else if (at(Tok::LParen) && !isAtomInParentheses(t) && is_whole(afterBracket(t))) {
        after = afterBracket(t);
        conjunction.parts.push_back(normalize(indexOf(t) + 1, false, params));
        t = after;
      } else {
        const Token *const start = t;
        skipAtom(is_clause);
        std::string text = std::to_string(indexOf(start));
        for (const ParamText &x : params) {
          if (std::none_of(start, t, [&](const Token &q) { return q.is(Tok::Identifier) && q.ident == x.name; }))
            continue;
          text += ';';
          for (const std::string &element : x.texts)
            text += element + ',';
        }
        conjunction.parts.push_back({NormalForm::Atom, std::move(text), {}});
      }
    } while (accept(Tok::AmpAmp));
    all.parts.push_back(std::move(conjunction));
  } while (accept(Tok::PipePipe));
  t = outer;
  return all.parts.size() == 1 ? std::move(all.parts[0]) : std::move(all);
}

// The parameters of the declaration itself have numbers, for the names do not matter.
static std::string numberOf(size_t i) { return '#' + std::to_string(i); }

// What the template and the clause behind its function, if `f` is not null, demand.
Parser::NormalForm Parser::normalFormOf(const Template *tmpl, const Function *f) {
  NormalForm form{NormalForm::And, {}, {}};
  std::vector<ParamText> params;
  if (tmpl) {
    const NamesGuard guard(*this, tmpl->outer);
    for (size_t i = 0; i != tmpl->params.size(); ++i) {
      const TemplateParam &p = tmpl->params[i];
      if (p.has_constraint) {
        const Token *after = nullptr, *const start = &tokens[p.declaration];
        if (const Template *c = conceptAt(start, after)) {
          std::vector<std::string> texts{numberOf(i)};
          addConceptArgs(start, after, params, texts);
          form.parts.push_back(normalizeConcept(*c, texts));
        }
      }
      params.push_back({p.name, p.is_pack, {numberOf(i) + (p.is_pack ? "..." : "")}});
    }
    if (tmpl->requires_token)
      form.parts.push_back(normalize(tmpl->requires_token, true, params));
  }
  if (f && f->requires_token) {
    const NamesGuard guard(*this, f->body_scope ? f->body_scope : f->scope);
    form.parts.push_back(normalize(f->requires_token, true, params));
  }
  return form;
}

// Whether the constraint is true if exactly the `atoms` are.
bool Parser::NormalForm::holds(const std::set<std::string_view> &atoms) const {
  auto part_holds = [&](const NormalForm &part) { return part.holds(atoms); };
  return kind == Atom  ? atoms.contains(text)
         : kind == And ? std::all_of(parts.begin(), parts.end(), part_holds)
                       : std::any_of(parts.begin(), parts.end(), part_holds);
}

// [temp.constr.order]: whether `b` is true in each case in which `rest` and `atoms` are.
bool Parser::subsumes(std::vector<const NormalForm *> rest, std::set<std::string_view> atoms, const NormalForm &b) {
  std::vector<const NormalForm *> choices;
  while (!rest.empty()) {
    const NormalForm &form = *rest.back();
    rest.pop_back();
    if (form.kind == NormalForm::Or) {
      choices.push_back(&form);
      continue;
    }
    if (form.kind == NormalForm::Atom)
      atoms.insert(form.text);
    for (const NormalForm &part : form.parts)
      rest.push_back(&part);
  }
  // More atoms never make it false. A choice that is true already says nothing new.
  if (b.holds(atoms))
    return true;
  std::erase_if(choices, [&](const NormalForm *form) { return form->holds(atoms); });
  if (choices.empty())
    return false;
  const NormalForm &choice = *choices.back();
  return std::all_of(choice.parts.begin(), choice.parts.end(), [&](const NormalForm &part) {
    choices.back() = &part;
    return subsumes(choices, atoms, b);
  });
}

// Returns 1 if `a` demands what `b` does and more, -1 for the opposite, otherwise 0.
int Parser::compareForms(const NormalForm &a, const NormalForm &b) {
  const bool a_has_b = subsumes({&a}, {}, b), b_has_a = subsumes({&b}, {}, a);
  return a_has_b == b_has_a ? 0 : a_has_b ? 1 : -1;
}

int Parser::compareTemplateConstraints(const Template &a, const Template &b) {
  if (!a.requires_token && !a.has_constraint && !b.requires_token && !b.has_constraint)
    return 0;
  return compareForms(normalFormOf(&a, nullptr), normalFormOf(&b, nullptr));
}

int Parser::compareConstraints(const Function &f, const Function &g) {
  auto template_of = [](const Function &x) { return x.instance ? x.instance->from : nullptr; };
  auto is_constrained = [&](const Function &x) {
    const Template *const from = template_of(x);
    return x.requires_token || (from && (from->has_constraint || from->requires_token));
  };
  if (!is_constrained(f) && !is_constrained(g))
    return 0;
  return compareForms(normalFormOf(template_of(f), &f), normalFormOf(template_of(g), &g));
}

// Whether two declarations say the same after "requires"; 0 stands for nothing.
bool Parser::isSameConstraint(uint32_t a, uint32_t b, TemplateParams a_params, TemplateParams b_params) {
  if (a == b || !a || !b)
    return a == b;
  auto text_of = [&](uint32_t first, TemplateParams params) {
    const Token *const outer = std::exchange(t, &tokens[first]);
    skipConstraint();
    const Token *const end = std::exchange(t, outer);
    return textWithNumbers(&tokens[first], end, params);
  };
  return text_of(a, a_params) == text_of(b, b_params);
}

// The names of the parameters do not matter.
std::string Parser::textWithNumbers(const Token *p, const Token *end, TemplateParams params) {
  std::string text;
  for (; p != end; ++p) {
    const auto named = std::find_if(params.begin(), params.end(), [&](const TemplateParam &q) {
      return q.name && p->is(Tok::Identifier) && q.name == p->ident;
    });
    text += named == params.end() ? std::string(spellingOf(*p)) : "#" + std::to_string(named - params.begin());
    text += ' ';
  }
  return text;
}
