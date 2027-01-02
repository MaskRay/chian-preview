//===- ParseStatements.cpp - Statements and bodies of functions -----------===//
#include "Front/Parser.h"

namespace lamvil::front {
StmtTree *Parser::stmtTree(StmtKind kind, const Token *first) {
  StmtTree *s = arena.create<StmtTree>();
  s->kind = kind;
  s->extent = extent(first);
  return s;
}

// Whether a specifier of a declaration is at t.
bool Parser::startsDeclaration() {
  switch (t->kind) {
  case Tok::Typedef:
  case Tok::Extern:
  case Tok::Static:
  case Tok::Register:
  case Tok::Thread:
  case Tok::ThreadLocal:
  case Tok::Inline:
  case Tok::Noreturn:
  case Tok::Constexpr:
  case Tok::Constinit:
  case Tok::Consteval:
  case Tok::Mutable:
  case Tok::Virtual:
  case Tok::Explicit:
  case Tok::Friend:
  case Tok::Namespace:
    return true;
  default:
    return startsType(/*is_typename_implied=*/false);
  }
}

// Whether a declaration, and not an expression, begins at t.
bool Parser::isDeclaration(bool is_condition) {
  if (isStorageWord(t->kind))
    return true;
  switch (t->kind) {
  case Tok::Auto:
    // auto(x) can be a value.
    if (peek().is(Tok::LParen) && lang.isCXX())
      break;
    return !peek().is(Tok::LBrace);
  case Tok::Alignas:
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
    return true;
  case Tok::StaticAssert:
    // C permits it in the head of a loop.
    return !is_condition || !lang.isCXX();
  case Tok::LBracket:
  case Tok::Attribute: {
    if (at(Tok::LBracket) && !peek().is(Tok::LBracket))
      return false;
    const Token *p = t;
    while (p->is(Tok::Attribute) || (p->is(Tok::LBracket) && p[1].is(Tok::LBracket)))
      p = after(p->is(Tok::Attribute) ? p + 1 : p);
    const Restore<const Token *> here(t, p);
    return isDeclaration(is_condition);
  }
  case Tok::Extension: {
    const Restore<const Token *> here(t, t + 1);
    return isDeclaration(is_condition);
  }
  default:
    break;
  }
  if (at(Tok::Identifier) && !peek().is(Tok::ColonColon) && !peek().is(Tok::Less)) {
    // The most frequent statements.
    switch (peek().kind) {
    case Tok::Equal:
    case Tok::Dot:
    case Tok::Arrow:
    case Tok::PlusPlus:
    case Tok::MinusMinus:
    case Tok::PlusEqual:
    case Tok::LBrace:
      return false;
    default:
      break;
    }
  }
  const TypeStart start = startsType(/*is_typename_implied=*/false);
  if (!start)
    // As for clang, the lack of "typename" makes "A<T>::x y;" an expression.
    return !is_failed && (start.names_dependent ? start.lacks_typename && (is_condition || !peek().is(Tok::Less))
                                                : isUnknownDeclaration());
  if (!lang.isCXX())
    return !at(Tok::Identifier) || !peek().is(Tok::Colon);
  // "T(x) = 1;" declares x, "T(x)->y;" is an expression.
  Trial trial(*this);
  const Token *const first = t;
  Specifiers s;
  if (!parseSpecifiers(s))
    return first->is(Tok::Typename) || (t = first, isUnknownDeclaration());
  switch (t->kind) {
  case Tok::Identifier:
  case Tok::Semi:
  case Tok::Operator:
  case Tok::ColonColon:
    return true;
  case Tok::LBracket:
    return peek().is(Tok::Identifier) || peek().is(Tok::LBracket);
  case Tok::Amp:
  case Tok::AmpAmp:
    if (peek().is(Tok::LBracket))
      return true;
    break;
  case Tok::Star:
  case Tok::LParen:
  case Tok::Decltype:
  case Tok::Attribute:
    break;
  default:
    return false;
  }
  if (!at(Tok::LParen))
    return true;
  // "T(x), y;" declares x and y, "T(x), y++;" is an expression.
  for (;; next()) {
    Declarator d;
    // "T(x)()->y;" is an expression, too, unless T is auto. So is "T(A<int>());".
    if (!parseDeclarator(s.type, d) || (d.id && d.id->has_args) ||
        (d.type->kind == TypeTreeKind::Function && d.type->function->has_trailing_result && !isAutoType(s.type)))
      return false;
    // "T(x)(1)(2);" is an expression.
    const bool has_arguments = at(Tok::LParen);
    if (has_arguments)
      t = after(t);
    if (at(Tok::Comma))
      continue;
    return at(Tok::Semi) || (!has_arguments && (at(Tok::Equal) || at(Tok::LBrace) || at(Tok::Colon) ||
                                                at(Tok::RParen) || at(Tok::Attribute)));
  }
}

StmtTree *Parser::parseDeclarationStatement(bool is_init) {
  const Token *const first = t;
  std::vector<DeclTree *> decls;
  while (at(Tok::Extension))
    next();
  const Token *const behind = t;
  if (atAttribute())
    refuseInFront();
  switch (t->kind) {
  case Tok::Using:
    if (is_init && peek().is(Tok::Namespace))
      return expected("expression");
    parseUsing(&decls, /*has_attributes=*/t != behind, is_init);
    break;
  case Tok::StaticAssert:
    if (is_init && lang.isCXX())
      return expected("expression");
    decls.push_back(parseStaticAssert());
    break;
  case Tok::Namespace:
    if (is_init)
      return expected("expression");
    parseNamespace();
    break;
  default:
    parseSimple(&decls, {}, first);
  }
  if (is_failed)
    return nullptr;
  StmtTree *s = stmtTree(StmtKind::Declaration, first);
  s->decls = save(decls);
  return s;
}

// A statement with its own scope. `has_condition`: the scope around it is that of its condition.
StmtTree *Parser::parseControlled(bool has_condition) {
  const Restore<Scope *> outer(scope, scope);
  enter(Scope::Block)->is_body = has_condition;
  if (!lang.isCXX() && !at(Tok::LBracket) && !at(Tok::Attribute) && isDeclaration())
    return expected("expression");
  if (at(Tok::LBrace))
    return parseBlock(/*has_scope=*/true);
  StmtTree *const s = parseStatement();
  if (lang.isCXX() || !s)
    return s;
  // In C, only a block has labels in front of declarations.
  const StmtTree *i = s;
  while (i && (i->kind == StmtKind::Label || i->kind == StmtKind::Case || i->kind == StmtKind::Default))
    i = i->body;
  return i && i != s && i->kind == StmtKind::Declaration ? fail(&tokens[base + i->extent.first], "expected expression")
                                                         : s;
}

// `has_scope`: the caller entered it.
StmtTree *Parser::parseBlock(bool has_scope) {
  const Token *const first = t;
  if (!expect(Tok::LBrace))
    return nullptr;
  const Restore<Scope *> outer(scope, scope);
  const Restore<bool> outer_fp(is_strict_fp, is_strict_fp);
  const InBrackets brackets(*this);
  if (!has_scope)
    enter(Scope::Block);
  std::vector<Identifier *> labels;
  while (at(Tok::Label)) {
    next();
    do {
      if (!at(Tok::Identifier))
        return expected("an identifier");
      labels.push_back(t->ident);
      next();
    } while (accept(Tok::Comma));
    if (!expectSemicolon(Ending::Stays))
      return nullptr;
  }
  SmallVector<StmtTree *, 16> list;
  while (!is_failed && !at(Tok::RBrace)) {
    if (at(Tok::Eof))
      break;
    if (at(Tok::PragmaBegin) && !atLoopPragma()) {
      parsePragma(list.empty() ? PragmaPlace::BlockStart : PragmaPlace::Block);
      continue;
    }
    Recovery recovery(*this);
    if (StmtTree *s = parseStatement(); s && !is_failed)
      list.push_back(s);
    if (!recovery.goOn())
      return nullptr;
  }
  if (!expect(Tok::RBrace))
    return nullptr;
  StmtTree *s = stmtTree(StmtKind::Block, first);
  s->list = save(list), s->labels = save(labels);
  return s;
}

// An expression, or a declaration of a variable with its value. `may_init`: a statement can be in front of it.
// "if (T(x[0]))" and "if (T{x})" have expressions: a declaration has an initializer behind a name, or the names of
// structured bindings.
bool Parser::hasInitializer() const {
  for (const Token *p = t; !p->is(Tok::RParen) && !p->is(Tok::Semi) && !p->is(Tok::Eof); p = after(p))
    if (p->is(Tok::Equal) || (p->is(Tok::LBrace) && p > t + 1 &&
                              (p[-1].is(Tok::RBracket) || p[-1].is(Tok::RParen) ||
                               (p[-1].is(Tok::Identifier) && !p[-2].is(Tok::ColonColon) && !p[-2].is(Tok::Typename)))))
      return true;
  return false;
}

bool Parser::parseCondition(StmtTree &s, bool may_init) {
  const InBrackets brackets(*this);
  if (may_init) {
    // Up to the semicolon, if there is one before the end.
    const Token *p = t;
    while (!p->is(Tok::RParen) && !p->is(Tok::Semi) && !p->is(Tok::Eof))
      p = after(p);
    // At a cursor the closing parenthesis can be missing.
    if (p->is(Tok::Semi) && (p < after(t - 1) || p < u.cursor)) {
      if (!lang.isCXX() && !isDeclaration(/*is_condition=*/true) &&
          !complain(t, "first clause in condition must be a declaration"))
        return false;
      if (at(Tok::Semi)) {
        next();
      } else if (isDeclaration(/*is_condition=*/true)) {
        s.init = parseDeclarationStatement(/*is_init=*/true);
      } else {
        const Token *const first = t;
        refuseLists();
        ExprTree *e = parseExpression();
        if (!e || !expect(Tok::Semi))
          return false;
        checkPacks(e);
        s.init = stmtTree(StmtKind::Expression, first);
        s.init->value = e;
      }
      if (is_failed)
        return false;
    }
  }
  // C2y, and before that an extension: if (int i = f()), also with switch, but not in a loop or behind a semicolon.
  if ((lang.isCXX() || (may_init && !s.init)) && hasInitializer() && isDeclaration(/*is_condition=*/true)) {
    std::vector<DeclTree *> decls;
    place_of_type = "a condition";
    parseSimple(&decls, {}, t, /*is_condition=*/true);
    if (is_failed || decls.empty() ||
        (decls.back()->kind != DeclTreeKind::Variable && decls.back()->kind != DeclTreeKind::Binding))
      return false;
    s.condition.variable = decls.back();
    return true;
  }
  refuseLists();
  s.condition.value = parseExpression();
  checkPacks(s.condition.value);
  return s.condition.value;
}

bool Parser::parseConditionInParens(StmtTree &s, bool may_init) {
  const Token *const open = t;
  if (!expect(Tok::LParen))
    return false;
  const Token *const first = t;
  Part part(*this);
  if (!parseCondition(s, may_init)) {
    const Token *const close = after(open) - 1;
    // if (x y ||
    //     a.
    if (u.hasCursor(first, close) && cursorLine() > first)
      return false;
    if (!close->is(Tok::RParen) || !part.skip(close))
      return false;
    s.init = nullptr, s.condition = {};
    s.condition.value = invalidTree(first);
  }
  return expect(Tok::RParen);
}

StmtTree *Parser::parseIf() {
  const Token *const first = t;
  next();
  StmtTree *s = stmtTree(StmtKind::If, first);
  const Restore<Scope *> outer(scope, scope);
  enter(Scope::Block);
  s->is_negated = at(Tok::Exclaim) && peek().is(Tok::Consteval);
  if (s->is_negated)
    next();
  if (accept(Tok::Consteval)) {
    s->is_consteval = true;
  } else {
    s->is_constexpr = accept(Tok::Constexpr);
    if (!parseConditionInParens(*s, true))
      return nullptr;
  }
  auto check_braces = [&](const char *word) {
    return !s->is_consteval || afterAttributes(t)->is(Tok::LBrace) ||
           complain(t, std::string("expected { after ") + word);
  };
  if (!check_braces("consteval"))
    return nullptr;
  if (!(s->body = parseControlled()))
    return nullptr;
  if (accept(Tok::Else) && (!check_braces("else") || !(s->other = parseControlled())))
    return nullptr;
  s->extent = extent(first);
  return s;
}

StmtTree *Parser::parseFor(bool is_expansion) {
  const Token *const first = t;
  if (is_expansion) {
    if (lang.standard < LangOptions::CXX26)
      complain(first, "expansion statements are only supported in C++2c");
    next();
  }
  next();
  if (at(Tok::CoAwait))
    return unsupported(first, "'for co_await'");
  const Token *const close = after(t) - 1;
  if (!expect(Tok::LParen))
    return nullptr;
  const Restore<ParserPlace> outer(*this);
  enter(Scope::Block);
  StmtTree *s = stmtTree(StmtKind::For, first);
  uint32_t first_slot = 0;
  {
    const InBrackets brackets(*this);
    // A colon outside of brackets, and not of ?:, is that of a range.
    const Token *colon = nullptr, *semi = nullptr;
    unsigned num_questions = 0;
    for (const Token *p = t; !p->is(Tok::RParen) && !p->is(Tok::Eof) && !colon; p = after(p)) {
      if (p->is(Tok::Semi)) {
        if (semi)
          break;
        semi = p;
      }
      num_questions += p->is(Tok::Question);
      if (p->is(Tok::Colon) && !num_questions)
        colon = p;
      else if (p->is(Tok::Colon))
        --num_questions;
    }
    auto parse_init = [&]() -> StmtTree * {
      const Token *const start = t;
      if (accept(Tok::Semi))
        return stmtTree(StmtKind::Null, start);
      if (lang.isCXX() && at(Tok::StaticAssert))
        return expected("expression");
      if (isDeclaration(/*is_condition=*/true))
        return parseDeclarationStatement(/*is_init=*/true);
      ExprTree *e = parseExpression();
      if (!e || !expect(Tok::Semi))
        return nullptr;
      checkPacks(e);
      StmtTree *init = stmtTree(StmtKind::Expression, start);
      init->value = e;
      return init;
    };
    // The range is outside of the list of an expansion statement.
    auto parseRange = [&] {
      const Restore<unsigned> outer_depth(depth, depth - is_expansion);
      const Token *const range = t;
      Part part(*this);
      ExprTree *const e = at(Tok::LBrace) ? parseBracedList() : parseExpression();
      // for (A a : x y) { a.
      return e || !u.cursor || u.hasCursor(range, close) || !close->is(Tok::RParen) || !part.skip(close)
                 ? e
                 : invalidTree(range);
    };
    if (!colon && is_expansion)
      return fail(first, "expansion statement must use the syntax of a range-based for loop");
    if (colon) {
      s->kind = is_expansion ? StmtKind::Expansion : StmtKind::RangeFor;
      if (semi && !(s->init = parse_init()))
        return nullptr;
      first_slot = function->num_slots;
      depth += is_expansion;
      const Token *const start = t;
      std::vector<AttributeTree> attributes;
      parseAttributes(attributes);
      auto *specifiers = arena.create<Specifiers>();
      if (!parseSpecifiers(*specifiers) ||
          (definesType(specifiers->type) && !complain(start, "types may not be defined in a for range declaration")))
        return nullptr;
      DeclTree *decl;
      Scope *const block = scope;
      if (specifiers->type && bracketOfBindings(isAutoType(specifiers->type))) {
        // Its names are not visible in the range.
        const Restore<Scope *> inner(scope, scope);
        const Token *const declarator = t;
        t = colon;
        next();
        if (!(s->value = parseRange()))
          return nullptr;
        const Token *const end = t;
        t = declarator;
        decl = parseBindings(*specifiers, start, attributes);
        if (!decl)
          return nullptr;
        as<BindingTree>(decl)->has_known_range = !is_expansion && !(s->value->mask & ~UsesFrame);
        if (as<BindingTree>(decl)->style != InitStyle::None)
          return fail(start, "expected ';' in 'for' statement specifier");
        if (t != colon)
          return expected("':'");
        if (as<BindingTree>(decl)->style != InitStyle::None)
          return expected("';' in 'for' statement specifier");
        t = end;
        if (u.cursor)
          initializeElement(s->value, as<BindingTree>(decl)->init, as<BindingTree>(decl)->style);
      } else {
        Declarator d;
        if (!parseDeclarator(specifiers->type, d) ||
            (d.has_scope &&
             (fail(d.at, "definition or redeclaration of " + quoted(d.name) + " not allowed inside a function"),
              true)) ||
            !expect(Tok::Colon) || !(s->value = parseRange()))
          return nullptr;
        if (!specifiers->isPlain())
          checkLoopVariable(*specifiers, d, is_expansion ? "expansion" : "loop");
        auto *v = declTree<VariableTree>(start, d.at, d.name);
        v->specifiers = specifiers, v->type = d.type;
        v->is_known_element = !is_expansion && (!isAutoType(specifiers->type) || !(s->value->mask & ~UsesFrame));
        checkPacks(d.type, d.at, "declaration type");
        attributes.insert(attributes.end(), specifiers->attributes.begin(), specifiers->attributes.end());
        attributes.insert(attributes.end(), d.attributes.begin(), d.attributes.end());
        v->setAttributes(save(attributes), arena);
        declare(SymbolKind::Variable, d.name, v, block);
        if (u.cursor)
          initializeElement(s->value, v->init, v->style);
        decl = v;
      }
      s->decls = save(std::vector<DeclTree *>{decl});
    } else {
      if (!(s->init = parse_init()))
        return nullptr;
      if (!at(Tok::Semi) && !parseCondition(*s, false))
        return nullptr;
      if (!expect(Tok::Semi) || (!at(Tok::RParen) && !(s->value = parseExpression())))
        return nullptr;
    }
  }
  checkPacks(s->value);
  if (!expect(Tok::RParen) || !(s->body = parseControlled()))
    return nullptr;
  if (is_expansion)
    s->expansion = arena.create<ExpansionTree>(
        ExpansionTree{function, outer.value().depth, first_slot, function->num_slots - first_slot});
  s->extent = extent(first);
  return s;
}

// Behind the block that is tried.
bool Parser::parseHandlers(StmtTree &s) {
  std::vector<HandlerTree> handlers;
  refuseLists();
  if (!at(Tok::Catch))
    return expected("'catch'"), false;
  while (accept(Tok::Catch)) {
    HandlerTree h;
    const Token *const first = t - 1;
    const Restore<Scope *> outer(scope, scope);
    // Parameters of the function whose body is tried.
    enter(Scope::Block)->is_body = scope->kind == Scope::Params;
    if (!expect(Tok::LParen))
      return false;
    if (!accept(Tok::Ellipsis)) {
      const InBrackets brackets(*this);
      const Token *const start = t;
      auto *specifiers = arena.create<Specifiers>();
      std::vector<AttributeTree> attributes;
      parseAttributes(attributes);
      place_of_type = "a type specifier";
      if (!parseSpecifiers(*specifiers, /*is_type_only=*/false, /*may_lack_type=*/false, Typename::Implied))
        return false;
      refuseSpecifiers(*specifiers, SpecifierPlace::TypeName);
      Declarator d;
      if (!parseDeclarator(specifiers->type, d, /*is_abstract_allowed=*/true) ||
          (d.has_scope && (fail(d.at, "exception declarator cannot be qualified"), true)))
        return false;
      auto *v = declTree<VariableTree>(start, d.at, d.name);
      v->specifiers = specifiers, v->type = d.type;
      checkPacks(d.type, d.at, "exception type");
      attributes.insert(attributes.end(), specifiers->attributes.begin(), specifiers->attributes.end());
      attributes.insert(attributes.end(), d.attributes.begin(), d.attributes.end());
      checkPlaces(attributes, AttributePlaces::OnLocal | AttributePlaces::OnFnPtr);
      checkAlignas(std::span(attributes), "a 'catch' variable");
      declare(SymbolKind::Variable, d.name, v);
      h.variable = v;
    }
    if (!expect(Tok::RParen))
      return false;
    enter(Scope::Block)->is_body = true;
    if (!(h.body = parseBlock(/*has_scope=*/true)))
      return false;
    h.extent = extent(first);
    handlers.push_back(h);
  }
  s.handlers = save(handlers);
  return !is_failed;
}

StmtTree *Parser::parseTry(bool) {
  const Token *const first = t;
  next();
  StmtTree *body = parseBlock();
  if (!body)
    return nullptr;
  StmtTree *s = stmtTree(StmtKind::Try, first);
  s->body = body;
  if (!parseHandlers(*s))
    return nullptr;
  s->extent = extent(first);
  return s;
}

std::string_view Parser::parseText(bool is_asm) {
  if (!at(Tok::String))
    return expected("a string"), "";
  TextLiteral literal;
  for (; at(Tok::String); next()) {
    const lamvil::Encoding enc = encodingOf(textOf(*t), lang.short_wchar);
    if (!is_asm && lang.standard >= LangOptions::CXX26 && enc != lamvil::Encoding::None)
      return fail(t, "an unevaluated string literal cannot have an encoding prefix"), "";
    decodeLiteral(textOf(*t), literal);
    if (literal.error)
      return fail(t, literal.error), "";
    if (!literal.suffix.empty())
      return fail(t, "string literal with user-defined suffix cannot be used here"), "";
    if (is_asm && enc != lamvil::Encoding::None)
      return fail(t, enc == lamvil::Encoding::Wide ? "cannot use wide string literal in 'asm'"
                                                   : "cannot use unicode string literal in 'asm'"),
             "";
  }
  return u.arena.save(std::string_view(std::string(literal.units.begin(), literal.units.end())));
}

// The error for the operands that the text of an asm statement names, such as "%0", "%b1" and "%[name]", or "".
static std::string_view checkAsmText(const AsmStmtTree &a) {
  const std::string_view s = a.text;
  auto has = [](std::span<const AsmOperandTree> operands, std::string_view name) {
    return std::ranges::find(operands, name, &AsmOperandTree::name) != operands.end();
  };
  auto is_digit = [&](size_t i) { return i < s.size() && s[i] >= '0' && s[i] <= '9'; };
  // An output with "+" is also an input.
  const size_t n = a.outputs.size() + a.inputs.size() + a.labels.size() +
                   std::ranges::count_if(a.outputs, [](const auto &o) { return o.constraint.starts_with('+'); });
  for (size_t i = s.find('%'); i < s.size(); i = s.find('%', i)) {
    if (++i < s.size() && std::string_view("%{|}=").find(s[i]) != std::string_view::npos) {
      ++i;
      continue;
    }
    if (i < s.size() && ((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z')))
      i += s.substr(i).starts_with("cc") ? 2 : 1;
    if (const size_t digits = i; is_digit(i)) {
      size_t number = 0;
      for (; is_digit(i) && i - digits < 9; ++i)
        number = number * 10 + (s[i] - '0');
      if (number >= n)
        return "invalid operand number in inline asm string";
    } else if (i < s.size() && s[i] == '[') {
      const size_t end = s.find(']', ++i);
      if (end == s.npos)
        return "unterminated symbolic operand name in inline assembly string";
      if (end == i)
        return "empty symbolic operand name in inline assembly string";
      const std::string_view name = s.substr(i, end - i);
      if (!has(a.outputs, name) && !has(a.inputs, name) &&
          std::ranges::none_of(a.labels, [&](const Identifier *l) { return l->name == name; }))
        return "unknown symbolic operand name in inline assembly string";
      i = end;
    } else {
      return "invalid % escape in inline assembly string";
    }
  }
  return {};
}

StmtTree *Parser::parseAsmStatement() {
  const Token *const first = t;
  next();
  auto *a = arena.create<AsmStmtTree>();
  bool has_volatile = false, has_goto = false, has_inline = false;
  for (; at(Tok::Volatile) || at(Tok::Goto) || at(Tok::Inline); next()) {
    bool &seen = at(Tok::Volatile) ? has_volatile : at(Tok::Goto) ? has_goto : has_inline;
    if (std::exchange(seen, true))
      complain(t, std::string("duplicate asm qualifier '") +
                      (at(Tok::Volatile) ? "volatile"
                       : at(Tok::Goto)   ? "goto"
                                         : "inline") +
                      "'");
  }
  if (!expect(Tok::LParen))
    return nullptr;
  const InBrackets brackets(*this);
  const Token *const text = t;
  a->text = parseText(/*is_asm=*/true);
  std::vector<AsmOperandTree> operands[2];
  std::vector<std::string_view> clobbers;
  std::vector<Identifier *> labels;
  // Operands and labels share their names.
  auto check_name = [&](std::string_view name) {
    auto is_known = [&](const auto &known) {
      return std::ranges::find(known, name, &AsmOperandTree::name) != known.end();
    };
    return (std::ranges::none_of(operands, is_known) &&
            std::ranges::none_of(labels, [&](const Identifier *l) { return l->name == name; })) ||
           complain(t, "duplicate use of asm operand name \"" + std::string(name) + "\"");
  };
  unsigned section = 0;
  while (!is_failed && section < 3u + has_goto && (at(Tok::Colon) || at(Tok::ColonColon))) {
    section += at(Tok::ColonColon) ? 2 : 1;
    next();
    while (!is_failed && !at(Tok::Colon) && !at(Tok::ColonColon) && (section == 4 || !at(Tok::RParen))) {
      if (section <= 2) {
        AsmOperandTree o{};
        if (accept(Tok::LBracket)) {
          if (!at(Tok::Identifier))
            return expected("the name of an operand");
          o.name = t->ident->name;
          if (!check_name(o.name))
            return nullptr;
          next();
          if (!expect(Tok::RBracket))
            return nullptr;
        }
        o.constraint = parseText(/*is_asm=*/true);
        if (is_failed || !expect(Tok::LParen) || !(o.value = parseExpression()) || !expect(Tok::RParen))
          return nullptr;
        operands[section - 1].push_back(o);
      } else if (section == 3) {
        clobbers.push_back(parseText(/*is_asm=*/true));
      } else {
        if (!at(Tok::Identifier))
          return fail(t, "expected identifier"), nullptr;
        if (!check_name(t->ident->name))
          return nullptr;
        labels.push_back(t->ident);
        next();
      }
      if (!accept(Tok::Comma))
        break;
    }
  }
  if (is_failed || (has_goto && section && section < 4 && !expect(Tok::Colon)) || !expect(Tok::RParen) ||
      !expectSemicolon(Ending::Stays))
    return nullptr;
  a->is_basic = !section;
  a->is_volatile = has_volatile || has_goto || operands[0].empty();
  a->outputs = save(operands[0]), a->inputs = save(operands[1]);
  a->clobbers = save(clobbers), a->labels = save(labels);
  if (const std::string_view error = a->is_basic ? "" : checkAsmText(*a);
      !error.empty() && !complain(text, std::string(error)))
    return nullptr;
  StmtTree *s = stmtTree(StmtKind::Asm, first);
  s->assembly = a;
  return s;
}

static bool isMustTail(const AttributeTree &a) { return a.rule && a.rule->name == "musttail"; }

static bool isFallthrough(const AttributeTree &a) { return a.rule && a.rule->name == "fallthrough"; }

static bool isAssumption(const AttributeTree &a) { return a.rule && a.rule->name == "assume"; }

static Likelihood likelihoodOf(std::span<const AttributeTree> attributes) {
  for (const AttributeTree &a : attributes)
    if (a.rule && (a.rule->name == "likely" || a.rule->name == "unlikely"))
      return a.rule->name == "likely" ? Likelihood::Likely : Likelihood::Unlikely;
  return Likelihood::Unknown;
}

StmtTree *Parser::parseStatement() {
  while (at(Tok::PragmaBegin) && !atLoopPragma())
    parsePragma(PragmaPlace::Block);
  if (atLoopPragma())
    return parseLoopPragmas();
  const Token *first = t;
  std::vector<AttributeTree> attributes;
  if (at(Tok::LBracket) && peek().is(Tok::LBracket)) {
    if (isDeclaration())
      return parseDeclarationStatement();
    parseAttributes(attributes);
  } else if (at(Tok::Attribute) && !isDeclaration()) {
    parseAttributes(attributes);
  }
  const bool is_label = at(Tok::Identifier) && peek().is(Tok::Colon);
  if (is_failed)
    return nullptr;
  if (!at(Tok::Asm))
    checkPlaces(attributes, is_label ? AttributePlaces::OnLabel : AttributePlaces::OnStmt);
  uint32_t exclusive = 0;
  for (const AttributeTree &a : attributes) {
    if (const std::string error = a.rule ? a.written().addTo(exclusive, *a.rule) : ""; !error.empty())
      complain(first, error);
    if (isMustTail(a) && !at(Tok::Return))
      complain(first, "'musttail' attribute only applies to return statements");
    if (isAssumption(a) && !at(Tok::Semi) && !at(Tok::Asm) &&
        !complain(first, "'assume' attribute only applies to empty statements"))
      return nullptr;
    if (isAssumption(a) && a.args.size() != 1 && !complain(first, "'assume' attribute takes one argument"))
      return nullptr;
    if (isFallthrough(a) && !at(Tok::Semi) &&
        !complain(first, "'fallthrough' attribute only applies to empty statements"))
      return nullptr;
  }
  if (!at(Tok::Semi))
    first = t;
  auto finish = [&](StmtTree *s) {
    if (s) {
      s->extent = extent(first);
      s->likelihood = likelihoodOf(attributes);
    }
    return is_failed ? nullptr : s;
  };
  auto sub_statement = [&](StmtTree &s) {
    // C++23: a label can be at the end of a block.
    if (at(Tok::RBrace))
      s.body = stmtTree(StmtKind::Null, t);
    else
      s.body = parseStatement();
    return s.body != nullptr;
  };
  switch (t->kind) {
  case Tok::LBrace:
    return finish(parseBlock());
  case Tok::Semi: {
    next();
    StmtTree *s = stmtTree(StmtKind::Null, first);
    for (const AttributeTree &a : attributes) {
      s->is_fallthrough |= isFallthrough(a);
      if (!isAssumption(a) || a.args.size() != 1)
        continue;
      // [[assume(a), assume(b)]]; => { [[assume(a)]]; [[assume(b)]]; }
      if (s->value) {
        StmtTree *const previous = finish(s);
        s = stmtTree(StmtKind::Null, first);
        s->body = previous;
      }
      checkPacks(a.args[0]);
      s->value = a.args[0];
    }
    return finish(s);
  }
  case Tok::If:
    return finish(parseIf());
  case Tok::For:
    return finish(parseFor());
  case Tok::Switch:
  case Tok::While: {
    StmtTree *s = stmtTree(at(Tok::Switch) ? StmtKind::Switch : StmtKind::While, first);
    const bool is_switch = at(Tok::Switch);
    next();
    const Restore<Scope *> outer(scope, scope);
    enter(Scope::Block);
    if (!parseConditionInParens(*s, is_switch))
      return nullptr;
    const Restore<ExprTree *> outer_value(switched, u.cursor && is_switch ? s->condition.value : switched);
    if (!(s->body = parseControlled()))
      return nullptr;
    return finish(s);
  }
  case Tok::Do: {
    next();
    StmtTree *s = stmtTree(StmtKind::Do, first);
    if (!(s->body = parseControlled(/*has_condition=*/false)) || !expect(Tok::While) || !expect(Tok::LParen))
      return nullptr;
    refuseLists();
    if (!(s->value = parseExpression()) || !expect(Tok::RParen) || !expectSemicolon(Ending::Skips))
      return nullptr;
    checkPacks(s->value);
    return finish(s);
  }
  case Tok::Case:
  case Tok::Default: {
    const bool is_case = at(Tok::Case);
    next();
    StmtTree *s = stmtTree(is_case ? StmtKind::Case : StmtKind::Default, first);
    if (is_case) {
      if (t == u.cursor && switched)
        completeExpected(assignedType(*switched));
      if (!(s->value = parseConstant()) || (accept(Tok::Ellipsis) && !(s->value_end = parseConstant())))
        return nullptr;
      checkPacks(s->value), checkPacks(s->value_end);
    }
    if (!accept(Tok::Colon)) {
      const bool is_semi = at(Tok::Semi);
      const Token *const at_tok = is_semi || !t->has(Token::StartOfLine) ? t : t - 1;
      if (!note(at_tok, is_case ? "expected ':' after 'case'" : "expected ':' after 'default'"))
        return nullptr;
      if (is_semi)
        next();
    }
    if (!sub_statement(*s))
      return nullptr;
    return finish(s);
  }
  case Tok::Goto: {
    next();
    if (accept(Tok::Star)) {
      StmtTree *s = stmtTree(StmtKind::IndirectGoto, first);
      if (!(s->value = parseExpression()) || !expectSemicolon(Ending::Skips))
        return nullptr;
      checkPacks(s->value);
      return finish(s);
    }
    if (!at(Tok::Identifier))
      return expected("identifier");
    StmtTree *s = stmtTree(StmtKind::Goto, first);
    s->word = t->ident;
    next();
    if (!expectSemicolon(Ending::Skips))
      return nullptr;
    return finish(s);
  }
  case Tok::Break:
  case Tok::Continue: {
    StmtTree *s = stmtTree(at(Tok::Break) ? StmtKind::Break : StmtKind::Continue, first);
    next();
    if (!expectSemicolon(Ending::Skips))
      return nullptr;
    return finish(s);
  }
  case Tok::Return:
  case Tok::CoReturn: {
    if (at(Tok::Return) && ctor_catch && function == ctor_catch &&
        !complain(first, "return in the catch of a function try block of a constructor is illegal"))
      return nullptr;
    StmtTree *s = stmtTree(at(Tok::Return) ? StmtKind::Return : StmtKind::CoReturn, first);
    s->is_must_tail = std::ranges::any_of(attributes, isMustTail);
    if (at(Tok::CoReturn))
      noteCoroutine(t);
    next();
    const Constructed result =
        offer(function && function->type ? Constructed{function->type->element, function->base} : Constructed());
    if (!at(Tok::Semi) && !(s->value = at(Tok::LBrace) ? parseBracedList(result) : parseExpression()))
      return nullptr;
    if (!expectSemicolon(Ending::Skips))
      return nullptr;
    checkPacks(s->value);
    return finish(s);
  }
  case Tok::Try:
    return finish(parseTry(false));
  case Tok::Asm:
    return finish(parseAsmStatement());
  case Tok::Template:
    if (peek().is(Tok::For))
      return finish(parseFor(/*is_expansion=*/true));
    if (peek().is(Tok::Less)) {
      // The body of a function, or the end of anything else.
      const Token *p = t;
      bool is_class = false;
      while (p && p->is(Tok::Template) && p[1].is(Tok::Less))
        p = afterArgs(p + 1);
      if (p && p->is(Tok::Concept)) {
        fail(p + 1, "concept declarations may only appear in global or namespace scope");
        failed_at = nullptr;
        return nullptr;
      }
      for (p = p ? p : t; !p->is(Tok::Semi) && !p->is(Tok::LBrace) && !p->is(Tok::Equal) && !p->is(Tok::Eof);
           p = after(p))
        is_class |= p->is(Tok::Class) || p->is(Tok::Struct) || p->is(Tok::Union);
      const bool is_function = p->is(Tok::LBrace) && !is_class;
      fail(is_function ? p : first, is_function ? "function definition is not allowed here"
                                                : "templates can only be declared in namespace or class scope");
      failed_at = nullptr;
      return nullptr;
    }
    break;
  case Tok::Identifier:
    if (peek().is(Tok::Colon)) {
      StmtTree *s = stmtTree(StmtKind::Label, first);
      s->word = t->ident;
      next(), next();
      // In C++ they are those of the label only in front of a semicolon.
      if (at(Tok::Attribute) && (!lang.isCXX() || afterAttributes(t)->is(Tok::Semi))) {
        attributes.clear();
        parseAttributes(attributes);
        checkPlaces(attributes, AttributePlaces::OnLabel);
      }
      if (is_failed || !sub_statement(*s))
        return nullptr;
      return finish(s);
    }
    break;
  default:
    break;
  }
  if (isDeclaration())
    return finish(parseDeclarationStatement());
  if (is_failed)
    return nullptr;
  ExprTree *e = parseExpression();
  if (!e || !expectSemicolon(Ending::Expression))
    return nullptr;
  checkPacks(e);
  StmtTree *s = stmtTree(StmtKind::Expression, first);
  s->value = e;
  return finish(s);
}

// From the colon, "try" or brace on.
void Parser::parseFunctionBody(FunctionTree &f) {
  const bool is_strict = is_strict_fp;
  // All flags are those of a new parser.
  const Restore<ParserState> outer(*this, {{f.params_scope, &f, f.owner, f.depth}});
  const Restore<const FunctionTree *> outer_body(body, &f);
  const Restore<bool> outer_operators(has_local_operators, has_local_operators);
  f.is_strict_fp |= is_strict;
  is_strict_fp = f.is_strict_fp;
  const Token *const first = t;
  createSymbolsOfParams();
  f.order = u.num_orders;
  Unit::BodyTrees trees = u.startBody(f);
  const unsigned num_errors = u.diags.num_earlier;
  f.has_function_try = accept(Tok::Try);
  if (at(Tok::Colon) && f.function_kind != FunctionKind::Constructor)
    complain(t, "only constructors take base initializers");
  if (accept(Tok::Colon)) {
    std::vector<MemberInitTree> inits;
    do {
      MemberInitTree m;
      const Token *const start = t;
      Part part(*this);
      if (atDecltype()) {
        if (TypeTree *of = parseDecltype()) {
          m.name = make<NameTree>(start);
          m.name->ownRare(arena).scope_type = of, m.name->mask = of->mask;
        }
      } else if (t == u.cursor && f.owner && f.owner->definition) {
        return completeInitialized(*f.owner->definition, inits);
      } else {
        m.name = parseName(NameUse::Type);
      }
      if (!m.name) {
        const Token *p = start;
        if (p->is(Tok::Decltype) && p[1].is(Tok::LParen))
          p = after(p + 1);
        while (!p->is(Tok::LParen) && !p->is(Tok::LBrace) && !p->is(Tok::Semi) && !p->is(Tok::Eof))
          ++p;
        if (!part.skip(p->is(Tok::Semi) || p->is(Tok::Eof) ? nullptr : after(p)))
          return;
        accept(Tok::Ellipsis);
        continue;
      }
      const Token *const values = t;
      const Constructed type = u.cursor ? initializedType(*m.name, start, f) : Constructed();
      if (atBracedList()) {
        m.is_list = true;
        ExprTree *list = parseBracedList(type);
        if (!list)
          return;
        m.args = save(std::vector<ExprTree *>{list});
      } else {
        SmallVector<ExprTree *> args;
        if (!expect(Tok::LParen) || !parseList(args, Tok::RParen, nullptr, type))
          return;
        m.args = save(args);
      }
      // A member can have the name of a parameter.
      const Symbol *const s = m.name->symbol;
      if (s && s->is_local && !m.name->isQualified())
        m.name->mask &= ~HasPack;
      DepthMask packs = m.name->mask;
      for (const ExprTree *e : m.args)
        packs |= e->mask;
      m.is_expansion = expands(packs);
      if (!m.is_expansion && m.name->mask & HasPack)
        checkPacks(m.name, start, "initializer");
      else if (!m.is_expansion)
        for (ExprTree *e : m.args)
          checkPacks(e, values, "initializer");
      m.extent = extent(start);
      inits.push_back(m);
    } while (accept(Tok::Comma));
    f.inits = save(inits);
  }
  f.body_scope = enter(Scope::Block);
  f.body_scope->is_body = true;
  StmtTree *body = parseBlock(/*has_scope=*/true);
  if (body && f.has_function_try) {
    // Handlers see the parameters, but not what the body declares.
    const Restore<Scope *> params(scope, f.params_scope);
    const Restore<FunctionTree *> in_catch(ctor_catch, f.function_kind == FunctionKind::Constructor ? &f : nullptr);
    StmtTree *s = stmtTree(StmtKind::Try, first);
    s->body = body;
    if (!parseHandlers(*s))
      return;
    s->extent = extent(first);
    body = s;
  }
  f.body = body;
  f.has_error |= errorsSince(num_errors);
  if (!trial_depth && !is_reader)
    trees.end = u.trees.mark(), u.last_body = trees;
}
} // namespace lamvil::front
