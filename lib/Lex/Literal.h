//===- Literal.h - The values of characters and strings ---------*- C++ -*-===//
#pragma once

#include "Lex/Token.h"
#include <string>

namespace lamvil {
enum class Encoding : uint8_t { None, Wide, UTF8, UTF16, UTF32 };

struct TextLiteral {
  Encoding encoding = Encoding::None;
  // Bytes, or units of 2 or 4 bytes for the wide encodings.
  std::vector<uint32_t> units;
  std::string_view suffix;
  // Whether a character takes more than one unit.
  bool has_sequence = false;
  // Null if the literal is valid.
  const char *error = nullptr;
  unsigned unitSize() const {
    return encoding == Encoding::UTF16 ? 2 : encoding == Encoding::Wide || encoding == Encoding::UTF32 ? 4 : 1;
  }
};

// The encoding that the prefix of `text` says; `short_wchar`: L has the units of u.
Encoding encodingOf(std::string_view text, bool short_wchar);
// Appends the units of a character or string literal in `out.encoding`.
void decodeLiteral(std::string_view text, TextLiteral &out);
// Those of the character constant `text`.
TextLiteral decodeCharacter(std::string_view text, bool short_wchar);
// The value of a character constant as an int, or as its type for the wide ones.
int64_t characterValue(const TextLiteral &literal, bool is_char_unsigned);
} // namespace lamvil
