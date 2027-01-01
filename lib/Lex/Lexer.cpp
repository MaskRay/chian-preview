//===- Lexer.cpp - The tokens of a text -----------------------------------===//
#include "Lex/Lexer.h"
#include <array>

namespace lamvil {
namespace {
enum CharClass : uint8_t {
  // A letter, _, $ or a byte of a character that is not ASCII.
  Letter = 1,
  Digit = 2,
  Space = 4,
};
constexpr std::array<uint8_t, 256> char_classes = [] {
  std::array<uint8_t, 256> t{};
  for (unsigned c = 0; c != 256; ++c)
    if ((c | 32) >= 'a' && (c | 32) <= 'z' && c < 128)
      t[c] = Letter;
    else if (c >= '0' && c <= '9')
      t[c] = Digit;
    else if (c >= 128 || c == '_' || c == '$')
      t[c] = Letter;
  t[' '] = t['\t'] = t['\v'] = t['\f'] = t['\r'] = Space;
  return t;
}();
// The punctuators that no longer one starts with.
constexpr std::array<Tok, 256> single_tokens = [] {
  std::array<Tok, 256> t{};
  t['('] = Tok::LParen, t[')'] = Tok::RParen, t['['] = Tok::LBracket, t[']'] = Tok::RBracket;
  t['{'] = Tok::LBrace, t['}'] = Tok::RBrace, t[';'] = Tok::Semi, t[','] = Tok::Comma;
  t['?'] = Tok::Question, t['~'] = Tok::Tilde;
  return t;
}();
bool is(char c, uint8_t classes) { return char_classes[uint8_t(c)] & classes; }

using Bytes __attribute__((vector_size(16))) = uint8_t;

// Skips the bytes for which `test` gives 255 and not 0. 16 at a time, as the end of a loop over characters is hard to
// predict.
template <class F> const char *skipWhile(const char *p, F test) {
  for (;; p += 16) {
    Bytes c;
    memcpy(&c, p, 16);
    const Bytes goes_on = test(c);
    uint64_t half[2];
    memcpy(half, &goes_on, 16);
    if (~half[0])
      return p + std::countr_one(half[0]) / 8;
    if (~half[1])
      return p + 8 + std::countr_one(half[1]) / 8;
  }
}

// Skips letters and digits.
const char *skipIdentifier(const char *p) {
  return skipWhile(p, [](Bytes c) {
    return (Bytes)(((c | 32) - 'a') < 26) | (Bytes)((c - '0') < 10) | (Bytes)(c == '_') | (Bytes)(c >= 128) |
           (Bytes)(c == '$');
  });
}
} // namespace

bool isIdentifierBody(char c) { return is(c, Letter | Digit); }

bool isBitIntSuffix(std::string_view suffix, bool is_cxx) {
  unsigned num_u = 0;
  auto skip_u = [&] {
    if (!suffix.empty() && (suffix[0] | 32) == 'u')
      suffix.remove_prefix(1), ++num_u;
  };
  skip_u();
  if (is_cxx) {
    if (!suffix.starts_with("__"))
      return false;
    suffix.remove_prefix(2);
    skip_u();
  }
  if (!suffix.starts_with("wb") && !suffix.starts_with("WB"))
    return false;
  suffix.remove_prefix(2);
  skip_u();
  return suffix.empty() && num_u <= 1;
}

const char *spliceEnd(const char *p) {
  assert(*p == '\\');
  ++p;
  while (is(*p, Space))
    ++p;
  return *p == '\n' ? p + 1 : nullptr;
}

std::string_view textOf(const Token &t) {
  if (t.is(Tok::Identifier) || isKeyword(t.kind))
    return t.ident->name;
  if (t.length != Token::long_text)
    return {t.text, t.length};
  // setText() has put the size before the text.
  uint64_t size;
  memcpy(&size, t.text - sizeof(size), sizeof(size));
  return {t.text, size};
}

void Lexer::setText(Token &t, const char *start, const char *after) {
  size_t size = after - start;
  t.text = start;
  t.length = size;
  if (size < Token::long_text)
    return;
  char *copy = static_cast<char *>(s.arena.allocate(8 + size + 1, 8));
  uint64_t n = size;
  memcpy(copy, &n, 8);
  memcpy(copy + 8, start, size);
  copy[8 + size] = 0;
  t.text = copy + 8;
  t.length = Token::long_text;
}

// Returns the end of the comment at `p`: the newline, or after the last slash.
static const char *skipComment(LexerState &s, const char *p, const char *end) {
  if (p[1] == '/') {
    for (;;) {
      p = static_cast<const char *>(memchr(p, '\n', end - p));
      if (!p)
        return end;
      const char *q = p;
      while (is(q[-1], Space))
        --q;
      if (q[-1] != '\\')
        return p;
      ++p;
    }
  }
  const char *const start = p;
  // The star of the opening does not end it.
  for (p += 3; p < end && (p = static_cast<const char *>(memchr(p, '/', end - p))); ++p)
    if (p[-1] == '*')
      return p + 1;
  s.open_comment = start;
  return end;
}

const char *Lexer::skipSpace(const char *p) const {
  for (;;) {
    while (is(*p, Space))
      ++p;
    if (*p == '\\' && spliceEnd(p))
      p = spliceEnd(p);
    else if (*p == '/' && (p[1] == '*' || p[1] == '/'))
      p = skipComment(s, p, end);
    else
      return p;
  }
}

// Whether the quote belongs to a raw string, which can have many lines.
bool Lexer::startsRawString(const char *quote) const {
  if (*quote != '"' || quote[-1] != 'R' || !s.lang.hasRawStrings())
    return false;
  const char *before = quote - 2;
  if (*before == '8' && before[-1] == 'u')
    before -= 2;
  else if (*before == 'u' || *before == 'U' || *before == 'L')
    --before;
  return !is(*before, Letter | Digit);
}

// Behind the other quote or at the end of the line: text that is not used may have a single one. Inlined, it would make
// endOfLine save more registers.
[[gnu::noinline]] const char *Lexer::afterQuoted(const char *p) const {
  if (const char *behind = startsRawString(p) ? afterRawString(p) : nullptr)
    return behind;
  const char quote = *p++;
  while (*p != quote && *p != '\n' && p < end)
    if (*p == '\\')
      p = spliceEnd(p) ? spliceEnd(p) : p + (p[1] ? 2 : 1);
    else
      ++p;
  return p + (*p == quote);
}

const char *Lexer::endOfLine(const char *p) const {
  for (;;) {
    p = skipWhile(p, [](Bytes c) {
      return (Bytes)(c != '\n') & (Bytes)(c != '\\') & (Bytes)(c != '/') & (Bytes)(c != '"') & (Bytes)(c != '\'') &
             (Bytes)(c != 0);
    });
    switch (*p) {
    case '\n':
      return p;
    case 0:
      if (p >= end)
        return end;
      ++p;
      break;
    case '\\':
      if (const char *next = spliceEnd(p))
        p = next;
      else
        p += p[1] ? 2 : 1;
      break;
    case '/':
      p = p[1] == '/' || p[1] == '*' ? skipComment(s, p, end) : p + 1;
      break;
    default:
      p = afterQuoted(p);
    }
  }
}

bool Lexer::isBeforeLParen() const {
  const char *p = pos;
  while (*(p = skipSpace(p)) == '\n' && !in_directive) {
    ++p;
    // A directive in between is handled as if this was no call, which is seen later.
  }
  return *p == '(';
}

const char *Lexer::number(const char *p) const {
  bool has_separators = s.lang.standard == LangOptions::C23 || s.lang.standard >= LangOptions::CXX14;
  for (;; ++p) {
    if (is(*p, Letter | Digit)) {
      char c = *p | 32;
      if ((c == 'e' || c == 'p') && (p[1] == '+' || p[1] == '-'))
        ++p;
    } else if (*p == '\'' && has_separators && is(p[1], Letter | Digit)) {
      ++p;
    } else if (*p != '.') {
      return p;
    }
  }
}

// Returns null if lines are joined in it.
const char *Lexer::string(Token &t, const char *start, const char *quote) {
  const char *p = quote + 1;
  for (; *p != *quote; ++p) {
    if (*p == '\\') {
      if (spliceEnd(p))
        return nullptr;
      p += p[1] != 0;
    } else if (*p == '\n' || (!*p && p >= end)) {
      // The rest of the line is no token.
      t.kind = Tok::Unknown;
      setText(t, start, quote + 1);
      return quote + 1;
    }
  }
  t.kind = *quote == '"' ? Tok::String : Tok::Char;
  ++p;
  if (s.lang.isCXX() && *p == '_')
    while (is(*p, Letter | Digit))
      ++p;
  // Of the suffixes without _ only those of the library count: others are macros in old code.
  else if (s.lang.standard >= LangOptions::CXX14 && is(*p, Letter)) {
    const char *q = p;
    while (is(*q, Letter | Digit))
      ++q;
    std::string_view suffix(p, q - p);
    for (const char *known : {"s", "sv", "h", "min", "ms", "us", "ns", "il", "i", "if", "d", "y"})
      if (suffix == known)
        p = q;
  }
  setText(t, start, p);
  return p;
}

// Behind the raw string with this quote, without a suffix; null if it does not end.
const char *Lexer::afterRawString(const char *quote) const {
  const char *open = quote + 1;
  while (*open != '(' && open - quote <= 16 && !is(*open, Space) && *open != '\n' && *open != ')' && *open != '\\')
    ++open;
  std::string_view delimiter(quote + 1, open - quote - 1);
  for (const char *p = open; *open == '(' && (p = static_cast<const char *>(memchr(p, ')', end - p))); ++p) {
    if (std::string_view(p + 1, std::min<size_t>(end - p - 1, delimiter.size())) == delimiter &&
        p[1 + delimiter.size()] == '"')
      return p + 2 + delimiter.size();
  }
  return nullptr;
}

const char *Lexer::rawString(Token &t, const char *start, const char *quote) {
  const char *p = afterRawString(quote);
  t.kind = p ? Tok::String : Tok::Unknown;
  if (!p)
    p = quote + 1;
  else if (*p == '_' || *p == 's')
    while (is(*p, Letter | Digit))
      ++p;
  setText(t, start, p);
  return p;
}

const char *Lexer::punctuator(Token &t, const char *p) const {
  bool is_cxx = s.lang.isCXX();
  auto token = [&](Tok kind, unsigned size) {
    t.kind = kind;
    return p + size;
  };
  switch (*p) {
  case ':':
    if (p[1] == '>')
      return token(Tok::RBracket, 2);
    return p[1] == ':' ? token(Tok::ColonColon, 2) : token(Tok::Colon, 1);
  case '.':
    if (p[1] == '.' && p[2] == '.')
      return token(Tok::Ellipsis, 3);
    return p[1] == '*' && is_cxx ? token(Tok::DotStar, 2) : token(Tok::Dot, 1);
  case '+':
    if (p[1] == '+')
      return token(Tok::PlusPlus, 2);
    return p[1] == '=' ? token(Tok::PlusEqual, 2) : token(Tok::Plus, 1);
  case '-':
    if (p[1] == '>')
      return p[2] == '*' && is_cxx ? token(Tok::ArrowStar, 3) : token(Tok::Arrow, 2);
    if (p[1] == '-')
      return token(Tok::MinusMinus, 2);
    return p[1] == '=' ? token(Tok::MinusEqual, 2) : token(Tok::Minus, 1);
  case '*':
    return p[1] == '=' ? token(Tok::StarEqual, 2) : token(Tok::Star, 1);
  case '/':
    return p[1] == '=' ? token(Tok::SlashEqual, 2) : token(Tok::Slash, 1);
  case '%':
    if (p[1] == '=')
      return token(Tok::PercentEqual, 2);
    if (p[1] == '>')
      return token(Tok::RBrace, 2);
    if (p[1] == ':')
      return p[2] == '%' && p[3] == ':' ? token(Tok::HashHash, 4) : token(Tok::Hash, 2);
    return token(Tok::Percent, 1);
  case '&':
    if (p[1] == '&')
      return token(Tok::AmpAmp, 2);
    return p[1] == '=' ? token(Tok::AmpEqual, 2) : token(Tok::Amp, 1);
  case '|':
    if (p[1] == '|')
      return token(Tok::PipePipe, 2);
    return p[1] == '=' ? token(Tok::PipeEqual, 2) : token(Tok::Pipe, 1);
  case '^':
    return p[1] == '=' ? token(Tok::CaretEqual, 2) : token(Tok::Caret, 1);
  case '!':
    return p[1] == '=' ? token(Tok::ExclaimEqual, 2) : token(Tok::Exclaim, 1);
  case '=':
    return p[1] == '=' ? token(Tok::EqualEqual, 2) : token(Tok::Equal, 1);
  case '#':
    return p[1] == '#' ? token(Tok::HashHash, 2) : token(Tok::Hash, 1);
  case '<':
    if (p[1] == '<')
      return p[2] == '=' ? token(Tok::LessLessEqual, 3) : token(Tok::LessLess, 2);
    if (p[1] == '=')
      return p[2] == '>' && s.lang.standard >= LangOptions::CXX20 ? token(Tok::Spaceship, 3) : token(Tok::LessEqual, 2);
    // "<::" is "<" and "::" unless ":" or ">" follows.
    if (p[1] == ':' && !(s.lang.isCXX() && p[2] == ':' && p[3] != ':' && p[3] != '>'))
      return token(Tok::LBracket, 2);
    return p[1] == '%' ? token(Tok::LBrace, 2) : token(Tok::Less, 1);
  case '>':
    if (p[1] == '>')
      return p[2] == '=' ? token(Tok::GreaterGreaterEqual, 3) : token(Tok::GreaterGreater, 2);
    return p[1] == '=' ? token(Tok::GreaterEqual, 2) : token(Tok::Greater, 1);
  default: {
    Tok single = single_tokens[uint8_t(*p)];
    return token(single == Tok::Eof ? Tok::Unknown : single, 1);
  }
  }
}

// A token in which lines are joined: lexes a copy of the line without these places.
void Lexer::lexSpliced(Token &t, const char *start) {
  std::string line;
  const char *p = start;
  for (; p < end && *p != '\n'; ++p)
    if (const char *next = *p == '\\' ? spliceEnd(p) : nullptr)
      p = next - 1;
    else
      line.push_back(*p);
  char *copy = static_cast<char *>(s.arena.allocate(line.size() + 16, 1));
  memcpy(copy, line.data(), line.size());
  memset(copy + line.size(), 0, 16);
  Lexer clean(s, copy, copy + line.size(), 1);
  const uint8_t flags = t.flags;
  clean.is_line_start = false;
  clean.lex(t);
  t.flags |= flags;
  // Find the same places in the original. The token may be after a comment.
  size_t token = t.loc - 1, after = clean.pos - copy;
  p = start;
  for (size_t i = 0;; ++i, ++p) {
    while (*p == '\\' && spliceEnd(p))
      p = spliceEnd(p);
    if (i == token)
      t.loc = loc(p);
    if (i == after)
      break;
  }
  pos = p;
}

void Lexer::lexIdentifierWithUCN(Token &t, const char *start) {
  std::string name;
  const char *p = start;
  for (;;) {
    if (is(*p, Letter | Digit)) {
      name.push_back(*p++);
      continue;
    }
    if (*p == '\\' && spliceEnd(p))
      return lexSpliced(t, start);
    if (*p != '\\' || (p[1] != 'u' && p[1] != 'U'))
      break;
    uint32_t c = 0;
    // \u{c1}, with any number of digits
    const bool is_braced = p[1] == 'u' && p[2] == '{';
    const char *q = p + 2 + is_braced, *last = q + (p[1] == 'u' ? 4 : 8);
    for (; (is_braced ? c <= 0x10ffff : q != last) && isxdigit(uint8_t(*q)); ++q)
      c = c * 16 + (*q <= '9' ? *q - '0' : (*q | 32) - 'a' + 10);
    if (is_braced && *q == '}')
      last = ++q;
    // [lex.charset]: no surrogates, and here none of the basic characters. GNU: $.
    if (q != last || (c < 0xa0 && c != '$') || (c >= 0xd800 && c < 0xe000) || c > 0x10ffff)
      break;
    p = q;
    if (c < 0x80) {
      name.push_back(c);
    } else if (c < 0x800) {
      name.append({char(0xc0 | c >> 6), char(0x80 | (c & 63))});
    } else if (c < 0x10000) {
      name.append({char(0xe0 | c >> 12), char(0x80 | (c >> 6 & 63)), char(0x80 | (c & 63))});
    } else {
      name.append(
          {char(0xf0 | c >> 18), char(0x80 | (c >> 12 & 63)), char(0x80 | (c >> 6 & 63)), char(0x80 | (c & 63))});
    }
  }
  pos = p;
  if (name.empty()) {
    t.kind = Tok::Unknown;
    pos = start + 1;
    return setText(t, start, pos);
  }
  t.kind = Tok::Identifier;
  t.ident = &s.identifiers.get(name);
  t.length = 0;
}

void Lexer::lex(Token &t) {
  const char *p = pos;
  uint8_t flags = is_line_start ? Token::StartOfLine : 0;
  is_line_start = false;
  static_assert(Token::LeadingSpace == 1);
  // Without a branch, as it is as likely as not.
  bool has_space = *p == ' ';
  p += has_space;
  flags |= has_space;
  for (;;) {
    char c = *p;
    if (is(c, Letter)) {
      const char *start = p;
      p = skipIdentifier(p + 1);
      t.flags = flags;
      t.loc = loc(start);
      if (*p == '\\') {
        if (spliceEnd(p))
          return lexSpliced(t, start);
        if (p[1] == 'u' || p[1] == 'U')
          return lexIdentifierWithUCN(t, start);
      }
      size_t size = p - start;
      if ((*p == '"' || *p == '\'') && size <= 3) {
        std::string_view prefix(start, size);
        const bool is_raw = *p == '"' && prefix.back() == 'R' && s.lang.hasRawStrings();
        if (is_raw)
          prefix.remove_suffix(1);
        bool has_utf = s.lang.standard >= LangOptions::C11;
        bool has_utf8_char = s.lang.standard >= LangOptions::CXX17 || s.lang.standard == LangOptions::C23;
        if ((prefix.empty() && is_raw) || prefix == "L" ||
            (has_utf && (prefix == "u" || prefix == "U" || (prefix == "u8" && (*p == '"' || has_utf8_char))))) {
          p = is_raw ? rawString(t, start, p) : string(t, start, p);
          if (!p || (!is_raw && *p == '\\' && spliceEnd(p)))
            return lexSpliced(t, start);
          pos = p;
          return;
        }
      }
      t.kind = Tok::Identifier;
      t.length = std::min<size_t>(size, Token::long_text);
      t.ident = &s.identifiers.getPadded(start, size);
      pos = p;
      return;
    }
    if (is(c, Space)) {
      flags |= Token::LeadingSpace;
      ++p;
      continue;
    }
    const char *start = p;
    if (Tok kind = single_tokens[uint8_t(c)]; kind != Tok::Eof && p[1] != '\\') {
      t = {kind, flags, 1, loc(p), {.text = p}};
      pos = p + 1;
      return;
    }
    switch (c) {
    case '\n':
      if (in_directive) {
        t = {Tok::Eof, 0, 0, loc(p), {}};
        pos = p;
        return;
      }
      flags = Token::StartOfLine;
      ++p;
      // Indentation and empty lines.
      for (;; p += 8) {
        uint64_t word;
        memcpy(&word, p, 8);
        if (word != 0x2020202020202020)
          break;
        flags |= Token::LeadingSpace;
      }
      continue;
    case 0:
      if (p >= end) {
        t = {Tok::Eof, 0, 0, loc(end), {}};
        pos = end;
        return;
      }
      flags |= Token::LeadingSpace;
      ++p;
      continue;
    case '\\':
      if (const char *next = spliceEnd(p)) {
        p = next;
        continue;
      }
      t.flags = flags;
      t.loc = loc(p);
      return lexIdentifierWithUCN(t, p);
    case '/':
      if (const char *next = skipSpace(p); next != p) {
        p = next;
        flags |= Token::LeadingSpace;
        continue;
      }
      break;
    default:
      break;
    }
    t.flags = flags;
    t.loc = loc(start);
    if (is(c, Digit) || (c == '.' && is(p[1], Digit))) {
      p = number(p);
      t.kind = Tok::Number;
      setText(t, start, p);
    } else if (c == '"' || c == '\'') {
      p = string(t, start, p);
      if (!p)
        return lexSpliced(t, start);
    } else {
      p = punctuator(t, p);
      setText(t, start, p);
    }
    if (*p == '\\' && spliceEnd(p) && t.kind != Tok::Unknown)
      return lexSpliced(t, start);
    pos = p;
    return;
  }
}
} // namespace lamvil
