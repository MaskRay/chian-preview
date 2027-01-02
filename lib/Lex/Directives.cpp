//===- Directives.cpp - The lines that start with # -----------------------===//
#include "Lex/Literal.h"
#include "Lex/Preprocessor.h"
#include <sys/stat.h>

using namespace lamvil;

void Preprocessor::leaveMacros() {
  for (const Replacement &r : replacements)
    if (r.macro)
      r.macro->is_disabled = false;
  replacements.clear();
}

bool Preprocessor::recover() {
  if (!diags.has_failed)
    return true;
  if (!diags.keeps_going || !diags.goOn())
    return false;
  leaveMacros();
  if (lexer->in_directive)
    finishDirective();
  return true;
}

void Preprocessor::finishDirective() {
  leaveMacros();
  lexer->pos = lexer->endOfLine(lexer->pos);
  lexer->in_directive = false;
}

// Completion: whether the directive whose name ends at `p` has the cursor. The parser gets "#" and the cursor then,
// which stand for the names of the macros, and nothing after them.
bool Preprocessor::endsAtCursor(const char *p) {
  if (!cursor_at || cursor_at < p || cursor_at >= lexer->endOfLine(p))
    return false;
  Token t = {};
  t.kind = Tok::Hash, t.loc = lexer->loc(p);
  tokens.push(t);
  t.kind = Tok::Identifier, t.ident = const_cast<Identifier *>(cursor);
  tokens.push(t);
  conditionals.resize(frames.back().num_conditionals);
  lexer->pos = frames.back().file->end, lexer->in_directive = false;
  return true;
}

void Preprocessor::directive(const Token &hash) {
  ++num_directives;
  lexer->in_directive = true;
  Token t;
  lexer->lex(t);
  std::string_view name = t.is(Tok::Identifier) ? t.ident->name : "";
  Frame &f = frames.back();
  if (cursor_at) [[unlikely]]
    if ((name.starts_with("if") || name.starts_with("elif") || name == "undef") && endsAtCursor(lexer->pos))
      return;
  // Inline also with the call of noteUse, which costs nothing without a record.
  auto macro_name = [&]() __attribute__((always_inline)) {
    Token n;
    lexer->lex(n);
    if (!checkMacroName(n))
      return id_defined;
    if (record && n.ident->macro)
      noteUse(*n.ident, n.loc);
    return n.ident;
  };
  if (options.is_preprocessed && (name == "define" || name == "undef")) {
    // clang -dD writes these, whose macros are expanded already.
  } else if (name == "define") {
    define();
  } else if (name == "ifdef") {
    beginConditional(hash.loc, macro_name()->macro);
  } else if (name == "ifndef") {
    Identifier *id = macro_name();
    if (f.num_tokens == tokens.size() && f.num_directives + 1 == num_directives)
      f.guard = id;
    beginConditional(hash.loc, !id->macro);
  } else if (name == "if") {
    if (f.num_tokens == tokens.size() && f.num_directives + 1 == num_directives) {
      // "#if !defined(X)" and "#if !defined X" are guards as well.
      const char *start = lexer->pos;
      Token a, b;
      lexer->lex(a), lexer->lex(b);
      if (a.is(Tok::Exclaim) && b.is(Tok::Identifier) && b.ident == id_defined) {
        lexer->lex(a);
        bool is_open = a.is(Tok::LParen);
        if (is_open)
          lexer->lex(a), lexer->lex(b);
        lexer->lex(is_open ? b : a.is(Tok::Identifier) ? b : a);
        if (a.is(Tok::Identifier) && b.is(Tok::Eof))
          f.guard = a.ident;
      }
      lexer->pos = start;
    }
    beginConditional(hash.loc, condition());
  } else if (name == "elif" || name == "else" || name == "elifdef" || name == "elifndef") {
    if (conditionals.size() == f.num_conditionals)
      return fail(hash.loc, "#" + std::string(name) + " without #if");
    if (conditionals.back().has_else)
      return fail(hash.loc, "#" + std::string(name) + " after #else");
    if (conditionals.size() == f.num_conditionals + 1)
      f.guard = nullptr;
    conditionals.back().has_else = name == "else";
    finishDirective();
    skipGroups(hash.loc);
  } else if (name == "endif") {
    if (conditionals.size() == f.num_conditionals)
      return fail(hash.loc, "#endif without #if");
    finishDirective();
    endConditional(hash.loc);
  } else if (name == "include" || name == "include_next" || name == "import") {
    return include(hash.loc, name == "include_next");
  } else if (name == "embed") {
    return embed(hash.loc);
  } else if (name == "undef") {
    Identifier *id = macro_name();
    if (id == id_defined)
      fail(hash.loc, "'defined' cannot be used as a macro name");
    id->macro = nullptr;
  } else if (name == "pragma") {
    pragma(hash.loc);
  } else if (name == "line") {
    nextExpanded(t);
    lineDirective(t);
  } else if (t.is(Tok::Number)) {
    lineDirective(t);
  } else if (name == "error") {
    const char *p = lexer->skipSpace(lexer->pos);
    fail(hash.loc, "#error " + std::string(p, lexer->endOfLine(p)));
  } else if (name == "warning") {
    const char *p = lexer->skipSpace(lexer->pos);
    warnings.emplace_back(hash.loc, std::string(p, lexer->endOfLine(p)));
  } else if (name == "assert" || name == "unassert") {
    diags.unsupported(hash.loc, "#" + std::string(name));
  } else if (!t.is(Tok::Eof) && name != "ident" && name != "sccs") {
    fail(hash.loc, "invalid preprocessing directive");
  }
  finishDirective();
}

//===----------------------------------------------------------------------===//
// Definitions
//===----------------------------------------------------------------------===//

void Preprocessor::recordDefinition(const Identifier &name, const Macro &m, SourceLoc loc) {
  // Not those of the command line and of the compiler.
  if (const std::string &path = frames.back().file->path; path == "<built-in>" || path == "<command line>")
    return;
  Lexer l(state, m.text, m.text_end, 0);
  l.in_directive = true;
  l.is_line_start = false;
  SourceLoc last = loc;
  Token t;
  for (;;) {
    const char *start = l.skipSpace(l.pos);
    l.lex(t);
    if (t.is(Tok::Eof))
      break;
    last = lexer->loc(start);
  }
  record->definitions.push({&name, loc, last});
  record->places.try_emplace(&m, loc);
}

void Preprocessor::define() {
  Token name;
  lexer->lex(name);
  if (!checkMacroName(name))
    return;
  if (name.ident == id_defined)
    return fail(name.loc, "'defined' cannot be used as a macro name");
  Macro *m = arena.create<Macro>();
  m->is_function = *lexer->pos == '(';
  m->text = lexer->pos;
  m->text_end = lexer->endOfLine(lexer->pos);
  name.ident->macro = m;
  if (record)
    recordDefinition(*name.ident, *m, name.loc);
  // Errors in the macros of the system do not matter unless they are used.
  if (!frames.back().file->is_system)
    lexBody(*name.ident, *m);
  lexer->pos = m->text_end;
}

void Preprocessor::lexBody(Identifier &name, Macro &m) {
  m.is_lexed = true;
  // For a PreprocessingRecord the tokens have places: the text is behind the name.
  SourceLoc base = 0;
  if (record)
    if (const auto it = record->places.find(&m); it != record->places.end())
      base = it->second + name.name.size();
  Lexer l(state, m.text, m.text_end, base);
  l.in_directive = true;
  l.is_line_start = false;
  // The text has no location of its own.
  auto error = [&](const char *what) { fail(lexer->loc(lexer->pos), "macro " + std::string(name.name) + ": " + what); };
  Token t;
  if (m.is_function) {
    std::vector<Identifier *> params;
    l.lex(t);
    // Behind a comma there has to be a parameter.
    for (l.lex(t); !t.is(Tok::RParen) || !params.empty(); l.lex(t)) {
      if (t.is(Tok::Ellipsis)) {
        m.is_variadic = true;
        params.push_back(id_va_args);
      } else if (t.is(Tok::Identifier)) {
        if (std::ranges::find(params, t.ident) != params.end())
          return error("duplicate macro parameter name");
        params.push_back(t.ident);
        l.lex(t);
        if (t.is(Tok::Comma))
          continue;
        if (t.is(Tok::RParen))
          break;
        m.is_variadic = t.is(Tok::Ellipsis);
      }
      if (m.is_variadic)
        l.lex(t);
      if (!m.is_variadic || !t.is(Tok::RParen))
        return error("expected a parameter or ')'");
      break;
    }
    m.params = arena.copy(std::span<Identifier *const>(params));
  }
  Tokens body;
  auto add = [&] {
    t.flags &= Token::LeadingSpace;
    if (t.loc)
      t.flags |= Token::FromBody;
    if (t.is(Tok::Identifier))
      for (uint32_t i = 0; i != m.params.size(); ++i)
        if (m.params[i] == t.ident) {
          t.kind = Tok::Param;
          t.length = i;
        }
    body.push(t);
  };
  // Of the __VA_OPT__ that is open: its index and the parentheses in it.
  uint32_t va_opt = ~0u, depth = 0;
  bool is_first = true, after_paste = false;
  for (l.lex(t); !t.is(Tok::Eof); l.lex(t)) {
    bool was_paste = after_paste;
    after_paste = false;
    if (t.is(Tok::Hash) && m.is_function) {
      uint8_t space = t.flags & Token::LeadingSpace;
      l.lex(t);
      t.flags = space;
      bool is_va_opt = t.is(Tok::Identifier) && t.ident == id_va_opt && m.is_variadic;
      if (!is_va_opt)
        add();
      if (is_va_opt)
        t.flags |= Token::Stringify;
      else if (body.back().is(Tok::Param))
        body.back().flags |= Token::Stringify;
      else
        return error("'#' is not before a parameter");
      if (!is_va_opt) {
        is_first = false;
        continue;
      }
    }
    if (t.is(Tok::HashHash)) {
      if (is_first || was_paste)
        return error("'##' without a token on its left");
      body.back().flags |= Token::PasteNext;
      // After __VA_OPT__(...) its flags count, not those of its last token.
      if (va_opt == ~0u)
        for (uint32_t i = body.size(); i--;)
          if (body[i].is(Tok::VAOpt) && i + body[i].match + 1 == body.size()) {
            if (body[i].match)
              body.back().flags &= ~Token::PasteNext;
            body[i].flags |= Token::PasteNext;
          }
      after_paste = true;
      continue;
    }
    is_first = false;
    if (t.is(Tok::Identifier) && t.ident == id_va_opt && m.is_variadic) {
      uint8_t flags = t.flags;
      l.lex(t);
      if (!t.is(Tok::LParen) || va_opt != ~0u)
        return error("'__VA_OPT__' without its parentheses");
      va_opt = body.size();
      t.kind = Tok::VAOpt;
      t.flags = flags & (Token::LeadingSpace | Token::Stringify);
      t.loc = 0;
      t.match = 0;
      body.push(t);
      depth = 0;
      is_first = true;
      continue;
    }
    if (va_opt != ~0u) {
      depth += t.is(Tok::LParen);
      if (t.is(Tok::RParen) && !depth--) {
        if (was_paste)
          return error("'##' without a token on its right");
        body[va_opt].match = body.size() - va_opt - 1;
        va_opt = ~0u;
        continue;
      }
    }
    add();
  }
  if (after_paste)
    return error("'##' without a token on its right");
  if (va_opt != ~0u)
    return error("'__VA_OPT__' without its parentheses");
  m.body = arena.copy(std::span<const Token>(body.begin(), body.size()));
}

//===----------------------------------------------------------------------===//
// Conditionals
//===----------------------------------------------------------------------===//

void Preprocessor::beginConditional(SourceLoc loc, bool value) {
  if (!recover())
    return;
  conditionals.push_back({loc, value, false});
  finishDirective();
  if (!value)
    skipGroups(loc);
}

void Preprocessor::endConditional(SourceLoc) {
  conditionals.pop_back();
  Frame &f = frames.back();
  if (!f.guard || conditionals.size() != f.num_conditionals || f.is_guard_closed)
    return;
  f.is_guard_closed = true;
  f.num_tokens = tokens.size();
  f.num_directives = num_directives;
}

void Preprocessor::skipGroups(SourceLoc from) {
  uint32_t depth = 0;
  auto end_at = [&](SourceLoc loc) {
    if (record)
      record->skipped.push({from, loc});
  };
  const char *p = lexer->pos, *group = p;
  auto has_cursor = [&](const char *end) {
    if (!cursor_at || cursor_at < group || cursor_at >= end)
      return false;
    conditionals.back().was_taken = true;
    lexer->pos = group;
    return true;
  };
  for (;;) {
    // p is at the end of a line.
    if (*p != '\n') {
      if (!has_cursor(p))
        lexer->pos = p;
      return;
    }
    p = lexer->skipSpace(p + 1);
    if (*p != '#' && !(*p == '%' && p[1] == ':')) {
      p = lexer->endOfLine(p);
      continue;
    }
    SourceLoc loc = lexer->loc(p);
    p = lexer->skipSpace(p + (*p == '#' ? 1 : 2));
    const char *start = p;
    while (*p >= 'a' && *p <= 'z')
      ++p;
    std::string_view name(start, p - start);
    if (name.starts_with("if")) {
      depth += name == "if" || name == "ifdef" || name == "ifndef";
    } else if (name == "endif") {
      if (!depth) {
        if (has_cursor(start))
          return;
        lexer->pos = lexer->endOfLine(p);
        end_at(loc);
        return endConditional(loc);
      }
      --depth;
    } else if (!depth && name.starts_with("el")) {
      if (has_cursor(start) || (cursor_at && name != "else" && endsAtCursor(p)))
        return;
      Conditional &c = conditionals.back();
      Frame &f = frames.back();
      if (conditionals.size() == f.num_conditionals + 1)
        f.guard = nullptr;
      if (c.has_else)
        return fail(loc, "#" + std::string(name) + " after #else");
      if (name == "else") {
        c.has_else = true;
        if (!c.was_taken) {
          c.was_taken = true;
          lexer->pos = lexer->endOfLine(p);
          return end_at(loc);
        }
      } else if (!c.was_taken && (name == "elif" || name == "elifdef" || name == "elifndef")) {
        lexer->pos = p;
        lexer->in_directive = true;
        bool value;
        if (name == "elif") {
          value = condition();
        } else {
          Token t;
          lexer->lex(t);
          value = checkMacroName(t) && bool(t.ident->macro) == (name == "elifdef");
          if (record && t.is(Tok::Identifier) && t.ident->macro)
            noteUse(*t.ident, t.loc);
        }
        replacements.clear();
        finishDirective();
        if (diags.has_failed)
          return;
        if (value) {
          conditionals.back().was_taken = true;
          return end_at(loc);
        }
        group = p = lexer->pos;
        continue;
      }
      group = lexer->endOfLine(p);
    }
    p = lexer->endOfLine(p);
  }
}

bool Preprocessor::condition() {
  Token t;
  nextExpanded(t);
  Value v = conditional(t, true);
  if (!t.is(Tok::Eof))
    fail(t.loc, "expected an operator in a preprocessor condition");
  return v.bits;
}

static unsigned precedence(Tok k) {
  switch (k) {
  case Tok::PipePipe:
    return 1;
  case Tok::AmpAmp:
    return 2;
  case Tok::Pipe:
    return 3;
  case Tok::Caret:
    return 4;
  case Tok::Amp:
    return 5;
  case Tok::EqualEqual:
  case Tok::ExclaimEqual:
    return 6;
  case Tok::Less:
  case Tok::Greater:
  case Tok::LessEqual:
  case Tok::GreaterEqual:
    return 7;
  case Tok::LessLess:
  case Tok::GreaterGreater:
    return 8;
  case Tok::Plus:
  case Tok::Minus:
    return 9;
  case Tok::Star:
  case Tok::Slash:
  case Tok::Percent:
    return 10;
  default:
    return 0;
  }
}

// Begins behind `t`, with the operands of commas, and ends at the token that closes it.
Preprocessor::Value Preprocessor::enclosed(Token &t, bool is_evaluated) {
  Value v;
  do {
    nextExpanded(t);
    v = conditional(t, is_evaluated);
  } while (t.is(Tok::Comma));
  return v;
}

Preprocessor::Value Preprocessor::conditional(Token &t, bool is_evaluated) {
  Value c = binary(t, 1, is_evaluated);
  if (!t.is(Tok::Question))
    return c;
  Value a = enclosed(t, is_evaluated && c.bits);
  if (!t.is(Tok::Colon)) {
    fail(t.loc, "expected ':'");
    return {};
  }
  nextExpanded(t);
  Value b = conditional(t, is_evaluated && !c.bits);
  return {c.bits ? a.bits : b.bits, a.is_unsigned || b.is_unsigned};
}

Preprocessor::Value Preprocessor::binary(Token &t, unsigned min_precedence, bool is_evaluated) {
  Value l = unary(t, is_evaluated);
  // In C++ "and" and its like are operators.
  auto kind = [&] { return t.is(Tok::Identifier) ? t.ident->kind : t.kind; };
  for (unsigned p; (p = precedence(kind())) >= min_precedence && p;) {
    Tok op = kind();
    SourceLoc loc = t.loc;
    nextExpanded(t);
    bool uses_right = op == Tok::AmpAmp ? l.bits != 0 : op == Tok::PipePipe ? l.bits == 0 : true;
    Value r = binary(t, p + 1, is_evaluated && uses_right);
    bool is_unsigned = l.is_unsigned || r.is_unsigned;
    int64_t a = l.bits, b = r.bits;
    auto compare = [&](auto fn) { return Value{is_unsigned ? fn(l.bits, r.bits) : fn(a, b)}; };
    switch (op) {
    case Tok::PipePipe:
      l = {l.bits || r.bits};
      break;
    case Tok::AmpAmp:
      l = {l.bits && r.bits};
      break;
    case Tok::Pipe:
      l = {l.bits | r.bits, is_unsigned};
      break;
    case Tok::Caret:
      l = {l.bits ^ r.bits, is_unsigned};
      break;
    case Tok::Amp:
      l = {l.bits & r.bits, is_unsigned};
      break;
    case Tok::EqualEqual:
      l = {l.bits == r.bits};
      break;
    case Tok::ExclaimEqual:
      l = {l.bits != r.bits};
      break;
    case Tok::Less:
      l = compare([](auto x, auto y) { return x < y; });
      break;
    case Tok::Greater:
      l = compare([](auto x, auto y) { return x > y; });
      break;
    case Tok::LessEqual:
      l = compare([](auto x, auto y) { return x <= y; });
      break;
    case Tok::GreaterEqual:
      l = compare([](auto x, auto y) { return x >= y; });
      break;
    case Tok::LessLess:
    case Tok::GreaterGreater: {
      // A negative count shifts the other way.
      bool is_left = op == Tok::LessLess;
      if (!r.is_unsigned && b < 0)
        is_left = !is_left, r.bits = -r.bits;
      if (is_left)
        l.bits = r.bits < 64 ? l.bits << r.bits : 0;
      else if (l.is_unsigned)
        l.bits = r.bits < 64 ? l.bits >> r.bits : 0;
      else
        l.bits = a >> std::min<uint64_t>(r.bits, 63);
      break;
    }
    case Tok::Plus:
      l = {l.bits + r.bits, is_unsigned};
      break;
    case Tok::Minus:
      l = {l.bits - r.bits, is_unsigned};
      break;
    case Tok::Star:
      l = {l.bits * r.bits, is_unsigned};
      break;
    default:
      if (!r.bits) {
        if (is_evaluated)
          fail(loc, "division by zero in a preprocessor condition");
        l = {0, is_unsigned};
      } else if (is_unsigned) {
        l = {op == Tok::Slash ? l.bits / r.bits : l.bits % r.bits, true};
      } else if (b == -1) {
        l = {op == Tok::Slash ? -l.bits : 0};
      } else {
        l = {uint64_t(op == Tok::Slash ? a / b : a % b)};
      }
    }
  }
  return l;
}

Preprocessor::Value Preprocessor::number(const Token &t) {
  std::string_view s = textOf(t);
  const unsigned prefix = prefixBase(s), base = prefix ? prefix : s[0] == '0' ? 8 : 10;
  size_t i = prefix ? 2 : 0;
  uint64_t value = 0;
  bool overflows = false;
  for (; i != s.size(); ++i) {
    char c = s[i];
    if (c == '\'') {
      // 0x'1 and 1'u
      overflows |= (i == 2 && prefix) || !isxdigit(uint8_t(s[i + 1]));
      continue;
    }
    unsigned d = c >= '0' && c <= '9' ? c - '0' : isxdigit(uint8_t(c)) ? (c | 32) - 'a' + 10 : 99;
    if (d >= base)
      break;
    overflows |= __builtin_mul_overflow(value, uint64_t(base), &value) || __builtin_add_overflow(value, d, &value);
  }
  // u before or after l, ll or z
  std::string_view suffix = s.substr(i);
  const bool is_bit_int = isBitIntSuffix(suffix, options.lang.isCXX());
  const bool has_u = suffix.find_first_of("uU") != suffix.npos;
  if (has_u)
    suffix = (suffix[0] | 32) == 'u' ? suffix.substr(1) : suffix.substr(0, suffix.size() - 1);
  const bool is_unsigned = int64_t(value) < 0 || has_u;
  const bool is_valid = is_bit_int || suffix.empty() || suffix == "l" || suffix == "L" || suffix == "ll" ||
                        suffix == "LL" || (options.lang.isCXX() && (suffix == "z" || suffix == "Z"));
  if (overflows || !is_valid || (i == 2 && prefix))
    fail(t.loc, "invalid number in a preprocessor condition");
  return {value, is_unsigned};
}

Preprocessor::Value Preprocessor::unary(Token &t, bool is_evaluated) {
  Value v;
  Tok kind = t.is(Tok::Identifier) ? t.ident->kind : t.kind;
  switch (kind) {
  case Tok::Number:
    v = number(t);
    break;
  case Tok::Char: {
    const TextLiteral c = decodeCharacter(textOf(t), options.lang.short_wchar);
    if (c.error)
      fail(t.loc, c.error);
    if (!c.suffix.empty())
      fail(t.loc, "character constant with a suffix in a preprocessor condition");
    // 'ab' is an int. u8'a' is a char in C++ without char8_t, but not in C23.
    const bool is_char = c.encoding == Encoding::None
                             ? c.units.size() == 1
                             : c.encoding == Encoding::UTF8 && options.lang.isCXX() && !options.lang.hasChar8();
    uint64_t value = characterValue(c, options.unsigned_char);
    if (is_char && !options.unsigned_char)
      value = int8_t(value);
    v = {value, is_char ? options.unsigned_char : c.encoding != Encoding::None && c.encoding != Encoding::Wide};
    break;
  }
  case Tok::LParen:
    v = enclosed(t, is_evaluated);
    if (!t.is(Tok::RParen))
      fail(t.loc, "expected ')' in a preprocessor condition");
    break;
  case Tok::Exclaim:
    nextExpanded(t);
    return {!unary(t, is_evaluated).bits};
  case Tok::Tilde:
    nextExpanded(t);
    v = unary(t, is_evaluated);
    return {~v.bits, v.is_unsigned};
  case Tok::Minus:
    nextExpanded(t);
    v = unary(t, is_evaluated);
    return {-v.bits, v.is_unsigned};
  case Tok::Plus:
    nextExpanded(t);
    return unary(t, is_evaluated);
  case Tok::True:
    v = {1};
    break;
  default:
    // In C++ "and" and its like are operators.
    if (!t.is(Tok::Identifier) || isPunctuator(kind)) {
      fail(t.loc, "expected a value in a preprocessor condition");
      return {};
    }
    if (t.ident == id_defined) {
      if (!allows_defined)
        fail(t.loc, "'defined' cannot appear within this context");
      next(t);
      bool is_open = t.is(Tok::LParen);
      if (is_open)
        next(t);
      if (!checkMacroName(t))
        return {};
      v = {t.ident->macro != nullptr};
      if (record && t.ident->macro)
        noteUse(*t.ident, t.loc);
      if (is_open)
        next(t);
      if (is_open && !t.is(Tok::RParen))
        fail(t.loc, "expected ')' after 'defined'");
    }
  }
  nextExpanded(t);
  return v;
}

//===----------------------------------------------------------------------===//
// Files
//===----------------------------------------------------------------------===//

bool Preprocessor::headerName(std::string &name, bool &is_angled) {
  const char *p = lexer->skipSpace(lexer->pos);
  if (replacements.empty() && (*p == '<' || *p == '"')) {
    is_angled = *p == '<';
    const char *start = ++p;
    while (*p != (is_angled ? '>' : '"')) {
      if (*p == '\n' || p >= lexer->endOfText())
        return false;
      ++p;
    }
    name.assign(start, p);
    lexer->pos = p + 1;
    return true;
  }
  Token t;
  nextExpanded(t);
  if (t.is(Tok::String)) {
    std::string_view s = textOf(t);
    is_angled = false;
    name = s.substr(1, s.size() - 2);
    return s[0] == '"';
  }
  is_angled = true;
  if (!t.is(Tok::Less))
    return false;
  for (nextExpanded(t); !t.is(Tok::Greater); nextExpanded(t)) {
    if (t.is(Tok::Eof))
      return false;
    if (t.has(Token::LeadingSpace) && !name.empty())
      name += ' ';
    name += textOf(t);
  }
  return true;
}

// Where the framework of <Framework/Header.h> in `directory` has the header.
static std::string frameworkHeader(const std::string &directory, const std::string &name) {
  const size_t slash = name.find('/');
  return directory + "/" + name.substr(0, slash) + ".framework/Headers" + name.substr(slash);
}

SourceText *Preprocessor::findHeader(const std::string &name, bool is_angled, bool is_next) {
  if (name.empty())
    return nullptr;
  if (name[0] == '/')
    return sources.open(name);
  const SourceText &current = *frames.back().file;
  uint32_t first = is_next && current.directory != ~0u ? current.directory + 1 : 0;
  if (!is_angled && !is_next) {
    size_t slash = current.path.rfind('/');
    if (SourceText *f = sources.open(slash == std::string::npos ? name : current.path.substr(0, slash + 1) + name)) {
      if (!f->was_included) {
        f->is_system = current.is_system;
        f->directory = current.directory;
      }
      return f;
    }
    for (const std::string &d : options.quote_directories)
      if (SourceText *f = sources.open(d + "/" + name))
        return f;
  }
  const bool may_be_in_framework = name.find('/') != std::string::npos;
  SourceText *found = nullptr;
  if (const auto it = first ? found_files.end() : found_files.find(name); it != found_files.end()) {
    found = it->second;
  } else {
    for (uint32_t i = first; i < options.directories.size() && !found; ++i) {
      const IncludeDirectory &d = options.directories[i];
      if (d.is_framework && !may_be_in_framework)
        continue;
      found = sources.open(d.is_framework ? frameworkHeader(d.path, name) : d.path + "/" + name);
      if (found) {
        found->directory = i;
        found->is_system |= d.is_system;
      }
    }
    if (!first)
      found_files.emplace(name, found);
  }
  // Only the headers of a framework find those of the frameworks in it.
  const std::string_view suffix = ".framework/";
  if (const size_t at = current.path.find(suffix); !found && may_be_in_framework && at != std::string::npos) {
    found = sources.open(frameworkHeader(current.path.substr(0, at + suffix.size()) + "Frameworks", name));
    if (found) {
      found->directory = current.directory;
      found->is_system |= current.is_system;
    }
  }
  return found;
}

void Preprocessor::include(SourceLoc loc, bool is_next) {
  std::string name;
  bool is_angled = false;
  const SourceLoc first = record ? lexer->loc(lexer->skipSpace(lexer->pos)) : 0;
  if (!headerName(name, is_angled))
    return fail(loc, "expected \"FILENAME\" or <FILENAME>");
  const SourceLoc last = record ? lexer->loc(lexer->pos - 1) : 0;
  finishDirective();
  if (is_collecting_arguments)
    return diags.unsupported(loc, "#include in the arguments of a macro");
  SourceText *file = findHeader(name, is_angled, is_next);
  if (!file)
    return fail(loc, "'" + name + "' file not found");
  if (records_inclusions)
    inclusions[frames.back().inclusion].includes.push_back(file);
  // Not what -include brings in.
  if (record && frames.back().file->path != "<command line>")
    record->includes.push({first, last, file});
  if ((file->is_once && file->was_included) || (file->guard && file->guard->macro))
    return;
  if (frames.size() > 200)
    return fail(loc, "#include nested too deeply");
  enterFile(file, loc);
}

SourceText *Preprocessor::findEmbedded(SourceLoc loc, const std::string &name, bool is_angled) {
  auto open = [&](const std::string &path) -> SourceText * {
    struct stat st;
    if (stat(path.c_str(), &st) || S_ISREG(st.st_mode) || S_ISDIR(st.st_mode))
      return sources.open(path);
    // Reading it may not end.
    diags.unsupported(loc, "#embed of a device");
    return nullptr;
  };
  if (name.empty() || name[0] == '/')
    return open(name);
  if (!is_angled) {
    const std::string &current = frames.back().file->path;
    if (SourceText *f = open(current.substr(0, current.rfind('/') + 1) + name))
      return f;
    if (SourceText *f = open(name))
      return f;
  }
  for (const std::string &d : options.embed_directories)
    if (SourceText *f = open(d + "/" + name))
      return f;
  return nullptr;
}

bool Preprocessor::embedOperands(SourceLoc loc, Tok end, Embed &e) {
  bool is_angled = false;
  if (!headerName(e.name, is_angled)) {
    fail(loc, "expected \"FILENAME\" or <FILENAME>");
    return false;
  }
  Token t;
  auto expect = [&](Tok k) {
    if (!t.is(k))
      fail(t.loc, k == Tok::Identifier ? "expected identifier" : std::string("expected '") + spelling(k) + "'");
    return t.is(k);
  };
  auto value = [&](uint64_t &result) {
    nextExpanded(t);
    const bool allowed_defined = std::exchange(allows_defined, false);
    const Value v = conditional(t, true);
    allows_defined = allowed_defined;
    if (!v.is_unsigned && int64_t(v.bits) < 0)
      fail(t.loc, "invalid value '" + std::to_string(int64_t(v.bits)) + "'; must be positive");
    result = v.bits;
  };
  // Macros in them are expanded when the tokens are read again.
  auto balanced = [&](Tokens &result) {
    constexpr unsigned distance = unsigned(Tok::RParen) - unsigned(Tok::LParen);
    std::vector<Tok> open{Tok::RParen};
    for (next(t);; next(t)) {
      if (t.kind >= Tok::LParen && t.kind <= Tok::LBrace)
        open.push_back(Tok(unsigned(t.kind) + distance));
      else if ((t.is(Tok::Eof) || (t.kind >= Tok::RParen && t.kind <= Tok::RBrace)) && !expect(open.back()))
        return;
      else if (t.is(open.back()))
        open.pop_back();
      if (open.empty())
        return;
      result.push(t);
    }
  };
  uint64_t limit = ~uint64_t(0), offset = 0;
  std::vector<std::string> seen;
  for (nextExpanded(t); !t.is(end) && !diags.has_failed;) {
    if (!expect(Tok::Identifier))
      return false;
    std::string parameter(withoutUnderscores(t.ident->name));
    nextExpanded(t);
    if (t.is(Tok::ColonColon)) {
      nextExpanded(t);
      if (!expect(Tok::Identifier))
        return false;
      parameter += "::" + std::string(withoutUnderscores(t.ident->name));
      nextExpanded(t);
    }
    Tokens ignored;
    Tokens *list = parameter == "prefix"     ? &e.prefix
                   : parameter == "suffix"   ? &e.suffix
                   : parameter == "if_empty" ? &e.if_empty
                                             : &ignored;
    const bool is_limit = parameter == "limit", is_value = is_limit || parameter == "clang::offset";
    if (is_value || list != &ignored) {
      if (std::find(seen.begin(), seen.end(), parameter) != seen.end())
        fail(t.loc, "cannot specify parameter '" + parameter + "' twice in the same '#embed' directive");
      seen.push_back(parameter);
      if (!expect(Tok::LParen))
        return false;
    } else if (e.unknown.empty()) {
      e.unknown = parameter;
    }
    if (!t.is(Tok::LParen))
      continue;
    is_value ? value(is_limit ? limit : offset) : balanced(*list);
    if (!expect(Tok::RParen))
      return false;
    nextExpanded(t);
  }
  if (diags.has_failed)
    return false;
  e.file = findEmbedded(loc, e.name, is_angled);
  if (e.file) {
    // It becomes a dependency.
    sources.enter(e.file, loc);
    e.data = {e.file->begin, e.file->end};
    e.data = e.data.substr(std::min<uint64_t>(offset, e.data.size()), limit);
  }
  return !diags.has_failed;
}

void Preprocessor::embed(SourceLoc loc) {
  Embed e{};
  if (!embedOperands(loc, Tok::Eof, e))
    return;
  if (!e.unknown.empty())
    return fail(loc, "unknown embed preprocessor parameter '" + e.unknown + "'");
  if (!e.file)
    return fail(loc, "'" + e.name + "' file not found");
  finishDirective();
  if (e.data.empty())
    e.prefix = std::move(e.if_empty), e.suffix.clear();
  const size_t num_bytes = e.data.size(), size = e.prefix.size() + 2 * num_bytes - !!num_bytes + e.suffix.size();
  if (!size)
    return;
  Token *const begin = static_cast<Token *>(replacements_arena.allocate(size * sizeof(Token)));
  Token *p = std::copy(e.prefix.begin(), e.prefix.end(), begin);
  Token numbers[256];
  for (unsigned i = 0; num_bytes && i != 256; ++i)
    numbers[i] = literal(Tok::Number, std::to_string(i), {Tok::Number, 0, 0, loc, {}});
  for (size_t i = 0; i != num_bytes; ++i) {
    if (i)
      *p++ = {Tok::Comma, 0, 1, loc, {.text = ","}};
    *p++ = numbers[uint8_t(e.data[i])];
  }
  std::copy(e.suffix.begin(), e.suffix.end(), p);
  replacements.push_back({begin, begin + size, loc, nullptr, false});
  if (!is_collecting_arguments)
    expansion_loc = loc;
}

void Preprocessor::lineDirective(const Token &first) {
  SourceLoc loc = first.loc;
  // The lexer takes separators only since C23 and C++14.
  if (!first.is(Tok::Number) || textOf(first).find_first_not_of("0123456789'") != std::string_view::npos)
    return fail(loc, "expected a line number");
  uint32_t line = 0;
  for (char c : textOf(first))
    if (c != '\'')
      line = line * 10 + c - '0';
  Token t;
  nextExpanded(t);
  std::string_view file;
  if (!t.is(Tok::Eof)) {
    if (!t.is(Tok::String) || textOf(t)[0] != '"')
      return fail(t.loc, "invalid filename for a #line directive");
    TextLiteral s;
    decodeLiteral(textOf(t), s);
    file = arena.save(std::string_view(std::string(s.units.begin(), s.units.end())));
  }
  // # 1 "file" 1 3
  bool is_system = false;
  while (!t.is(Tok::Eof)) {
    nextExpanded(t);
    is_system |= t.is(Tok::Number) && textOf(t) == "3";
  }
  if (options.is_preprocessed && num_directives == 1 && tokens.empty())
    sources.original_name = file;
  sources.changeLine(lexer->loc(lexer->pos), line, file, is_system);
}

//===----------------------------------------------------------------------===//
// Pragmas
//===----------------------------------------------------------------------===//

void Preprocessor::emitPragma(SourceLoc loc, std::initializer_list<Token> words, bool expands) {
  if (keep_pragmas)
    return;
  OwnedVec<uint32_t> saved = std::move(open_brackets);
  tokens.push({Tok::PragmaBegin, 0, 0, loc, {}});
  for (Token t : words)
    emit(t);
  Token t;
  for (expands ? nextExpanded(t) : next(t); !t.is(Tok::Eof); expands ? nextExpanded(t) : next(t))
    emit(t);
  // A bracket in the line has nothing to do with those behind it.
  while (!open_brackets.empty())
    tokens[open_brackets.back()].match = tokens.size() - 1, open_brackets.pop();
  open_brackets = std::move(saved);
  tokens.push({Tok::PragmaEnd, 0, 0, loc, {}});
}

void Preprocessor::pragma(SourceLoc loc) {
  Token first, t;
  if (keep_pragmas) {
    Lexer line = *lexer;
    const size_t start = tokens.size();
    tokens.push({Tok::PragmaBegin, 0, 0, loc, {}});
    for (line.lex(t); !t.is(Tok::Eof); line.lex(t))
      tokens.push(t);
    tokens.push({Tok::PragmaEnd, 0, 0, loc, {}});
    // The text has the file once already.
    if (const Token &word = tokens[start + 1]; word.is(Tok::Identifier) && word.ident->name == "once")
      tokens.shrink(start);
  }
  lexer->lex(first);
  if (!first.is(Tok::Identifier))
    return;
  first.loc = loc;
  std::string_view word = first.ident->name;
  auto is_unroll = [](std::string_view name) {
    return name == "unroll" || name == "nounroll" || name == "unroll_and_jam" || name == "nounroll_and_jam";
  };
  if (word == "once") {
    frames.back().file->is_once = true;
  } else if (word == "push_macro" || word == "pop_macro") {
    lexer->lex(t), lexer->lex(t);
    if (!t.is(Tok::String))
      return fail(loc, "expected the name of a macro in a string");
    std::string_view name = textOf(t);
    if (name.size() < 3)
      return;
    Identifier &id = identifiers.get(name.substr(1, name.size() - 2));
    std::vector<Macro *> &stack = pushed_macros[&id];
    if (word == "push_macro") {
      stack.push_back(id.macro);
    } else if (!stack.empty()) {
      id.macro = stack.back();
      stack.pop_back();
    }
  } else if (word == "pack" || word == "redefine_extname" || is_unroll(word)) {
    emitPragma(loc, {first}, true);
  } else if (word == "weak" || word == "STDC" || word == "float_control" || word == "ms_struct") {
    emitPragma(loc, {first}, false);
  } else if (word == "GCC" || word == "clang") {
    lexer->lex(t);
    std::string_view second = t.is(Tok::Identifier) ? t.ident->name : "";
    t.loc = loc;
    if (second == "system_header") {
      // Not in the main file, where preprocessed input has it from a header.
      if (frames.back().file != main_file)
        frames.back().file->is_system = true;
    } else if (word == "GCC" && second == "poison" && !options.is_preprocessed) {
      for (lexer->lex(t); !t.is(Tok::Eof); lexer->lex(t)) {
        if (!t.is(Tok::Identifier))
          return fail(loc, "#pragma GCC poison takes identifiers");
        t.ident->macro = &poisoned;
      }
    } else if (word == "GCC" && (second == "error" || second == "warning")) {
      nextExpanded(t);
      const bool is_open = t.is(Tok::LParen);
      if (is_open)
        nextExpanded(t);
      bool is_valid = t.is(Tok::String);
      std::string text;
      for (; t.is(Tok::String); nextExpanded(t)) {
        TextLiteral s;
        decodeLiteral(textOf(t), s);
        text.append(s.units.begin(), s.units.end());
      }
      is_valid &= t.is(is_open ? Tok::RParen : Tok::Eof);
      if (!is_valid || second == "error")
        return fail(loc, is_valid ? text : "#pragma GCC " + std::string(second) + " takes a string");
      warnings.emplace_back(loc, text);
    } else if (second == "diagnostic") {
      lexer->lex(t);
      const std::string_view kind = t.is(Tok::Identifier) ? t.ident->name : "";
      lexer->lex(t);
      const std::string_view option = t.is(Tok::String) ? textOf(t) : "";
      // Behind the directive, or the macro that has a _Pragma.
      const Lexer &file = frames.back().lexer;
      const SourceLoc behind = file.loc(file.pos);
      const uint32_t before = sources.ignoredErrors(behind);
      uint32_t ignored = before;
      if (kind == "push") {
        ignored_errors.push_back(ignored);
      } else if (kind == "pop" && !ignored_errors.empty()) {
        ignored = ignored_errors.back();
        ignored_errors.pop_back();
      } else if (option.starts_with("\"-W")) {
        const uint32_t mask = ignorableErrors(option.substr(3, option.size() - 4), options.lang);
        if (kind == "ignored" || kind == "warning")
          ignored |= mask;
        else if (kind == "error" || kind == "fatal")
          ignored &= ~mask;
      }
      // All pragmas in a macro have its place. What they ignore is ignored in all of it.
      sources.setIgnoredErrors(ignored & ~before ? loc : behind, ignored);
      has_diagnostic_pragma |=
          !frames.back().file->is_system &&
          std::ranges::any_of(std::initializer_list<std::string_view>{"-Wall", "-Wextra", "-Wmost", "-Weverything",
                                                                      "return-type", "uninitialized", "fallthrough"},
                              [&](std::string_view name) { return option.find(name) != option.npos; });
    } else if ((word == "GCC" && (second == "visibility" || is_unroll(second))) ||
               (word == "clang" && (second == "attribute" || second == "fp" || second == "section" ||
                                    second == "optimize" || second == "loop")))
      emitPragma(loc, {first, t}, second != "visibility" && second != "fp" && second != "section");
  }
}

void Preprocessor::pragmaOperator(const Token &name) {
  Token t;
  next(t);
  bool is_valid = t.is(Tok::LParen);
  // The string may come from a macro.
  nextExpanded(t);
  Token string = t;
  is_valid = is_valid && t.is(Tok::String);
  next(t);
  if (!is_valid || !t.is(Tok::RParen))
    return fail(name.loc, "_Pragma takes a string in parentheses");
  std::string_view s = textOf(string);
  std::string text;
  s = s.substr(s.find('"') + 1);
  for (size_t i = 0; i + 1 < s.size(); ++i) {
    if (s[i] == '\\' && (s[i + 1] == '"' || s[i + 1] == '\\'))
      ++i;
    text += s[i];
  }
  text += '\n';
  std::string_view copy = arena.save(std::string_view(text + std::string(16, 0)));
  Lexer line(state, copy.data(), copy.data() + text.size(), 0);
  line.in_directive = true;
  Lexer *outer = std::exchange(lexer, &line);
  std::vector<Replacement> rest = std::move(replacements);
  replacements.clear();
  pragma(expansion_loc);
  replacements = std::move(rest);
  lexer = outer;
}
