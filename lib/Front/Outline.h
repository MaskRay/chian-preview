//===- Outline.h - What the declarations in braces are called ---*- C++ -*-===//
#pragma once

#include "HIR/Decl.h"
#include "Lex/Token.h"

namespace lamvil::hir {
// A declaration as its tokens show it, without any lookup.
struct OutlineEntry {
  enum Shape : uint8_t {
    // Nothing is known, not even the end.
    Unknown,
    AccessSpecifier,
    Function,
    Variable,
    // The definition or a declaration of a class, without declarators.
    Class,
    Typedef,
    // using A = B;
    Alias,
    // using A::B;
    UsingName,
    Enum,
    // Outside of the class or namespace: "template <class T> int A<T>::f() {}". The name is A.
    MemberDefinition,
    // extern template
    Instantiation,
    Guide,
    Other,
  };
  uint32_t token = 0;
  // Behind it, or 0.
  uint32_t end = 0;
  // The only name that it declares; null if that is not known.
  Identifier *name = nullptr;
  Shape shape = Unknown;
  Access access = Access::Public;
  bool is_template = false, is_static = false, is_virtual = false, is_friend = false, is_defaulted = false,
       is_deleted = false, is_constructor = false, is_explicit = false, is_extern = false, is_inline = false,
       is_constexpr = false;
  // Of a variable: an initializer.
  bool has_body = false;
  // The parenthesis of a function. Without a body, "A b(c);" may be a variable.
  uint32_t params = 0;
  // Of a declaration of a namespace: what the parser has to know when it reads it.
  bool is_extern_c = false, is_single_linkage = false;
  uint32_t pack = 0, pushed_attributes = 0;
  hir::Visibilities visibility;
};

// Finds the parts of a declaration from its first token.
class Outliner {
  const OwnedVec<Token> &tokens;
  IdentifierTable &identifiers;

  // Behind the group that `open` begins. In code with an error it need not be a bracket: then the next token.
  const Token *afterBracket(const Token *open) const {
    if (open->is(Tok::LParen) || open->is(Tok::LBracket) || open->is(Tok::LBrace))
      return &tokens[open->match] + 1;
    return open + !open->is(Tok::Eof);
  }
  const Token *afterAngles(const Token *open) const;
  const Token *afterRequires(const Token *p) const;
  const Token *afterAttributes(const Token *p) const;
  const Token *afterFunctionBody(const Token *p) const;
  const Token *readOperator(const Token *p, OutlineEntry &e) const;
  const Token *readFunction(const Token *p, OutlineEntry &e) const;
  const Token *readVariable(const Token *p, OutlineEntry &e) const;
  const Token *readClass(const Token *p, OutlineEntry &e) const;
  const Token *readEnum(const Token *p, OutlineEntry &e) const;
  const Token *readMember(const Token *p, OutlineEntry &e) const;
  const Token *readGuide(const Token *p, OutlineEntry &e) const;
  const Token *readTypedef(const Token *p, OutlineEntry &e) const;
  const Token *readDeclaration(const Token *p, const Identifier *own, OutlineEntry &e) const;

public:
  Outliner(const OwnedVec<Token> &tokens, IdentifierTable &identifiers) : tokens(tokens), identifiers(identifiers) {}
  // `own`: the class that it is in; its constructors have the name "{ctor}".
  OutlineEntry read(const Token *p, const Identifier *own) const;
  // Other names that a declaration of a namespace gives to it: enumerators, and "struct A" that is only mentioned.
  // `templates`: the members of a class that are templates.
  void findNames(const OutlineEntry &e, std::vector<Identifier *> &names, std::vector<Identifier *> &mentioned,
                 std::vector<Identifier *> *templates = nullptr) const;
  // The same for C, where tags are names of the file from any depth.
  void findNamesInC(const OutlineEntry &e, std::vector<Identifier *> &names, std::vector<Identifier *> &tags,
                    std::vector<Identifier *> &mentioned) const;
  // a::b<c>::d
  const Token *afterTypeName(const Token *p) const;
  // Whether something in the class has to be emitted although nothing uses it.
  bool hasRoot(const OutlineEntry &e) const;
  // Of a namespace: whether nothing happens if nobody ever uses the name.
  // `attributes` gets emissionAttributes() of a function.
  bool mayWait(const OutlineEntry &e, uint8_t *attributes = nullptr) const;
  // Attributes that define or keep something, those that change how a definition is emitted, and gnu_inline.
  enum : uint8_t { Defines = 1, ChangesEmission = 2, GnuInline = 4 };
  // Which of these the tokens mention outside of braces.
  uint8_t emissionAttributes(const Token *begin, const Token *end) const;
  uint8_t emissionAttributes(const OutlineEntry &e) const {
    return emissionAttributes(&tokens[e.token], &tokens[e.end]);
  }
};

// The declarations of a namespace or the members of a class that wait.
struct Outline {
  OwnedVec<OutlineEntry> entries;
  // An entry with a name; `next`: the number + 1 of the next link with the name.
  struct Link {
    const Identifier *name;
    uint32_t entry, next;
    // Of the first link with the name, in a namespace: the first one that was not read, or 0.
    uint32_t unread = 0;
  };
  OwnedVec<Link> links;

  void add(const OutlineEntry &e) {
    entries.push(e);
    if (e.name)
      addName(e.name);
  }
  // Another name for the last entry.
  void addName(const Identifier *name);
  // The last entry is a declaration of a namespace, which waits for this name, too.
  void wait(const Identifier *name) {
    addName(name);
    if (uint32_t &unread = links[find(name) - 1].unread; !unread)
      unread = links.size();
    ++name->num_waiting;
  }
  // The number + 1 of the first link with the name, or 0.
  uint32_t find(const Identifier *name) const {
    if (table.empty())
      return 0;
    for (uint32_t i = slotOf(name);; i = (i + 1) & (table.size() - 1))
      if (!table[i] || links[table[i] - 1].name == name)
        return table[i];
  }

private:
  // The number + 1 of the first link, by the hash of the name; and the last link for each of these.
  OwnedVec<uint32_t> table, last;
  uint32_t num_names = 0;
  uint32_t slotOf(const Identifier *name) const {
    return uint32_t((reinterpret_cast<uintptr_t>(name) >> 3) * 0x9e3779b97f4a7c15 >> 32) & (table.size() - 1);
  }
};
} // namespace lamvil::hir
