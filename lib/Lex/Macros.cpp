//===- Macros.cpp - Replacement of macros ---------------------------------===//
#include "Lex/Preprocessor.h"
#include <charconv>
#include <cstring>
#include <ctime>
#include <sys/stat.h>

using namespace lamvil;

void Preprocessor::Arguments::clear() {
  num = 0, lacks_variadic = false;
  result.clear();
}

void Preprocessor::Arguments::add() {
  if (num == tokens.size())
    tokens.emplace_back(), expanded.emplace_back(), is_expanded.push_back(false);
  tokens[num].clear();
  is_expanded[num++] = false;
}

void Preprocessor::leaveReplacements() {
  while (!replacements.empty()) {
    Replacement &r = replacements.back();
    if (r.pos != r.end || r.is_barrier)
      return;
    if (r.macro)
      r.macro->is_disabled = false;
    replacements.pop_back();
    if (replacements.empty() && !num_preexpansions)
      replacements_arena.reset();
  }
}

void Preprocessor::next(Token &t) {
  if (!replacements.empty())
    leaveReplacements();
  is_from_replacement = !replacements.empty();
  if (is_from_replacement) {
    Replacement &r = replacements.back();
    if (r.pos == r.end) {
      t = {Tok::Eof, 0, 0, r.loc, {}};
      return;
    }
    t = *r.pos++;
    if (t.has(Token::FromBody)) [[unlikely]] {
      noteBodyToken(t, r.loc);
      t.flags &= ~Token::FromBody, t.loc = 0;
    }
    if (!t.loc)
      t.loc = r.loc;
    return;
  }
  for (;;) {
    lexer->lex(t);
    if (!t.is(Tok::Hash) || !t.has(Token::StartOfLine) || diags.has_failed)
      return;
    directive(t);
    // The tokens of #embed.
    if (!replacements.empty())
      return next(t);
  }
}

void Preprocessor::nextExpanded(Token &t) {
  // The space in front of a macro that expands to nothing stays: "x E()y" => "x y", which # shows.
  next(t);
  while (t.is(Tok::Identifier) && t.ident->macro && !t.has(Token::NoExpand) && expand(t)) {
    const uint8_t space = t.has(Token::LeadingSpace | Token::StartOfLine) ? Token::LeadingSpace : 0;
    next(t);
    t.flags |= space;
  }
}

Token Preprocessor::literal(Tok kind, std::string_view text, const Token &at) {
  Token t = at;
  text = arena.save(text);
  t.kind = kind;
  t.flags &= Token::LeadingSpace | Token::StartOfLine;
  t.length = text.size();
  t.text = text.data();
  if (text.size() >= Token::long_text) {
    char *copy = static_cast<char *>(arena.allocate(text.size() + 8, 8));
    uint64_t size = text.size();
    memcpy(copy, &size, 8);
    memcpy(copy + 8, text.data(), size);
    t.length = Token::long_text;
    t.text = copy + 8;
  }
  return t;
}

Token Preprocessor::stringify(std::span<const Token> tokens, uint8_t flags) {
  std::string s = "\"";
  for (const Token &t : tokens) {
    if (&t != &tokens[0] && t.has(Token::LeadingSpace | Token::StartOfLine))
      s += ' ';
    std::string_view text = textOf(t);
    if (!t.is(Tok::String) && !t.is(Tok::Char)) {
      s += text;
      continue;
    }
    for (char c : text) {
      if (c == '"' || c == '\\')
        s += '\\';
      if (c == '\n')
        s += "\\n";
      else
        s += c;
    }
  }
  // A single backslash at the end would hide the quote.
  size_t backslashes = 0;
  while (s[s.size() - 1 - backslashes] == '\\')
    ++backslashes;
  if (backslashes % 2)
    s.pop_back();
  return literal(Tok::String, s + '"', {Tok::String, flags, 0, 0, {}});
}

void Preprocessor::paste(Token &left, const Token &right) {
  std::string text(textOf(left));
  text += textOf(right);
  char *copy = static_cast<char *>(arena.allocate(text.size() + 16, 1));
  memcpy(copy, text.data(), text.size());
  memset(copy + text.size(), 0, 16);
  Lexer l(state, copy, copy + text.size(), 0);
  l.is_line_start = false;
  Token t;
  l.lex(t);
  if (!l.atEnd() || t.is(Tok::Eof))
    return fail(expansion_loc, "pasting formed '" + text + "', an invalid preprocessing token");
  t.flags = left.flags & (Token::LeadingSpace | Token::StartOfLine);
  t.loc = 0;
  left = t;
}

void Preprocessor::preexpand(const Tokens &arg, Tokens &out) {
  replacements.push_back({arg.begin(), arg.end(), 0, nullptr, true});
  ++num_preexpansions;
  out.clear();
  Token t;
  for (nextExpanded(t); !t.is(Tok::Eof); nextExpanded(t))
    out.push(t);
  --num_preexpansions;
  // After an error others may be left.
  while (!replacements.empty() && !replacements.back().is_barrier)
    replacements.pop_back();
  if (!replacements.empty())
    replacements.pop_back();
}

void Preprocessor::substitute(const Macro &m, std::span<const Token> body, Arguments &args, Tokens &out) {
  auto expanded = [&](uint32_t n) -> Tokens & {
    Tokens &from = args.tokens[n];
    bool has_macro = std::any_of(from.begin(), from.end(), [](const Token &t) {
      return t.is(Tok::Identifier) && t.ident->macro && !t.has(Token::NoExpand);
    });
    if (!has_macro)
      return from;
    if (!args.is_expanded[n]) {
      args.is_expanded[n] = true;
      preexpand(from, args.expanded[n]);
    }
    return args.expanded[n];
  };
  // Whether body[first..last] gave no token: the operands of ##, or one parameter that is expanded already.
  auto is_missing = [&](size_t first, size_t last) {
    return std::all_of(&body[first], &body[last] + 1, [&](const Token &t) {
      return t.is(Tok::Param) && !t.has(Token::Stringify) &&
             (args.tokens[t.length].empty() ||
              (first == last && args.is_expanded[t.length] && args.expanded[t.length].empty()));
    });
  };
  // pastes: out ends with the left operand of a ##; after_paste: there was a ##, maybe after nothing.
  bool pastes = false, after_paste = false;
  // That of parameters in front that gave no token.
  uint8_t space = 0;
  Tokens inner;
  for (size_t i = 0; i != body.size() && !diags.has_failed; ++i) {
    const Token &t = body[i];
    bool pastes_next = t.has(Token::PasteNext);
    std::span<const Token> items(&t, 1);
    Token string;
    bool lacks_last = false;
    if (t.is(Tok::VAOpt)) {
      inner.clear();
      Tokens &rest = expanded(m.params.size() - 1);
      if (!rest.empty())
        substitute(m, body.subspan(i + 1, t.match), args, inner);
      items = {inner.begin(), inner.size()};
      if (t.has(Token::Stringify)) {
        string = stringify(items, 0);
        items = {&string, 1};
      }
      if (!t.has(Token::Stringify) && !inner.empty()) {
        // What is missing at the ends leaves a placemarker there, so __VA_OPT__(a r) ## b => a b, if r is empty.
        size_t first = i + 1, last = i + t.match;
        while (body[first].has(Token::PasteNext))
          ++first;
        while (last != i + 1 && body[last - 1].has(Token::PasteNext))
          --last;
        if (is_missing(i + 1, first))
          pastes = false, space |= inner[0].flags & Token::LeadingSpace;
        lacks_last = is_missing(last, i + t.match);
      }
      i += t.match;
    } else if (t.is(Tok::Param)) {
      Tokens &arg = args.tokens[t.length];
      if (t.has(Token::Stringify)) {
        string = stringify({arg.begin(), arg.size()}, 0);
        items = {&string, 1};
      } else if (after_paste || pastes_next) {
        items = {arg.begin(), arg.size()};
        // The comma of ", ## __VA_ARGS__" is not pasted, and goes away with missing arguments.
        if (pastes && m.is_variadic && t.length + 1 == m.params.size() && !out.empty() && out.back().is(Tok::Comma)) {
          bool is_strict_c = !options.lang.isCXX() && !options.lang.gnu;
          if (!items.empty()) {
            // Keep the space at the call: S(a, ## __VA_ARGS__) with x => a,x and with " x" => a, x
            for (const Token &item : items)
              out.push(item);
            pastes = after_paste = pastes_next;
            continue;
          }
          if (args.lacks_variadic && !(is_strict_c && m.params.size() < 2))
            out.pop();
        }
      } else {
        Tokens &e = expanded(t.length);
        items = {e.begin(), e.size()};
      }
    }
    bool is_first = true;
    for (Token item : items) {
      if (!t.is(Tok::Param) && !t.is(Tok::VAOpt))
        item.flags &= Token::LeadingSpace | Token::FromBody;
      if (is_first && pastes) {
        paste(out.back(), item);
      } else {
        if (is_first)
          item.flags = (item.flags & (Token::NoExpand | Token::FromBody)) | (t.flags & Token::LeadingSpace) |
                       std::exchange(space, 0);
        // From an argument it is no operator.
        out.push(item);
      }
      is_first = false;
    }
    if (items.empty() && !after_paste)
      space |= t.flags & Token::LeadingSpace;
    pastes = pastes_next && (!items.empty() || pastes) && !out.empty() && !lacks_last;
    after_paste = pastes_next;
  }
}

bool Preprocessor::collectArguments(Macro &m, const Token &name, Arguments &args) {
  bool was_collecting = std::exchange(is_collecting_arguments, true);
  Token t;
  // The parenthesis.
  next(t);
  args.add();
  uint32_t depth = 0;
  for (;;) {
    next(t);
    if (t.is(Tok::Eof) || diags.has_failed) {
      if (cursor && !diags.has_failed)
        break;
      fail(name.loc, "unterminated arguments of macro " + std::string(name.ident->name));
      break;
    }
    if (t.is(Tok::RParen) && !depth--)
      break;
    depth += t.is(Tok::LParen);
    if (t.is(Tok::Comma) && !depth && !(m.is_variadic && args.num >= m.params.size())) {
      args.add();
      continue;
    }
    if (t.is(Tok::Identifier) && t.ident->macro) {
      if (t.ident->macro->is_disabled)
        t.flags |= Token::NoExpand;
      if (!is_from_replacement)
        checkPoison(t);
    }
    args.tokens[args.num - 1].push(t);
  }
  is_collecting_arguments = was_collecting;
  arguments_end = t.loc;
  return t.is(Tok::RParen) && !diags.has_failed;
}

bool Preprocessor::expand(Token &t) {
  Macro &m = *t.ident->macro;
  if (m.is_disabled) {
    t.flags |= Token::NoExpand;
    return false;
  }
  if (!is_from_replacement && !num_preexpansions)
    expansion_loc = t.loc;
  if (m.builtin != BuiltinMacro::None)
    return expandBuiltin(t, m.builtin);
  if (!m.is_lexed)
    lexBody(*t.ident, m);
  if (record && !m.is_function)
    noteUse(*t.ident, t.loc);
  uint8_t flags = t.flags & (Token::LeadingSpace | Token::StartOfLine);
  if (!m.is_function) {
    if (m.body.empty())
      return true;
    bool has_paste = std::any_of(m.body.begin(), m.body.end(), [](const Token &b) { return b.has(Token::PasteNext); });
    if (!has_paste) {
      // The usual case: one token that is no macro.
      const Token &b = m.body[0];
      if (m.body.size() == 1 && !(b.is(Tok::Identifier) && b.ident->macro)) {
        SourceLoc loc = t.loc;
        if (b.has(Token::FromBody)) [[unlikely]]
          noteBodyToken(b, loc);
        t = b;
        t.flags = flags;
        t.loc = loc;
        return false;
      }
      std::span<Token> copy = replacements_arena.copy(std::span<const Token>(m.body));
      copy[0].flags = (copy[0].flags & ~(Token::LeadingSpace | Token::StartOfLine)) | flags;
      replacements.push_back({copy.data(), copy.data() + copy.size(), t.loc, &m, false});
      m.is_disabled = true;
      return true;
    }
  }
  if (num_arguments == arguments.size())
    arguments.push_back(std::make_unique<Arguments>());
  Arguments &args = *arguments[num_arguments++];
  args.clear();
  const bool is_replaced = expandWith(t, m, args);
  --num_arguments;
  return is_replaced;
}

// Whether the macro drops the argument with the cursor.
bool Preprocessor::losesCursor(const Arguments &args) const {
  auto has_cursor = [&](const Tokens &list) {
    return std::ranges::any_of(list, [&](const Token &t) { return t.is(Tok::Identifier) && t.ident == cursor; });
  };
  return std::any_of(args.tokens.begin(), args.tokens.begin() + args.num, has_cursor) && !has_cursor(args.result);
}

// Completion: assert(p-> has no end, and with NDEBUG assert(p->x) drops the cursor. The parser gets a call of a
// function instead, whose arguments it can read.
void Preprocessor::keepCall(const Token &name, Arguments &args, bool is_closed) {
  Tokens &out = args.result;
  out.clear();
  Token t = name;
  t.flags |= Token::NoExpand;
  out.push(t);
  auto add = [&](Tok kind) {
    Token p = name;
    p.kind = kind, p.flags = 0, p.text = spelling(kind), p.length = 1;
    out.push(p);
  };
  for (uint32_t i = 0; i != args.num; ++i) {
    add(i ? Tok::Comma : Tok::LParen);
    for (const Token &a : args.tokens[i])
      out.push(a);
  }
  if (is_closed)
    add(Tok::RParen);
  const std::span<Token> copy = replacements_arena.copy(std::span<const Token>(out.begin(), out.size()));
  replacements.push_back({copy.data(), copy.data() + copy.size(), arguments_end, nullptr, false});
}

bool Preprocessor::expandWith(Token &t, Macro &m, Arguments &args) {
  const uint8_t flags = t.flags & (Token::LeadingSpace | Token::StartOfLine);
  SourceLoc end = t.loc;
  if (m.is_function) {
    // The parenthesis may be after the replacements that end here.
    bool is_call = false, has_text = true;
    for (size_t i = replacements.size(); i--;) {
      const Replacement &r = replacements[i];
      if (r.pos != r.end)
        is_call = r.pos->is(Tok::LParen);
      if (r.pos != r.end || r.is_barrier) {
        has_text = false;
        break;
      }
    }
    if (has_text)
      is_call = lexer->isBeforeLParen();
    if (!is_call)
      return false;
    if (!collectArguments(m, t, args)) {
      if (!diags.has_failed)
        keepCall(t, args, /*is_closed=*/false);
      return true;
    }
    end = arguments_end;
    if (record)
      noteInvocation(*t.ident, t.loc, end);
    size_t wanted = m.params.size(), got = args.num;
    if (!wanted && got == 1 && args.tokens[0].empty()) {
      args.num = 0;
    } else if (got + 1 == wanted && m.is_variadic) {
      args.lacks_variadic = true;
      args.add();
    } else if (got != wanted) {
      fail(t.loc,
           std::string(got < wanted ? "too few" : "too many") + " arguments for macro " + std::string(t.ident->name));
      return true;
    } else if (wanted == 1 && m.is_variadic && args.tokens[0].empty()) {
      args.lacks_variadic = true;
    }
  }
  Tokens &out = args.result;
  substitute(m, m.body, args, out);
  if (cursor && losesCursor(args)) [[unlikely]] {
    keepCall(t, args, /*is_closed=*/true);
    return true;
  }
  if (out.empty() || diags.has_failed)
    return true;
  out[0].flags = (out[0].flags & ~(Token::LeadingSpace | Token::StartOfLine)) | flags;
  const std::span<Token> copy = replacements_arena.copy(std::span<const Token>(out.begin(), out.size()));
  replacements.push_back({copy.data(), copy.data() + copy.size(), end, &m, false});
  m.is_disabled = true;
  return true;
}

static std::string quoted(std::string_view s) {
  std::string result = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\')
      result += '\\';
    result += c;
  }
  return result + '"';
}

bool Preprocessor::expandBuiltin(Token &t, BuiltinMacro kind) {
  using enum BuiltinMacro;
  const Token at = t;
  auto number = [&](uint64_t n) { t = literal(Tok::Number, std::to_string(n), at); };
  switch (kind) {
  case File:
    t = literal(Tok::String, quoted(remapPath(sources.macro_prefixes, sources.presumed(t.loc).file)), at);
    return false;
  case FileName: {
    std::string_view path = sources.presumed(t.loc).file;
    t = literal(Tok::String, quoted(remapPath(sources.macro_prefixes, path.substr(path.rfind('/') + 1))), at);
    return false;
  }
  case BaseFile:
    t = literal(Tok::String, quoted(remapPath(sources.macro_prefixes, main_file->path)), at);
    return false;
  case Line:
    number(sources.presumed(t.loc).line);
    return false;
  case Counter:
    number(counter++);
    return false;
  case Declspec:
    diags.unsupported(t.loc, "__declspec");
    return true;
  case Date:
  case Time:
  case Timestamp: {
    time_t when = 0;
    struct tm date;
    // For builds that give the same bytes every time.
    if (const char *epoch = getenv("SOURCE_DATE_EPOCH")) {
      const char *const end = epoch + strlen(epoch);
      if (const auto [last, error] = std::from_chars(epoch, end, when);
          error != std::errc() || last != end || when < 0 || when > 253402300799) {
        diags.unsupported(t.loc, "value of SOURCE_DATE_EPOCH");
        return true;
      }
      gmtime_r(&when, &date);
    } else {
      // __TIMESTAMP__ is the time of the file in which it is; that of the standard input is 0.
      if (struct stat st; kind != Timestamp)
        when = time(nullptr);
      else if (!stat(frames.back().file->path.c_str(), &st))
        when = st.st_mtime;
      localtime_r(&when, &date);
    }
    char text[32];
    strftime(text, sizeof(text),
             kind == Date   ? "\"%b %e %Y\""
             : kind == Time ? "\"%H:%M:%S\""
                            : "\"%a %b %e %H:%M:%S %Y\"",
             &date);
    t = literal(Tok::String, text, at);
    return false;
  }
  case IncludeLevel:
    number(frames.size() - 1);
    return false;
  case Pragma:
    // In an argument it stays until the result is read.
    if (num_preexpansions)
      return false;
    pragmaOperator(at);
    return true;
  case Poisoned:
    if (!is_from_replacement && !num_preexpansions)
      checkPoison(t);
    return false;
  default:
    break;
  }

  auto expect = [&](Tok k) {
    if (!t.is(k))
      fail(at.loc, std::string("expected '") + spelling(k) + "' after " + std::string(at.ident->name));
  };
  if ((kind == HasInclude || kind == HasIncludeNext || kind == HasEmbed) && !lexer->in_directive) {
    fail(at.loc, "'" + std::string(at.ident->name) + "' must be used within a preprocessing directive");
    return true;
  }
  next(t);
  // "#ifdef __has_builtin" does not come here, but "defined __has_builtin && ..." after a macro may.
  expect(Tok::LParen);
  if (diags.has_failed)
    return true;
  if (kind == HasInclude || kind == HasIncludeNext) {
    std::string name;
    bool is_angled = false;
    if (!headerName(name, is_angled)) {
      fail(at.loc, "expected \"FILENAME\" or <FILENAME>");
      return true;
    }
    next(t);
    expect(Tok::RParen);
    number(findHeader(name, is_angled, kind == HasIncludeNext) != nullptr);
    return false;
  }
  if (kind == HasEmbed) {
    Embed e{};
    if (!embedOperands(at.loc, Tok::RParen, e))
      return true;
    number(!e.file || !e.unknown.empty() ? 0 : e.data.empty() ? 2 : 1);
    return false;
  }
  const bool expands = kind == HasAttribute || kind == HasCppAttribute || kind == HasCAttribute;
  expands ? nextExpanded(t) : next(t);
  uint64_t value = 0;
  if (kind == HasWarning) {
    while (t.is(Tok::String))
      next(t);
    value = 1;
  } else if (!t.is(Tok::Identifier)) {
    fail(at.loc, "expected a name after " + std::string(at.ident->name));
    return true;
  } else {
    std::string_view scope, name = t.ident->name;
    Tok ident_kind = t.ident->kind;
    const bool is_builtin = t.ident->builtin;
    next(t);
    if (t.is(Tok::ColonColon)) {
      scope = name;
      expands ? nextExpanded(t) : next(t);
      name = t.is(Tok::Identifier) ? t.ident->name : "";
      next(t);
    }
    // The arguments of an attribute do not matter.
    if (t.is(Tok::LParen))
      for (uint32_t depth = 1; depth && !t.is(Tok::Eof);) {
        next(t);
        depth += t.is(Tok::LParen) - t.is(Tok::RParen);
        if (!depth)
          next(t);
      }
    value = kind == IsIdentifier ? ident_kind == Tok::Identifier : hasFeature(options, kind, scope, name, is_builtin);
  }
  expect(Tok::RParen);
  number(value);
  return false;
}
