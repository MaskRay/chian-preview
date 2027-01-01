//===- Outline.cpp - What the declarations in braces are called -----------===//
#include "Front/Outline.h"
#include "Lex/Lexer.h"
#include <algorithm>

namespace lamvil::hir {
uint8_t Outliner::emissionAttributes(const Token *begin, const Token *end) const {
  static constexpr std::pair<std::string_view, uint8_t> names[] = {{"alias", Defines},
                                                                   {"constructor", Defines},
                                                                   {"destructor", Defines},
                                                                   {"gnu_inline", GnuInline},
                                                                   {"ifunc", Defines},
                                                                   {"retain", Defines},
                                                                   {"used", Defines | ChangesEmission},
                                                                   {"visibility", ChangesEmission},
                                                                   {"weak", ChangesEmission},
                                                                   {"weakref", Defines}};
  uint8_t found = 0;
  for (const Token *p = begin; p < end; ++p)
    if (p->is(Tok::LBrace)) {
      p = afterBracket(p) - 1;
    } else if (p->is(Tok::Attribute) || (p->is(Tok::LBracket) && p[1].is(Tok::LBracket))) {
      const Token *const close = afterBracket(p->is(Tok::Attribute) ? p + 1 : p) - 1;
      for (; p < close; ++p)
        if (p->is(Tok::Identifier)) {
          std::string_view name = p->ident->name;
          if (name.starts_with("__") && name.ends_with("__") && name.size() > 4)
            name = name.substr(2, name.size() - 4);
          for (const auto &[known, kind] : names)
            if (name == known)
              found |= kind;
        }
    }
  return found;
}

bool Outliner::mayWait(const OutlineEntry &e, uint8_t *attributes) const {
  if (!e.name || !e.end || e.is_friend)
    return false;
  // "template <>" declares no template.
  const bool is_specialization = tokens[e.token].is(Tok::Template) && tokens[e.token + 2].is(Tok::Greater);
  const bool is_template = e.is_template && !is_specialization;
  switch (e.shape) {
  case OutlineEntry::Function: {
    if (e.has_body && !is_template && !e.is_inline && !e.is_constexpr && !e.is_static)
      return false;
    const uint8_t found = emissionAttributes(e);
    if (attributes)
      *attributes = found;
    return !(found & Defines);
  }
  case OutlineEntry::Variable:
    // Others may have to be initialized.
    return is_template || (e.is_constexpr && (!is_specialization || e.is_inline)) || (e.is_extern && !e.has_body);
  case OutlineEntry::Class:
    return e.is_template || !hasRoot(e);
  case OutlineEntry::Instantiation:
    // It waits under its first name, and nothing looks up a qualifier to reach what is behind that.
    for (const Token *p = &tokens[e.token], *end = &tokens[e.end]; p != end; ++p)
      if (p->is(Tok::Identifier) && p->ident == e.name)
        return tokens[e.token].is(Tok::Extern) && !p[1].is(Tok::ColonColon);
    return false;
  case OutlineEntry::Typedef:
  case OutlineEntry::Alias:
  case OutlineEntry::UsingName:
  case OutlineEntry::Enum:
  case OutlineEntry::Guide:
    return true;
  case OutlineEntry::MemberDefinition:
    // "template <> int A<char>::n;" only declares. An "inline" function of a class that is no template can be its key
    // function, which this file then has to emit.
    return is_template || (e.is_inline && !e.params && !(emissionAttributes(e) & Defines)) ||
           (is_specialization && !e.has_body);
  case OutlineEntry::Other:
    return e.is_template;
  default:
    return false;
  }
}

void Outline::addName(const Identifier *name) {
  if (2 * (num_names + 1) > table.size()) {
    const OwnedVec<uint32_t> old = std::move(table), old_last = std::move(last);
    table.assign(old.empty() ? 16 : 2 * old.size(), 0);
    last.assign(table.size(), 0);
    for (size_t k = 0; k != old.size(); ++k)
      if (old[k]) {
        uint32_t i = slotOf(links[old[k] - 1].name);
        while (table[i])
          i = (i + 1) & (table.size() - 1);
        table[i] = old[k], last[i] = old_last[k];
      }
  }
  links.push({name, uint32_t(entries.size() - 1), 0});
  const uint32_t number = links.size();
  uint32_t i = slotOf(name);
  while (table[i] && links[table[i] - 1].name != name)
    i = (i + 1) & (table.size() - 1);
  if (table[i])
    links[last[i] - 1].next = number;
  else
    table[i] = number, ++num_names;
  last[i] = number;
}

//===----------------------------------------------------------------------===//
// Parts of declarations. A null result: it is not known where they end.
//===----------------------------------------------------------------------===//

// The arguments or parameters of a template.
const Token *Outliner::afterAngles(const Token *open) const {
  int level = 0;
  for (const Token *p = open;; ++p)
    switch (p->kind) {
    case Tok::Less:
      if (p == open || p[-1].is(Tok::Identifier) || p[-1].is(Tok::Template))
        ++level;
      break;
    case Tok::Greater:
      if (!--level)
        return p + 1;
      break;
    case Tok::GreaterGreater:
      level -= 2;
      if (level <= 0)
        return level ? nullptr : p + 1;
      break;
    case Tok::Operator:
      // Behind the name of the operator, which can be < or >, a list of arguments can begin.
      p += p[1].is(Tok::LParen) || p[1].is(Tok::LBracket) ? 2 : 1;
      if (p[1].is(Tok::Less))
        ++p, ++level;
      break;
    case Tok::LParen:
    case Tok::LBracket:
    case Tok::LBrace:
      p = afterBracket(p) - 1;
      break;
    case Tok::RParen:
    case Tok::RBracket:
    case Tok::RBrace:
    case Tok::Semi:
    case Tok::Eof:
      return nullptr;
    default:
      break;
    }
}

const Token *Outliner::afterAttributes(const Token *p) const {
  for (;;)
    if ((p->is(Tok::Attribute) || p->is(Tok::Alignas)) && p[1].is(Tok::LParen))
      p = afterBracket(p + 1);
    else if (p->is(Tok::LBracket) && p[1].is(Tok::LBracket))
      p = afterBracket(p);
    else
      return p;
}

// `p`: behind "requires" of a declaration.
const Token *Outliner::afterRequires(const Token *p) const {
  for (;; ++p) {
    if (p->is(Tok::LParen)) {
      p = afterBracket(p);
    } else if (p->is(Tok::Requires)) {
      p = p[1].is(Tok::LParen) ? afterBracket(p + 1) : p + 1;
      if (!p->is(Tok::LBrace))
        return nullptr;
      p = afterBracket(p);
    } else if (p->is(Tok::True) || p->is(Tok::False)) {
      ++p;
    } else {
      p = afterTypeName(p);
      if (!p || p->is(Tok::LParen) || p->is(Tok::LBrace))
        return nullptr;
    }
    if (!p->is(Tok::AmpAmp) && !p->is(Tok::PipePipe))
      return p;
  }
}

// a::b<c>::d
const Token *Outliner::afterTypeName(const Token *p) const {
  if (p->is(Tok::ColonColon))
    ++p;
  for (;; ++p) {
    if (p->is(Tok::Template))
      ++p;
    if (!p->is(Tok::Identifier))
      return nullptr;
    ++p;
    if (p->is(Tok::Less) && !(p = afterAngles(p)))
      return nullptr;
    if (!p->is(Tok::ColonColon) || p[1].is(Tok::Star))
      return p;
  }
}

const Token *Outliner::afterFunctionBody(const Token *p) const {
  const bool is_try = p->is(Tok::Try);
  p += is_try;
  if (p->is(Tok::Colon))
    do {
      while (!p->is(Tok::LParen) && !p->is(Tok::LBrace) && !p->is(Tok::Eof))
        ++p;
      if (p->is(Tok::Eof))
        return nullptr;
      p = afterBracket(p);
      p += p->is(Tok::Ellipsis);
    } while (!p->is(Tok::LBrace));
  if (!p->is(Tok::LBrace))
    return nullptr;
  p = afterBracket(p);
  while (is_try && p->is(Tok::Catch))
    p = afterBracket(afterBracket(p + 1));
  return p;
}

// The name behind "operator". Those of conversions and literals are not read.
const Token *Outliner::readOperator(const Token *p, OutlineEntry &e) const {
  std::string name = "operator";
  if (p->is(Tok::New) || p->is(Tok::Delete)) {
    name += p->is(Tok::New) ? " new" : " delete";
    ++p;
    if (p->is(Tok::LBracket))
      name += "[]", p += 2;
  } else if (p->is(Tok::LParen) || p->is(Tok::LBracket)) {
    name += p->is(Tok::LParen) ? "()" : "[]";
    p += 2;
  } else if (p->is(Tok::String)) {
    const std::string_view text = textOf(*p);
    std::string suffix(text.substr(text.rfind('"') + 1));
    ++p;
    if (suffix.empty() && !p->is(Tok::Identifier))
      return nullptr;
    if (suffix.empty())
      suffix = p->ident->name, ++p;
    name += "\"\"" + suffix;
  } else if (isPunctuator(p->kind) && !p->is(Tok::RParen) && !p->is(Tok::ColonColon) && !p->is(Tok::Semi)) {
    name += spelling(p->kind);
    ++p;
  } else {
    return nullptr;
  }
  e.name = &identifiers.get(name);
  return p;
}

// From the parameters on.
const Token *Outliner::readFunction(const Token *p, OutlineEntry &e) const {
  e.shape = OutlineEntry::Function;
  e.params = uint32_t(p - tokens.begin());
  p = afterBracket(p);
  while (p)
    switch (p->kind) {
    case Tok::Semi:
      return p + 1;
    case Tok::LBrace:
    case Tok::Colon:
    case Tok::Try:
      e.has_body = true;
      return afterFunctionBody(p);
    case Tok::LParen:
    case Tok::LBracket:
      p = afterBracket(p);
      break;
    case Tok::Requires:
      p = afterRequires(p + 1);
      break;
    case Tok::Equal:
      e.is_defaulted |= p[1].is(Tok::Default);
      e.is_deleted |= p[1].is(Tok::Delete);
      e.is_virtual |= p[1].is(Tok::Number);
      ++p;
      break;
    case Tok::Identifier:
      e.is_virtual |= p->ident->name == "override" || p->ident->name == "final";
      ++p;
      if (p->is(Tok::Less))
        p = afterAngles(p);
      break;
    case Tok::Comma:
    case Tok::Eof:
    case Tok::RBrace:
    case Tok::RParen:
      return nullptr;
    default:
      ++p;
    }
  return nullptr;
}

// From behind the name on, to the only ";".
const Token *Outliner::readVariable(const Token *p, OutlineEntry &e) const {
  e.shape = OutlineEntry::Variable;
  for (;;)
    switch (p->kind) {
    case Tok::Semi:
      return p + 1;
    case Tok::Equal:
      e.has_body = true;
      ++p;
      break;
    case Tok::LBrace:
      e.has_body = true;
      [[fallthrough]];
    case Tok::LParen:
    case Tok::LBracket:
      p = afterBracket(p);
      break;
    case Tok::Less:
      if (const Token *after = p[-1].is(Tok::Identifier) ? afterAngles(p) : nullptr) {
        p = after;
        break;
      }
      ++p;
      break;
    case Tok::Comma:
    case Tok::Eof:
    case Tok::RBrace:
    case Tok::RParen:
      return nullptr;
    default:
      ++p;
    }
}

// "class" and the like, without anything in front of it.
const Token *Outliner::readClass(const Token *p, OutlineEntry &e) const {
  p = afterAttributes(p + 1);
  if (!p->is(Tok::Identifier))
    return nullptr;
  e.name = p->ident;
  while (p[1].is(Tok::ColonColon) && p[2].is(Tok::Identifier))
    p += 2;
  ++p;
  // A partial or explicit specialization.
  if (p->is(Tok::Less) && !(p = afterAngles(p)))
    return nullptr;
  if (p->is(Tok::Identifier) && p->ident->name == "final")
    ++p;
  if (p->is(Tok::Colon))
    while (!p->is(Tok::LBrace)) {
      if (p->is(Tok::Semi) || p->is(Tok::Eof) || p->is(Tok::RBrace))
        return nullptr;
      p = p->is(Tok::LParen) ? afterBracket(p) : p->is(Tok::Less) ? afterAngles(p) : p + 1;
      if (!p)
        return nullptr;
    }
  if (p->is(Tok::LBrace))
    p = afterAttributes(afterBracket(p));
  e.shape = OutlineEntry::Class;
  return p->is(Tok::Semi) ? p + 1 : nullptr;
}

// Behind the class or namespace of a member that is defined outside of it, from "::" on.
const Token *Outliner::readMember(const Token *p, OutlineEntry &e) const {
  while (p->is(Tok::ColonColon)) {
    ++p;
    if (p->is(Tok::Template))
      ++p;
    if (p->is(Tok::Tilde)) {
      ++p;
    } else if (p->is(Tok::Operator)) {
      OutlineEntry ignored;
      const Token *after = readOperator(p + 1, ignored);
      // The type of a conversion.
      for (++p; !after && !p->is(Tok::LParen); ++p)
        if (p->is(Tok::Semi) || p->is(Tok::Eof) || p->is(Tok::LBrace) || p->is(Tok::Equal))
          return nullptr;
      p = after ? after : p;
      break;
    }
    if (!p->is(Tok::Identifier))
      return nullptr;
    ++p;
    if (p->is(Tok::Less) && !(p = afterAngles(p)))
      return nullptr;
  }
  p = afterAttributes(p);
  p = p->is(Tok::LParen) ? readFunction(p, e) : readVariable(p, e);
  e.shape = OutlineEntry::MemberDefinition;
  return p;
}

// A(int) -> A<int>;
const Token *Outliner::readGuide(const Token *p, OutlineEntry &e) const {
  if (p->is(Tok::Explicit))
    p = p[1].is(Tok::LParen) ? afterBracket(p + 1) : p + 1;
  if (!p->is(Tok::Identifier) || !p[1].is(Tok::LParen) || !afterBracket(p + 1)->is(Tok::Arrow))
    return nullptr;
  // Only deduction looks for them.
  e.name = &identifiers.get("{guide} " + std::string(p->ident->name));
  p = readVariable(p + 1, e);
  e.shape = OutlineEntry::Guide;
  return p;
}

// Without declarators.
const Token *Outliner::readEnum(const Token *p, OutlineEntry &e) const {
  ++p;
  if (p->is(Tok::Class) || p->is(Tok::Struct))
    ++p;
  p = afterAttributes(p);
  if (p->is(Tok::Identifier))
    e.name = p->ident, ++p;
  if (p->is(Tok::ColonColon))
    return nullptr;
  if (p->is(Tok::Colon))
    while (!p->is(Tok::LBrace) && !p->is(Tok::Semi)) {
      if (p->is(Tok::Eof))
        return nullptr;
      p = p->is(Tok::LParen) ? afterBracket(p) : p + 1;
    }
  if (p->is(Tok::LBrace))
    p = afterAttributes(afterBracket(p));
  e.shape = OutlineEntry::Enum;
  return p->is(Tok::Semi) ? p + 1 : nullptr;
}

// typedef int a; but nothing with parentheses or several names.
const Token *Outliner::readTypedef(const Token *p, OutlineEntry &e) const {
  e.shape = OutlineEntry::Typedef;
  for (;;)
    switch (p->kind) {
    case Tok::Semi:
      if (!e.name && p[-1].is(Tok::Identifier) && !p[-2].is(Tok::ColonColon) && !p[-2].is(Tok::Typedef))
        e.name = p[-1].ident;
      return e.name ? p + 1 : nullptr;
    case Tok::Less:
      p = afterAngles(p);
      if (!p)
        return nullptr;
      break;
    case Tok::Attribute:
      // typedef int a __attribute__(...);
      if (const Token *after = afterAttributes(p); after->is(Tok::Semi)) {
        if (!p[-1].is(Tok::Identifier) || p[-2].is(Tok::ColonColon) || p[-2].is(Tok::Typedef))
          return nullptr;
        e.name = p[-1].ident;
        return after + 1;
      } else {
        p = after == p ? p + 1 : after;
      }
      break;
    case Tok::Alignas:
    case Tok::Decltype:
      p = p[1].is(Tok::LParen) ? afterBracket(p + 1) : p + 1;
      break;
    case Tok::LBrace:
      // Of a class or enumeration in front of the name.
      p = afterBracket(p);
      break;
    case Tok::LParen:
      // The operand of a trait.
      if (!p[-1].is(Tok::Identifier) || !p[-1].ident->name.starts_with("__"))
        return nullptr;
      p = afterBracket(p);
      break;
    case Tok::LBracket:
    case Tok::Comma:
    case Tok::Eof:
    case Tok::RBrace:
    case Tok::RParen:
      return nullptr;
    default:
      ++p;
    }
}

// Specifiers and one declarator.
const Token *Outliner::readDeclaration(const Token *p, const Identifier *own, OutlineEntry &e) const {
  bool has_type = false;
  for (;;) {
    p = afterAttributes(p);
    switch (p->kind) {
    case Tok::Virtual:
      e.is_virtual = true;
      ++p;
      break;
    case Tok::Friend:
      e.is_friend = true;
      ++p;
      break;
    case Tok::Static:
      e.is_static = true;
      ++p;
      break;
    case Tok::Extern:
      if (p[1].is(Tok::String) || p[1].is(Tok::Template))
        return nullptr;
      e.is_extern = true;
      ++p;
      break;
    case Tok::Inline:
      e.is_inline = true;
      ++p;
      break;
    case Tok::Constexpr:
    case Tok::Consteval:
      e.is_constexpr = true;
      ++p;
      break;
    case Tok::Constinit:
    case Tok::Const:
    case Tok::Volatile:
    case Tok::Typename:
      ++p;
      break;
    case Tok::Struct:
    case Tok::Class:
    case Tok::Union:
      if (has_type)
        return nullptr;
      ++p;
      break;
    case Tok::Explicit:
      e.is_explicit = !p[1].is(Tok::LParen);
      p = p[1].is(Tok::LParen) ? afterBracket(p + 1) : p + 1;
      break;
    case Tok::Star:
    case Tok::Amp:
    case Tok::AmpAmp:
      if (!has_type)
        return nullptr;
      ++p;
      break;
    case Tok::Decltype:
      if (!p[1].is(Tok::LParen))
        return nullptr;
      p = afterBracket(p + 1);
      has_type = true;
      if (p->is(Tok::ColonColon) && !(p = afterTypeName(p)))
        return nullptr;
      break;
    case Tok::Auto:
    case Tok::Void:
    case Tok::BoolCXX:
    case Tok::CharType:
    case Tok::WChar:
    case Tok::Char8:
    case Tok::Char16:
    case Tok::Char32:
    case Tok::Short:
    case Tok::Int:
    case Tok::Long:
    case Tok::Signed:
    case Tok::Unsigned:
    case Tok::Float:
    case Tok::Double:
    case Tok::Int128:
      has_type = true;
      ++p;
      break;
    case Tok::Operator:
      if (!has_type || !(p = readOperator(p + 1, e)) || !p->is(Tok::LParen))
        return e.name = nullptr, nullptr;
      return readFunction(p, e);
    case Tok::ColonColon:
    case Tok::Identifier:
      if (!has_type) {
        if (own && p->is(Tok::Identifier) && p->ident == own && p[1].is(Tok::LParen)) {
          e.name = &identifiers.get("{ctor}");
          e.is_constructor = true;
          return readFunction(p + 1, e);
        }
        // A constructor, destructor or conversion of a template.
        for (const Token *q = p; q->is(Tok::Identifier);) {
          const Token *const behind = q[1].is(Tok::Less) ? afterAngles(q + 1) : q + 1;
          if (!behind || !behind->is(Tok::ColonColon))
            break;
          if (behind[1].is(Tok::Tilde) || behind[1].is(Tok::Operator) ||
              (behind[1].is(Tok::Identifier) && behind[1].ident == q->ident && behind[2].is(Tok::LParen))) {
            e.name = p->ident;
            return readMember(behind, e);
          }
          q = behind + 1;
        }
        p = afterTypeName(p);
        // "struct A<T>::B final {" and "struct C final {} c;" define classes: "final" is no variable that could wait.
        if (p && p->is(Tok::Identifier) && p->ident->name == "final" && (p[1].is(Tok::LBrace) || p[1].is(Tok::Colon)))
          return nullptr;
        if (!p || !(p->is(Tok::Identifier) || p->is(Tok::Star) || p->is(Tok::Amp) || p->is(Tok::AmpAmp) ||
                    p->is(Tok::Const) || p->is(Tok::Volatile) || p->is(Tok::Operator) || p->is(Tok::Auto) ||
                    p->is(Tok::Attribute) || p->is(Tok::LBracket) || p->is(Tok::Constexpr) || p->is(Tok::Inline) ||
                    p->is(Tok::Static)))
          return nullptr;
        has_type = true;
        break;
      }
      if (p->is(Tok::ColonColon))
        return nullptr;
      e.name = p->ident;
      if (const Token *q = p[1].is(Tok::Less) ? afterAngles(p + 1) : p + 1; q && q->is(Tok::ColonColon))
        return readMember(q, e);
      // template <> int f<int>();
      ++p;
      if (p->is(Tok::Less) && e.is_template && !(p = afterAngles(p)))
        return nullptr;
      p = afterAttributes(p);
      if (p->is(Tok::LParen))
        return readFunction(p, e);
      if (p->is(Tok::Semi) || p->is(Tok::Equal) || p->is(Tok::LBrace) || p->is(Tok::LBracket))
        return readVariable(p, e);
      e.name = nullptr;
      return nullptr;
    default:
      return nullptr;
    }
  }
}

OutlineEntry Outliner::read(const Token *p, const Identifier *own) const {
  OutlineEntry e;
  e.token = uint32_t(p - tokens.begin());
  const Token *end = nullptr;
  if (p->is(Tok::Public) || p->is(Tok::Protected) || p->is(Tok::Private)) {
    e.shape = OutlineEntry::AccessSpecifier;
    e.end = e.token + 2;
    return e;
  }
  if (p->is(Tok::Semi) || p->is(Tok::Extension)) {
    e.shape = OutlineEntry::Other;
    e.end = e.token + 1;
    return e;
  }
  const bool is_instantiation = p->is(Tok::Extern) && p[1].is(Tok::Template);
  if (is_instantiation)
    e.is_template = true, p += 2;
  while (p && p->is(Tok::Template) && p[1].is(Tok::Less)) {
    e.is_template = true;
    p = afterAngles(p + 1);
    if (p && p->is(Tok::Requires))
      p = afterRequires(p + 1);
  }
  if (!p)
    return e;
  switch (p->kind) {
  case Tok::Struct:
  case Tok::Class:
  case Tok::Union:
    end = readClass(p, e);
    if (!end) {
      e.name = nullptr;
      end = readDeclaration(p, own, e);
    }
    break;
  case Tok::Typedef:
    end = readTypedef(p, e);
    break;
  case Tok::Enum:
    end = readEnum(p, e);
    break;
  case Tok::Concept:
    if (p[1].is(Tok::Identifier) && p[2].is(Tok::Equal))
      e.name = p[1].ident, end = readVariable(p + 2, e);
    e.shape = OutlineEntry::Other;
    break;
  case Tok::Using:
    if (p[1].is(Tok::Namespace) || p[1].is(Tok::Enum))
      break;
    if (const Token *q = p[1].is(Tok::Identifier) ? afterAttributes(p + 2) : nullptr; q && q->is(Tok::Equal)) {
      e.name = p[1].ident;
      end = readVariable(q, e);
      e.shape = OutlineEntry::Alias;
    } else {
      // A name twice is that of constructors.
      const Token *const first = p;
      p = afterTypeName(p[1].is(Tok::Typename) ? p + 2 : p + 1);
      if (p && p->is(Tok::Semi) && p[-1].is(Tok::Identifier) &&
          std::none_of(first, p - 1, [&](const Token &o) { return o.is(Tok::Identifier) && o.ident == p[-1].ident; }))
        e.name = p[-1].ident, e.shape = OutlineEntry::UsingName, end = p + 1;
    }
    break;
  default:
    end = readGuide(p, e);
    if (!end)
      end = readDeclaration(p, own, e);
  }
  if (is_instantiation)
    e.shape = OutlineEntry::Instantiation;
  if (end)
    e.end = uint32_t(end - tokens.begin());
  else
    e.shape = OutlineEntry::Unknown, e.name = nullptr;
  return e;
}

void Outliner::findNames(const OutlineEntry &e, std::vector<Identifier *> &names, std::vector<Identifier *> &mentioned,
                         std::vector<Identifier *> *templates) const {
  // Enumerators are names of the namespace if the enumeration is directly in it.
  const Token *p = &tokens[e.token], *const end = &tokens[e.end];
  // The type of a typedef or alias can define a class or enumeration: "using T = enum E {a};".
  if ((e.shape == OutlineEntry::Typedef || e.shape == OutlineEntry::Alias) && !e.is_template) {
    const Token *key = p;
    while (key != end && !key->is(Tok::Struct) && !key->is(Tok::Union) && !key->is(Tok::Class) && !key->is(Tok::Enum) &&
           !key->is(Tok::LBrace))
      key = key->is(Tok::LParen) ? afterBracket(key) : key + 1;
    if (key != end && !key->is(Tok::LBrace)) {
      const bool is_scoped = key->is(Tok::Enum) && (key[1].is(Tok::Class) || key[1].is(Tok::Struct));
      const Token *q = afterAttributes(key + (is_scoped ? 2 : 1));
      if (q->is(Tok::Identifier)) {
        if (q[1].is(Tok::LBrace) || q[1].is(Tok::Colon) || (q[1].is(Tok::Identifier) && q[1].ident->name == "final"))
          names.push_back(q->ident);
        else if (q[1].is(Tok::Semi)) // "using T = class C;" declares C.
          mentioned.push_back(q->ident);
      }
      p = key;
    }
  }
  if (p->is(Tok::Enum) && !p[1].is(Tok::Class) && !p[1].is(Tok::Struct)) {
    while (p != end && !p->is(Tok::LBrace))
      p = p->is(Tok::LParen) ? afterBracket(p) : p + 1;
    if (p == end)
      return;
    for (const Token *close = afterBracket(p) - 1; p < close;) {
      ++p;
      if (p->is(Tok::Identifier))
        names.push_back(p->ident);
      while (p < close && !p->is(Tok::Comma))
        p = p->is(Tok::LParen) || p->is(Tok::LBrace) ? afterBracket(p) : p + 1;
    }
    return;
  }
  for (; p < end; ++p) {
    // The parameters of a template are no names of the namespace.
    if (p->is(Tok::Template) && p[1].is(Tok::Less)) {
      if (templates && e.shape == OutlineEntry::Class && p != &tokens[e.token])
        if (const OutlineEntry member = read(p, nullptr); member.name)
          templates->push_back(member.name);
      const Token *after = afterAngles(p + 1);
      p = after ? after - 1 : p;
      continue;
    }
    // The class may define a function that was declared before. Operators are found by the types of their arguments.
    if (p->is(Tok::Friend) && e.shape == OutlineEntry::Class) {
      OutlineEntry f;
      if (readDeclaration(p, nullptr, f) && f.has_body && !f.name->name.starts_with("operator"))
        names.push_back(f.name);
    }
    if ((p->is(Tok::Struct) || p->is(Tok::Class) || p->is(Tok::Union)) && p[1].is(Tok::Identifier) &&
        !p[2].is(Tok::LBrace) && !p[2].is(Tok::Colon) && !p[2].is(Tok::Semi) && !p[2].is(Tok::Less) &&
        !p[2].is(Tok::ColonColon))
      mentioned.push_back(p[1].ident);
  }
}

void Outliner::findNamesInC(const OutlineEntry &e, std::vector<Identifier *> &names, std::vector<Identifier *> &tags,
                            std::vector<Identifier *> &mentioned) const {
  for (const Token *p = &tokens[e.token], *const end = &tokens[e.end]; p < end; ++p) {
    if (!p->is(Tok::Struct) && !p->is(Tok::Union) && !p->is(Tok::Enum))
      continue;
    const bool is_enum = p->is(Tok::Enum);
    const Token *q = afterAttributes(p + 1);
    if (q->is(Tok::Identifier)) {
      (q[1].is(Tok::LBrace) || (is_enum && q[1].is(Tok::Colon)) ? tags : mentioned).push_back(q->ident);
      ++q;
    }
    if (!is_enum)
      continue;
    // The underlying type: "enum E : long {a}".
    if (q->is(Tok::Colon))
      while (q < end && !q->is(Tok::LBrace) && !q->is(Tok::Semi) && !q->is(Tok::Comma) && !q->is(Tok::RParen))
        q = q->is(Tok::LParen) ? afterBracket(q) : q + 1;
    if (!q->is(Tok::LBrace))
      continue;
    for (const Token *const close = afterBracket(q) - 1; q < close;) {
      ++q;
      if (q->is(Tok::Identifier))
        names.push_back(q->ident);
      while (q < close && !q->is(Tok::Comma))
        q = q->is(Tok::LParen) || q->is(Tok::LBrace) ? afterBracket(q) : q + 1;
    }
  }
}

bool Outliner::hasRoot(const OutlineEntry &e) const {
  for (const Token *p = &tokens[e.token], *const end = &tokens[e.end]; p < end; ++p) {
    if ((p->is(Tok::Attribute) || (p->is(Tok::LBracket) && p[1].is(Tok::LBracket))) &&
        emissionAttributes(p, afterBracket(p->is(Tok::Attribute) ? p + 1 : p)) & Defines)
      return true;
    if (!p->is(Tok::Inline) || !(p[1].is(Tok::Static) || p[-1].is(Tok::Static)))
      continue;
    // Is it a function?
    const Token *q = p + 1;
    bool is_constexpr = p[-1].is(Tok::Constexpr) || p[-2].is(Tok::Constexpr);
    for (; !q->is(Tok::LParen) && !q->is(Tok::Semi) && !q->is(Tok::Equal) && !q->is(Tok::LBrace) && q < end;) {
      is_constexpr |= q->is(Tok::Constexpr);
      const Token *after = afterAttributes(q);
      if (after == q && q->is(Tok::Less))
        after = afterAngles(q);
      if (!after)
        return true;
      q = after == q ? q + 1 : after;
    }
    if (!q->is(Tok::LParen) && !is_constexpr)
      return true;
  }
  return false;
}
} // namespace lamvil::hir
