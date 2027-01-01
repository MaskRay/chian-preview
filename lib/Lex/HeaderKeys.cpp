//===- HeaderKeys.cpp - What the check of a header depends on -------------===//
#include "Lex/HeaderKeys.h"
#include "Lex/Lexer.h"
#include <algorithm>

namespace lamvil {
namespace {
// The pragmas that hold for what follows them.
class PragmaState {
  // As in the parser: the value of #pragma pack, and those that were pushed with their names.
  uint32_t pack = 0;
  std::vector<std::pair<std::string_view, uint32_t>> packs;
  uint32_t num_visibility = 0, num_attribute = 0;
  bool has_contract = false, is_strict_fp = false;

public:
  bool isDefault() const {
    return !pack && packs.empty() && !num_visibility && !num_attribute && !has_contract && !is_strict_fp;
  }
  // `words`: those of one pragma.
  void read(std::span<const Token> words) {
    auto word = [&](size_t i) {
      return i < words.size() && (words[i].is(Tok::Identifier) || isKeyword(words[i].kind)) ? textOf(words[i]) : "";
    };
    auto push_pop = [&](std::string_view action, uint32_t &num) {
      if (action == "push")
        ++num;
      else if (action == "pop" && num)
        --num;
    };
    if (word(0) == "pack") {
      const std::string_view action = word(2) == "push" || word(2) == "pop" || word(2) == "show" ? word(2) : "";
      const std::string_view name = action.empty() ? "" : word(4);
      std::optional<uint32_t> value;
      for (const Token &t : words)
        if (t.is(Tok::Number))
          value = strtoul(textOf(t).data(), nullptr, 0);
      if (action == "push") {
        packs.push_back({name, pack});
      } else if (action == "pop") {
        const auto found = std::find_if(packs.rbegin(), packs.rend(),
                                        [&](const auto &e) { return name.empty() || e.first == name; });
        if (found == packs.rend())
          return;
        pack = found->second;
        packs.erase(found.base() - 1, packs.end());
      }
      if (value || action.empty())
        pack = value.value_or(0);
    } else if (word(0) == "GCC") {
      push_pop(word(2), num_visibility);
    } else if (word(0) == "clang" && word(1) == "attribute") {
      // "push", or "group.push".
      push_pop(word(words.size() > 3 && words[3].is(Tok::Dot) ? 4 : 2), num_attribute);
    } else if (word(0) == "STDC" && word(1) == "FP_CONTRACT") {
      has_contract = word(2) != "DEFAULT";
    } else if (word(0) == "STDC" && word(1) == "FENV_ACCESS") {
      is_strict_fp = word(2) == "ON";
    }
  }
};

struct Contents {
  // Of the tokens of the inclusion without those of the files that it includes.
  uint64_t hash = 0;
  bool has_declarations = false, can_be_known = false;
};
} // namespace

std::vector<HeaderKey> headerKeys(const Preprocessor &pp, const SourceManager &sources, uint64_t seed) {
  const std::vector<Preprocessor::Inclusion> &inclusions = pp.inclusions;
  std::vector<Contents> contents(inclusions.size());
  PragmaState pragmas;
  uint32_t depth = 0;
  // The inclusions around the token, with the next one that begins.
  std::vector<uint32_t> open;
  uint32_t next = 0, pragma_begin = 0;
  bool is_pragma = false;
  const uint32_t num_tokens = pp.tokens.size();
  for (uint32_t i = 0;;) {
    for (;;) {
      if (!open.empty() && inclusions[open.back()].end_token == i) {
        // It has closed what it has opened.
        contents[open.back()].can_be_known &= !depth;
        open.pop_back();
      } else if (next != inclusions.size() && inclusions[next].first_token == i) {
        const Tok before = i ? pp.tokens[i - 1].kind : Tok::Semi;
        const SourceLoc begin = inclusions[next].begin;
        contents[next].can_be_known = sources.includedAt(begin) && !sources.hasSystemPart(begin) && !depth &&
                                      (before == Tok::Semi || before == Tok::RBrace || before == Tok::PragmaEnd) &&
                                      pragmas.isDefault();
        open.push_back(next++);
      } else {
        break;
      }
    }
    if (i == num_tokens)
      break;
    // Up to where an inclusion begins or ends, the tokens are of one.
    uint32_t end = num_tokens;
    if (!open.empty())
      end = std::min(end, inclusions[open.back()].end_token);
    if (next != inclusions.size())
      end = std::min(end, inclusions[next].first_token);
    uint64_t hash = open.empty() ? 0 : contents[open.back()].hash;
    bool has_declarations = false;
    for (; i != end; ++i) {
      const Token &t = pp.tokens[i];
      uint64_t value = uint64_t(t.kind);
      if (t.is(Tok::PragmaBegin)) {
        is_pragma = true, pragma_begin = i + 1;
      } else if (t.is(Tok::PragmaEnd)) {
        is_pragma = false;
        pragmas.read(std::span(pp.tokens.begin() + pragma_begin, pp.tokens.begin() + i));
      } else {
        has_declarations |= !is_pragma && !t.is(Tok::Eof);
        if (t.is(Tok::Identifier)) {
          value ^= IdentifierTable::hashName(t.ident->name.data(), t.ident->name.size());
        } else if (t.is(Tok::Number) || t.is(Tok::Char) || t.is(Tok::String) || t.is(Tok::Unknown)) {
          value ^= std::hash<std::string_view>()(textOf(t));
        } else if (t.kind >= Tok::LParen && t.kind <= Tok::RBrace) {
          if (t.kind <= Tok::LBrace)
            ++depth;
          else if (depth)
            --depth;
          else
            // It closes what something around it has opened.
            for (uint32_t n : open)
              contents[n].can_be_known = false;
        }
      }
      hash = denseMix(hash ^ value);
    }
    if (!open.empty()) {
      Contents &c = contents[open.back()];
      c.hash = hash, c.has_declarations |= has_declarations;
    }
  }

  DenseMap<const SourceText *, std::vector<uint32_t>> entries;
  for (uint32_t i = 0; i != inclusions.size(); ++i)
    entries[inclusions[i].file].push_back(i);
  std::vector<HeaderKey> keys;
  std::vector<uint64_t> reached;
  std::vector<const SourceText *> files;
  DenseMap<const SourceText *, uint32_t> seen;
  for (uint32_t i = 0; i != inclusions.size(); ++i) {
    if (!contents[i].can_be_known || !contents[i].has_declarations)
      continue;
    reached.clear();
    auto visit = [&](const Preprocessor::Inclusion &n) {
      for (const SourceText *file : n.includes)
        if (uint32_t &last = seen[file]; last != i + 1)
          last = i + 1, files.push_back(file);
    };
    visit(inclusions[i]);
    while (!files.empty()) {
      const SourceText *const file = files.back();
      files.pop_back();
      for (uint32_t n : entries[file])
        reached.push_back(contents[n].hash), visit(inclusions[n]);
    }
    // A set: which of them opens a file that several include is of no matter.
    std::sort(reached.begin(), reached.end());
    reached.erase(std::unique(reached.begin(), reached.end()), reached.end());
    uint64_t key = denseMix(seed ^ contents[i].hash);
    for (uint64_t hash : reached)
      key = denseMix(denseMix(key) ^ hash);
    keys.push_back({inclusions[i].begin, key});
  }
  return keys;
}
} // namespace lamvil
