//===- PrintTokens.cpp - The output of -E ---------------------------------===//
#include "Lex/Preprocessor.h"

namespace lamvil {
// Also of a bracket.
static std::string_view spellingOf(const Token &t) {
  return t.kind >= Tok::LParen && t.kind <= Tok::RBrace ? spelling(t.kind) : textOf(t);
}

// Whether a lexer could read `a` and `b` as something else without a space.
static bool mayPaste(const Token &a, const Token &b) {
  std::string_view x = spellingOf(a), y = spellingOf(b);
  if (x.empty() || y.empty())
    return false;
  if (isIdentifierBody(x.back()))
    return isIdentifierBody(y[0]) || y[0] == '"' || y[0] == '\'' ||
           (a.is(Tok::Number) && (y[0] == '.' || y[0] == '+' || y[0] == '-'));
  if (a.is(Tok::String) || a.is(Tok::Char))
    return isIdentifierBody(y[0]);
  if (a.is(Tok::Number))
    return y[0] == '.' || isIdentifierBody(y[0]);
  if ((b.is(Tok::Number) || b.is(Tok::Char) || b.is(Tok::String) || b.is(Tok::Unknown)))
    return x.back() == '.' || b.is(Tok::Unknown);
  if (isIdentifierBody(y[0]))
    return x == "\\";
  constexpr std::string_view alone = "()[]{};,~?";
  return alone.find(x.back()) == alone.npos && alone.find(y[0]) == alone.npos;
}

std::string printTokens(const SourceManager &sources, const OwnedVec<Token> &tokens, bool is_plain) {
  // Tokens that stand together in the source are read back as they are: "---" is "--" and "-" again. Those of a macro
  // have the place of its use, where the source does not spell them.
  auto touches_in_source = [&](const Token &a, const Token &b) {
    const std::string_view left = spellingOf(a), right = spellingOf(b);
    if (a.loc + left.size() != b.loc)
      return false;
    const std::string_view text = sources.textFrom(a.loc);
    return text.starts_with(left) && text.substr(left.size()).starts_with(right);
  };
  std::string out;
  out.reserve(tokens.size() * 5);
  std::string_view file;
  // The line that is written, and the places that it stands for.
  uint32_t line = 0;
  SourceLoc line_begin = 1, line_end = 0;
  bool is_system = false, is_line_start = true;
  auto newline = [&] {
    if (!is_line_start)
      out += '\n', ++line;
    is_line_start = true;
  };
  auto go_to = [&](SourceLoc loc) {
    if (loc >= line_begin && loc < line_end)
      return;
    PresumedLoc p = sources.presumedAsWritten(loc);
    const bool is_in_system = sources.fileOf(loc).is_system;
    line_begin = loc - (p.column - 1);
    line_end = line_begin + sources.lineText(loc).size() + 1;
    if (p.file == file && p.line == line && is_in_system == is_system)
      return;
    newline();
    if (p.file == file && is_in_system == is_system && p.line >= line && p.line - line <= 8) {
      out.append(p.line - line, '\n');
    } else if (!is_plain) {
      out += "# " + std::to_string(p.line) + " \"";
      for (char ch : p.file) {
        if (ch == '"' || ch == '\\')
          out += '\\';
        out += ch;
      }
      out += is_in_system ? "\" 3\n" : "\"\n";
    }
    file = p.file, line = p.line, is_system = is_in_system;
  };
  auto write = [&](const Token &t) {
    std::string_view s = spellingOf(t);
    out += s;
    if (t.is(Tok::String))
      line += std::count(s.begin(), s.end(), '\n');
  };
  // As compilers take the name of the program from the first line.
  if (!is_plain)
    go_to(1);
  const Token *previous = nullptr;
  bool is_in_pragma = false;
  for (const Token &t : tokens) {
    if (t.is(Tok::Eof))
      break;
    if (!is_in_pragma)
      go_to(t.loc);
    if (t.is(Tok::PragmaBegin)) {
      newline();
      out += "#pragma";
      is_in_pragma = true, previous = nullptr;
      continue;
    }
    if (t.is(Tok::PragmaEnd)) {
      out += '\n', ++line;
      is_in_pragma = false, previous = nullptr;
      continue;
    }
    if (is_in_pragma) {
      if (!previous || t.has(Token::LeadingSpace) || mayPaste(*previous, t))
        out += ' ';
      write(t);
      previous = &t;
      continue;
    }
    if (is_line_start) {
      // Not a directive.
      if (t.is(Tok::Hash))
        out += ' ';
    } else if (t.flags & (Token::LeadingSpace | Token::StartOfLine) ||
               (previous && !touches_in_source(*previous, t) && mayPaste(*previous, t))) {
      out += ' ';
    }
    write(t);
    is_line_start = false;
    previous = &t;
  }
  newline();
  return out;
}

std::string Preprocessor::printMacros() {
  OwnedVec<const Identifier *> names;
  identifiers.forEach([&](const Identifier &id) {
    if (id.macro && id.macro->builtin == BuiltinMacro::None)
      names.push(&id);
  });
  std::ranges::sort(names, {}, &Identifier::name);
  std::string out;
  for (const Identifier *name : names) {
    const Macro &m = *name->macro;
    out += "#define ";
    out += name->name;
    Lexer l(state, m.text, m.text_end, 0);
    l.in_directive = true;
    l.is_line_start = false;
    Token t;
    if (m.is_function)
      do {
        l.lex(t);
        out += spellingOf(t);
      } while (!t.is(Tok::RParen) && !t.is(Tok::Eof));
    out += ' ';
    bool is_first = true;
    for (l.lex(t); !t.is(Tok::Eof); l.lex(t)) {
      if (t.has(Token::LeadingSpace) && !is_first)
        out += ' ';
      out += spellingOf(t);
      is_first = false;
    }
    out += '\n';
  }
  return out;
}
} // namespace lamvil
