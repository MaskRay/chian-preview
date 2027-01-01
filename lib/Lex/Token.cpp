//===- Token.cpp - The keywords and the table of identifiers --------------===//
#include "Lex/Token.h"

namespace lamvil {
const char *spelling(Tok k) {
  switch (k) {
#define X(name, text)                                                                                                  \
  case Tok::name:                                                                                                      \
    return text;
    LAMVIL_PUNCTUATORS(X)
#undef X
#define X(name, text, mask)                                                                                            \
  case Tok::name:                                                                                                      \
    return text;
    LAMVIL_KEYWORDS(X)
#undef X
  default:
    return "";
  }
}

IdentifierTable::IdentifierTable(Arena &arena) : arena(arena) { slots.assign(1 << 14, {}); }

void IdentifierTable::grow() {
  OwnedVec<Slot> old = std::move(slots);
  slots = {};
  slots.assign(old.size() * 2, {});
  uint32_t mask = slots.size() - 1;
  for (const Slot &s : old) {
    if (!s.size)
      continue;
    uint32_t i = s.hash & mask;
    while (slots[i].size)
      i = (i + 1) & mask;
    slots[i] = s;
  }
}

Identifier &IdentifierTable::add(std::string_view name, uint32_t hash, uint32_t slot) {
  // One block, so that a lookup touches the name and the entry together.
  char *memory = static_cast<char *>(arena.allocate(sizeof(Identifier) + name.size() + 8, alignof(Identifier)));
  char *text = memory + sizeof(Identifier);
  memcpy(text, name.data(), name.size());
  memset(text + name.size(), 0, 8);
  Identifier *id = new (memory) Identifier{{text, name.size()}, nullptr, Tok::Identifier, 0, false, 0, nullptr};
  slots[slot] = {hash, uint32_t(name.size()), id};
  if (++count * 2 > slots.size())
    grow();
  // __sync_fetch_and_add_4 is the builtin __sync_fetch_and_add: as in clang, the pointer gives the size, not the name.
  if (name.size() > 8 && name[2] == 's' && name.starts_with("__sync_")) [[unlikely]]
    for (const std::string_view size : {"_1", "_2", "_4", "_8", "_16"})
      if (name.ends_with(size))
        id->builtin = get(name.substr(0, name.size() - size.size())).builtin;
  return *id;
}

void addKeywords(IdentifierTable &table, const LangOptions &lang) {
  auto from = [](LangOptions::Standard first, LangOptions::Standard last) {
    return ((2u << last) - 1) & ~((1u << first) - 1);
  };
  using L = LangOptions;
  constexpr unsigned gnu = 1u << 31;
  const unsigned All = ~0u, C = from(L::C99, L::C23), CXX = from(L::CXX11, L::CXX26);
  const unsigned C23 = from(L::C23, L::C23), Inline = C | CXX | gnu;
  const unsigned GnuOrCXX = CXX | gnu, GnuOrC23 = C23 | gnu, CXXOrC23 = CXX | C23;
  const unsigned CXX20 = from(L::CXX20, L::CXX26), CXXChar8 = lang.hasChar8() ? CXX : 0,
                 Names = lang.operator_names ? CXX : 0;
  const unsigned mask = 1u << lang.standard | (lang.gnu ? gnu : 0);
#define X(name, text, languages)                                                                                       \
  if (mask & (languages))                                                                                              \
    table.get(text).kind = Tok::name;
  LAMVIL_KEYWORDS(X)
  LAMVIL_KEYWORD_ALIASES(X)
#undef X
}
} // namespace lamvil
