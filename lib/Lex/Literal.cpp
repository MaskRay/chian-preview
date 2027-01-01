//===- Literal.cpp - The values of characters and strings -----------------===//
#include "Lex/Literal.h"

namespace lamvil {
Encoding encodingOf(std::string_view text, bool short_wchar) {
  if (text.starts_with("u8"))
    return Encoding::UTF8;
  switch (text[0]) {
  case 'L':
    return short_wchar ? Encoding::UTF16 : Encoding::Wide;
  case 'u':
    return Encoding::UTF16;
  case 'U':
    return Encoding::UTF32;
  default:
    return Encoding::None;
  }
}

static void appendCodePoint(uint32_t c, TextLiteral &out) {
  auto &u = out.units;
  switch (out.unitSize()) {
  case 4:
    u.push_back(c);
    return;
  case 2:
    out.has_sequence |= c >= 0x10000;
    if (c >= 0x10000)
      u.insert(u.end(), {0xd800 + ((c - 0x10000) >> 10), 0xdc00 + ((c - 0x10000) & 0x3ff)});
    else
      u.push_back(c);
    return;
  default:
    out.has_sequence |= c >= 0x80;
    if (c < 0x80)
      u.push_back(c);
    else if (c < 0x800)
      u.insert(u.end(), {0xc0 | c >> 6, 0x80 | (c & 63)});
    else if (c < 0x10000)
      u.insert(u.end(), {0xe0 | c >> 12, 0x80 | (c >> 6 & 63), 0x80 | (c & 63)});
    else
      u.insert(u.end(), {0xf0 | c >> 18, 0x80 | (c >> 12 & 63), 0x80 | (c >> 6 & 63), 0x80 | (c & 63)});
  }
}

static int digit(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  c |= 32;
  return c >= 'a' && c <= 'f' ? c - 'a' + 10 : 99;
}

// Returns the character after the escape sequence whose backslash is before `p`.
static const char *decodeEscape(const char *p, const char *end, TextLiteral &out) {
  auto number = [&](unsigned base, unsigned max_digits) {
    uint32_t value = 0;
    bool is_braced = p < end && *p == '{';
    p += is_braced;
    const char *begin = p;
    uint64_t wide = 0;
    for (; p < end && unsigned(digit(*p)) < base && (is_braced || p - begin < max_digits); ++p)
      if (wide = wide * base + digit(*p); wide >> 32)
        out.error = "escape sequence out of range";
    value = wide;
    if (p == begin)
      out.error = "escape sequence without digits";
    if (is_braced && (p == end || *p++ != '}'))
      out.error = "expected '}' in an escape sequence";
    return value;
  };
  auto unit = [&](uint32_t value) {
    if (out.unitSize() < 4 && value >> 8 * out.unitSize())
      out.error = "escape sequence out of range";
    out.units.push_back(value);
    return p;
  };
  char c = *p++;
  switch (c) {
  case 'n':
    return unit('\n');
  case 't':
    return unit('\t');
  case 'r':
    return unit('\r');
  case 'a':
    return unit('\a');
  case 'b':
    return unit('\b');
  case 'f':
    return unit('\f');
  case 'v':
    return unit('\v');
  case 'e':
  case 'E':
    return unit(27);
  case 'x': {
    uint32_t value = number(16, ~0u);
    return unit(value);
  }
  case '0':
  case '1':
  case '2':
  case '3':
  case '4':
  case '5':
  case '6':
  case '7': {
    --p;
    uint32_t value = number(8, 3);
    return unit(value);
  }
  case 'o': {
    const bool has_brace = p != end && *p == '{';
    uint32_t value = number(8, ~0u);
    if (!has_brace)
      out.error = "expected '{' after '\\o' escape sequence";
    return unit(value);
  }
  case 'u':
  case 'U': {
    const char *const digits = p;
    const unsigned num_digits = c == 'u' ? 4 : 8;
    uint32_t value = number(16, num_digits);
    if (!out.error && *digits != '{' && p - digits != num_digits)
      out.error = "incomplete universal character name";
    if (value > 0x10ffff || (value >= 0xd800 && value < 0xe000))
      out.error = "invalid universal character";
    appendCodePoint(value, out);
    return p;
  }
  case 'N':
    out.error = "named universal characters are not supported yet";
    return p;
  default:
    // The quotes and the backslash; clang warns about others.
    return unit(uint8_t(c));
  }
}

// Any of the strings next to each other can have the suffix.
static void setSuffix(TextLiteral &out, std::string_view suffix) {
  if (!suffix.empty() && !out.suffix.empty() && suffix != out.suffix)
    out.error = "differing user-defined suffixes in string literal concatenation";
  if (!suffix.empty())
    out.suffix = suffix;
}

void decodeLiteral(std::string_view text, TextLiteral &out) {
  const char *p = text.data(), *end = p + text.size();
  while (*p != '"' && *p != '\'' && *p != 'R')
    ++p;
  if (*p == 'R') {
    const char *open = static_cast<const char *>(memchr(p, '(', end - p));
    size_t delimiter = open - p - 2;
    const char *close = end;
    while (*--close != '"')
      ;
    setSuffix(out, {close + 1, size_t(end - close - 1)});
    p = open + 1;
    end = close - delimiter - 1;
  } else {
    char quote = *p++;
    const char *close = end;
    while (*--close != quote)
      ;
    setSuffix(out, {close + 1, size_t(end - close - 1)});
    end = close;
  }
  if (out.units.empty())
    out.units.reserve(end - p + 1);
  bool is_raw = memchr(text.data(), 'R', std::min<size_t>(3, p - text.data())) && text.find('"') > text.find('R');
  while (p < end) {
    uint8_t c = *p++;
    if (c == '\\' && !is_raw) {
      p = decodeEscape(p, end, out);
    } else if (c < 0x80 || out.unitSize() == 1) {
      // A byte alone is a character of another encoding, as Latin-1.
      out.has_sequence |= c >= 0xc0 && p < end && (*p & 0xc0) == 0x80;
      if (!(is_raw && c == '\r'))
        out.units.push_back(c);
    } else {
      unsigned size = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : 1;
      uint32_t value = c & (0x3f >> size);
      if (c < 0xc0 || size_t(end - p) < size) {
        out.error = "text that is not UTF-8";
        return;
      }
      while (size--)
        value = value << 6 | (*p++ & 63);
      appendCodePoint(value, out);
    }
  }
}

TextLiteral decodeCharacter(std::string_view text, bool short_wchar) {
  TextLiteral literal;
  literal.encoding = encodingOf(text, short_wchar);
  decodeLiteral(text, literal);
  if (literal.error)
    return literal;
  if (literal.units.empty())
    literal.error = "empty character constant";
  else if (literal.has_sequence)
    literal.error = "character too large for enclosing character literal type";
  else if (literal.units.size() > 1 && literal.encoding == Encoding::Wide)
    literal.error = "wide character literals may not contain multiple characters";
  else if (literal.units.size() > 1 && literal.encoding != Encoding::None)
    literal.error = "Unicode character literals may not contain multiple characters";
  return literal;
}

int64_t characterValue(const TextLiteral &literal, bool is_char_unsigned) {
  const auto &u = literal.units;
  if (u.empty())
    return 0;
  if (literal.encoding == Encoding::Wide)
    return int32_t(u.back());
  if (literal.encoding != Encoding::None)
    return u.back();
  if (u.size() == 1)
    return is_char_unsigned ? uint8_t(u[0]) : int8_t(u[0]);
  uint32_t value = 0;
  for (uint32_t c : u)
    value = value << 8 | c;
  return int32_t(value);
}
} // namespace lamvil
