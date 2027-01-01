//===- Lexer.h - The tokens of a text ---------------------------*- C++ -*-===//
#pragma once

#include "Lex/SourceManager.h"

namespace lamvil {
// What the texts of a translation unit share.
struct LexerState {
  LangOptions lang;
  Arena &arena;
  IdentifierTable &identifiers;
  // A comment without an end, or null.
  const char *open_comment = nullptr;
};

// Reads the preprocessing tokens of a text without looking at their meaning.
class Lexer {
  LexerState &s;
  const char *begin = nullptr, *end = nullptr;
  SourceLoc base = 0;

  void lexSpliced(Token &t, const char *start);
  void lexIdentifierWithUCN(Token &t, const char *start);
  const char *string(Token &t, const char *start, const char *quote);
  bool startsRawString(const char *quote) const;
  const char *afterRawString(const char *quote) const;
  const char *afterQuoted(const char *quote) const;
  const char *rawString(Token &t, const char *start, const char *quote);
  const char *number(const char *p) const;
  const char *punctuator(Token &t, const char *p) const;
  void setText(Token &t, const char *start, const char *after);

public:
  const char *pos = nullptr;
  // The next token is the first of its line.
  bool is_line_start = true;
  // The end of the line is an Eof.
  bool in_directive = false;

  Lexer(LexerState &s, const SourceText &file, SourceLoc base)
      : s(s), begin(file.begin), end(file.end), base(base), pos(file.begin) {}
  // Of a part of a text that ends with a 0 or a line.
  Lexer(LexerState &s, const char *text, const char *end, SourceLoc base)
      : s(s), begin(text), end(end), base(base), pos(text) {}

  void lex(Token &t);
  // Whether the next token is an opening parenthesis, in this line or a later one.
  bool isBeforeLParen() const;
  SourceLoc loc(const char *p) const { return base ? base + (p - begin) : 0; }
  bool contains(const char *p) const { return p >= begin && p < end; }
  bool atEnd() const { return pos >= end; }
  const char *endOfText() const { return end; }
  // The end of the line that has `p`, after joining lines at backslashes and in comments.
  const char *endOfLine(const char *p) const;
  // Skips spaces and comments, but no end of a line.
  const char *skipSpace(const char *p) const;
};

// The spelling of a token that is not a pragma or a bracket in the output.
std::string_view textOf(const Token &t);
// If a line is joined at the backslash `p`: the start of the next line, else null.
const char *spliceEnd(const char *p);
bool isIdentifierBody(char c);
// Whether it is the suffix of a _BitInt: wb, or __wb in C++, with at most one u before, in or behind it.
bool isBitIntSuffix(std::string_view suffix, bool is_cxx);
} // namespace lamvil
