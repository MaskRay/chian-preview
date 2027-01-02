//===- AsmReader.cpp - What inline assembly of all targets shares ---------===//
#include "CodeGen/AsmReader.h"
#include "Support/Containers.h"
#include <fstream>
#include <iterator>

namespace lamvil {
bool AsmReader::accept(char c) {
  if (at == text.size() || text[at] != c)
    return false;
  ++at;
  return true;
}

void AsmReader::skipSpace() {
  for (;;) {
    while (peek() == ' ' || peek() == '\t' || peek() == '\r')
      ++at;
    if (!text.substr(at).starts_with("/*"))
      return;
    const size_t end = text.find("*/", at + 2);
    if (end == text.npos)
      return;
    at = end + 2;
  }
}

std::string_view AsmReader::word() {
  const size_t begin = at;
  while (isalnum(uint8_t(peek())) || peek() == '_' || peek() == '.')
    ++at;
  return text.substr(begin, at - begin);
}

std::string_view AsmReader::line() const {
  const size_t last = text.find_last_of("\n;", std::min(at, text.size()) - (at != 0));
  const size_t begin = last == text.npos ? 0 : last + 1;
  return text.substr(begin, std::min(text.find_first_of("\n;", begin), text.size()) - begin);
}

void AsmReader::failHere(std::string_view what) { fail(std::string(what) + " in '" + std::string(line()) + "'"); }

void AsmReader::badValue(std::string_view what) {
  if (value_error.empty())
    value_error = what;
}

//===----------------------------------------------------------------------===//
// Expressions
//===----------------------------------------------------------------------===//

static bool isLabelNumber(std::string_view s) {
  return !s.empty() && s.size() <= 7 && s.find_first_not_of("0123456789") == s.npos;
}

AsmValue::Place AsmReader::here() {
  AsmValue::Place p{section.current, out.offset()};
  if (!p.section)
    p.label = out.extras.labels.size(), out.extras.labels.push(p.offset);
  return p;
}

// Finds 1b or 1f. A label ahead that is not known yet is here.
AsmValue::Place AsmReader::findLabel(std::string_view name) {
  const unsigned number = atoi(std::string(name).c_str());
  if (name.back() == 'b') {
    for (size_t i = labels.size(); i--;)
      if (labels[i].number == number)
        return labels[i].place;
  } else if (const unsigned n = number - InlineAsm::first_label - 1; n < num_outside) {
    return {.section = 0, .offset = out.offset(), .label = first_outside + n, .is_outside = true};
  } else {
    reads_ahead = true;
    for (size_t i = labels.size(); i < known_labels.size(); ++i)
      if (known_labels[i].number == number)
        return known_labels[i].place;
  }
  badValue("label '" + std::string(name) + "'");
  return {section.current, out.offset()};
}

AsmValue AsmReader::primary() {
  skipSpace();
  AsmValue v;
  if (accept('-'))
    return sum({}, primary(), /*is_difference=*/true);
  if (accept('+'))
    return primary();
  if (accept('~') || accept('!')) {
    const bool is_not = text[at - 1] == '!';
    v = primary();
    if (!v.isNumber())
      badValue("expression in '" + std::string(line()) + "'");
    return {.number = is_not ? !v.number : ~v.number};
  }
  if (accept('(')) {
    v = binary(1);
    if (!accept(')'))
      failHere("expression");
    return v;
  }
  if (peek() == '%')
    return {.number = constantOperand()};
  // The number of a symbol of the module, as in \1123\1.
  if (accept('\1')) {
    v.symbol = atoi(std::string(word()).c_str());
    return accept('\1') ? v : (failHere("expression"), v);
  }
  if (peek() == '"') {
    v.symbol = symbol(string());
    return v;
  }
  const std::string word(this->word());
  if (word == ".")
    return {.plus = here()};
  if (word.empty())
    return failHere("expression"), v;
  if (isdigit(uint8_t(word[0]))) {
    if ((word.back() == 'b' || word.back() == 'f') && isLabelNumber(std::string_view(word).substr(0, word.size() - 1)))
      return {.plus = findLabel(word)};
    char *end;
    v.number = strtoull(word.c_str(), &end, 0);
    // Headers that C also includes have numbers such as 1UL.
    while (*end && strchr("uUlL", *end))
      ++end;
    if (*end)
      failHere("expression");
    return v;
  }
  // A name that gets its definition later is a symbol in this pass.
  const auto [it, is_new] = definitions.try_emplace(word);
  if (it->second.pass != pass)
    reads_ahead = true;
  if (it->second.pass)
    return it->second.value;
  v.symbol = symbol(word);
  return v;
}

// A difference of places in one section is a number.
AsmValue AsmReader::sum(AsmValue l, const AsmValue &r, bool is_difference) {
  l.number = uint64_t(l.number) + (is_difference ? -uint64_t(r.number) : uint64_t(r.number));
  if (r.isNumber())
    return l;
  const bool r_has_place = r.symbol != ~0u || r.plus;
  // What is added to `l`, and what is subtracted.
  const std::optional<AsmValue::Place> &minus = is_difference ? r.plus : r.minus;
  if (is_difference && r_has_place && !r.plus)
    badValue("difference with a symbol that the text does not define");
  if (is_difference ? r.minus.has_value() : r_has_place) {
    if (l.symbol != ~0u || l.plus)
      badValue("sum of addresses");
    l.symbol = is_difference ? ~0u : r.symbol, l.plus = is_difference ? r.minus : r.plus;
  }
  if (minus) {
    if (l.minus)
      badValue("expression in '" + std::string(line()) + "'");
    l.minus = minus;
  }
  if (l.plus && l.minus && l.plus->section == l.minus->section && !l.plus->is_outside && !l.minus->is_outside)
    return {.number = l.number + l.plus->offset - l.minus->offset};
  return l;
}

// Operators that bind stronger have a higher precedence, as in the GNU assembler.
AsmValue AsmReader::binary(unsigned min_precedence) {
  struct Operator {
    std::string_view text;
    unsigned precedence;
  };
  static constexpr Operator operators[] = {{"||", 1}, {"&&", 2}, {"==", 3}, {"!=", 3}, {"<>", 3}, {"<=", 3},
                                           {">=", 3}, {"<<", 6}, {">>", 6}, {"<", 3},  {">", 3},  {"+", 4},
                                           {"-", 4},  {"|", 5},  {"^", 5},  {"&", 5},  {"*", 6},  {"/", 6}};
  AsmValue l = primary();
  while (error.empty()) {
    skipSpace();
    const Operator *op = nullptr;
    if (!atComment())
      for (const Operator &x : operators)
        if (!op && text.substr(std::min(at, text.size())).starts_with(x.text))
          op = &x;
    if (!op || op->precedence < min_precedence)
      return l;
    at += op->text.size();
    const AsmValue r = binary(op->precedence + 1);
    const std::string_view t = op->text;
    if (op->precedence == 4) {
      l = sum(l, r, t == "-");
      continue;
    }
    if (!l.isNumber() || !r.isNumber())
      badValue("expression in '" + std::string(line()) + "'");
    const int64_t a = l.number, b = r.number;
    const bool is_division = t == "/";
    if ((is_division && (!b || b == -1)) || (op->precedence == 6 && t.size() == 2 && uint64_t(b) > 63)) {
      if (!is_division || !b)
        badValue("expression in '" + std::string(line()) + "'");
      l = {.number = is_division && b ? int64_t(-uint64_t(a)) : 0};
      continue;
    }
    // A comparison that holds is -1.
    l = {.number = t == "||"   ? a || b
                   : t == "&&" ? a && b
                   : t == "==" ? -(a == b)
                   : t == "!=" ? -(a != b)
                   : t == "<>" ? -(a != b)
                   : t == "<=" ? -(a <= b)
                   : t == ">=" ? -(a >= b)
                   : t == "<"  ? -(a < b)
                   : t == ">"  ? -(a > b)
                   : t == "<<" ? int64_t(uint64_t(a) << b)
                   : t == ">>" ? int64_t(uint64_t(a) >> b)
                   : t == "|"  ? a | b
                   : t == "^"  ? a ^ b
                   : t == "&"  ? a & b
                   : t == "*"  ? int64_t(uint64_t(a) * uint64_t(b))
                               : a / b};
  }
  return l;
}

int64_t AsmReader::expression() {
  const AsmValue v = value();
  if (!v.isNumber())
    badValue("expression with an address");
  return v.number;
}

std::pair<uint32_t, int64_t> AsmReader::target(const AsmValue &v) {
  if (v.symbol != ~0u)
    return {v.symbol, v.number};
  assert(v.plus);
  const AsmValue::Place &p = *v.plus;
  return p.section ? std::pair(first_asm_section + p.section - 1, v.number + p.offset)
                   : std::pair(first_asm_label + p.label, v.number);
}

std::optional<int64_t> AsmReader::distance(const AsmValue &v, uint32_t offset) const {
  if (v.symbol != ~0u || !v.plus || v.plus->section != section.current || v.plus->is_outside)
    return std::nullopt;
  return v.number + v.plus->offset - offset;
}

//===----------------------------------------------------------------------===//
// Symbols and labels
//===----------------------------------------------------------------------===//

uint32_t AsmReader::symbol(std::string_view name) {
  if (name.empty())
    return fail("name of a symbol"), 0;
  if (!is_file)
    for (uint32_t i = 0; i != m.symbols.size(); ++i)
      if (m.symbols[i].name == name)
        return i;
  if (m.target.isMacOS())
    return fail("symbol '" + std::string(name) + "'"), 0;
  const auto [it, is_new] = names.try_emplace(std::string(name), first_asm_name + out.extras.names.size());
  if (is_new)
    out.extras.names.emplace_back(name);
  return it->second;
}

void AsmReader::defineLabel(std::string_view name) {
  const AsmValue::Place place = here();
  auto set_changed = [&](const AsmValue::Place &old) {
    is_changed |= old.section != place.section || old.offset != place.offset || old.label != place.label;
  };
  if (isLabelNumber(name)) {
    if (labels.size() < known_labels.size())
      set_changed(known_labels[labels.size()].place);
    else
      is_changed = true;
    labels.push_back({unsigned(atoi(std::string(name).c_str())), place});
    return;
  }
  if (m.target.isMacOS())
    return fail("label '" + std::string(name) + "'");
  Definition &d = definitions[std::string(name)];
  if (d.pass == pass)
    return fail("second definition of '" + std::string(name) + "'");
  d.value.plus ? set_changed(*d.value.plus) : void(is_changed = true);
  d = {{.symbol = symbol(name), .plus = place}, false, pass};
  const auto [target, offset] = this->target({.plus = place});
  out.extras.changes.push_back({AsmSymbolChange::Define, d.value.symbol, target, offset});
}

// .set NAME, VALUE. A number is only known to this text.
void AsmReader::setVariable() {
  const std::string name = this->name();
  if (!accept(','))
    return fail("directive '.set'");
  const AsmValue v = value();
  if (v.isNumber()) {
    if (!name.starts_with(".L"))
      fail("absolute symbol '" + name + "'");
    definitions[name] = {v, true, pass};
    return;
  }
  if (v.minus)
    return badValue("directive '.set'");
  const auto [target, offset] = this->target(v);
  out.extras.changes.push_back({AsmSymbolChange::Set, symbol(name), target, offset});
}

// .incbin "FILE"[, SKIP[, COUNT]]
void AsmReader::includeFile() {
  const std::string path = string();
  const int64_t first = accept(',') ? expression() : 0;
  skipSpace();
  const int64_t count = accept(',') ? expression() : INT64_MAX;
  std::ifstream file(path, std::ios::binary);
  const std::string content(std::istreambuf_iterator<char>(file), {});
  if (!file.is_open() || file.bad() || first < 0 || count < 0)
    return fail("file '" + path + "' of .incbin");
  const std::string_view part = std::string_view(content).substr(std::min<uint64_t>(first, content.size()), count);
  out.code.append({reinterpret_cast<const uint8_t *>(part.data()), part.size()});
}

// Returns false if `directive` is none for symbols.
bool AsmReader::changeSymbol(std::string_view directive) {
  using Change = AsmSymbolChange;
  Change::KindTy kind;
  if (directive == ".globl" || directive == ".global")
    kind = Change::Global;
  else if (directive == ".weak")
    kind = Change::Weak;
  else if (directive == ".local")
    kind = Change::Local;
  else if (directive == ".hidden")
    kind = Change::Hidden;
  else if (directive == ".protected")
    kind = Change::Protected;
  else if (directive == ".type")
    kind = Change::Type;
  else if (directive == ".size")
    kind = Change::Size;
  else if (directive == ".symver")
    kind = Change::Version;
  else
    return false;
  do {
    Change c{kind, symbol(name())};
    // The comma is not needed between NAME and @TYPE.
    if (kind >= Change::Type && !accept(',') && kind != Change::Type)
      fail("directive '" + std::string(directive) + "'");
    if (kind == Change::Version) {
      c.text = name();
    } else if (kind == Change::Size) {
      c.value = expression();
    } else if (kind == Change::Type) {
      const std::string type = name();
      constexpr uint8_t STT_OBJECT = 1, STT_FUNC = 2, STT_GNU_IFUNC = 10;
      const std::string_view t = std::string_view(type).substr(!type.empty() && strchr("@%", type[0]));
      c.value = t == "function" || t == "STT_FUNC"                     ? STT_FUNC
                : t == "object" || t == "STT_OBJECT"                   ? STT_OBJECT
                : t == "gnu_indirect_function" || t == "STT_GNU_IFUNC" ? STT_GNU_IFUNC
                                                                       : 0;
      if (!c.value && t != "notype" && t != "STT_NOTYPE")
        fail("symbol type '" + type + "'");
    }
    out.extras.changes.push_back(std::move(c));
  } while (error.empty() && kind < Change::Type && accept(','));
  return true;
}

//===----------------------------------------------------------------------===//
// Sections and data
//===----------------------------------------------------------------------===//

std::string AsmReader::string() {
  skipSpace();
  std::string s;
  if (!accept('"'))
    fail("string");
  while (error.empty() && !accept('"')) {
    char c = peek();
    if (at++ >= text.size())
      fail("string");
    if (c == '\\') {
      c = peek(), ++at;
      if (c >= '0' && c <= '7') {
        unsigned value = c - '0';
        for (int i = 0; i != 2 && peek() >= '0' && peek() <= '7'; ++i)
          value = 8 * value + (text[at++] - '0');
        c = char(value);
      } else if (const size_t i = std::string_view("bfnrt").find(c); i != std::string_view::npos) {
        c = "\b\f\n\r\t"[i];
      } else if (c != '"' && c != '\\') {
        fail("string");
      }
    }
    s += c;
  }
  return s;
}

// Reads a name, which can have quotes, and the space around it.
std::string AsmReader::name() {
  skipSpace();
  std::string s;
  if (peek() == '"')
    s = string();
  else
    while (!atEnd() && !strchr(" \t,", peek()))
      s += text[at++];
  skipSpace();
  return s;
}

void AsmReader::enter(uint32_t n) {
  auto swap_content = [&] {
    AsmSection *s = section.current ? &out.extras.sections[section.current - 1] : nullptr;
    std::swap(out.code, s ? s->content : main_code);
    std::swap(out.fixups, s ? s->fixups : main_fixups);
  };
  swap_content();
  section.current = n;
  swap_content();
}

static bool hasPrefix(std::string_view name, std::string_view prefix) {
  return name == prefix || (name.starts_with(prefix) && name[prefix.size()] == '.');
}

// Reads the operands of .section, NAME, "FLAGS", @TYPE, ENTRY_SIZE, and enters the section.
void AsmReader::readSection() {
  constexpr uint32_t SHT_PROGBITS = 1, SHT_NOTE = 7;
  constexpr uint64_t SHF_WRITE = 1, SHF_ALLOC = 2, SHF_EXECINSTR = 4, SHF_MERGE = 0x10, SHF_STRINGS = 0x20,
                     SHF_TLS = 0x400, SHF_GNU_RETAIN = 0x200000;
  AsmSection s{.name = name(), .type = SHT_PROGBITS};
  if (s.name.empty())
    fail("section without a name");
  const bool has_flags = accept(',');
  if (has_flags) {
    for (const char c : string()) {
      constexpr std::string_view letters = "awxMSTR";
      constexpr uint64_t values[] = {SHF_ALLOC,   SHF_WRITE, SHF_EXECINSTR, SHF_MERGE,
                                     SHF_STRINGS, SHF_TLS,   SHF_GNU_RETAIN};
      const size_t i = letters.find(c);
      if (i == letters.npos)
        return fail("section flag");
      s.flags |= values[i];
    }
    skipSpace();
    if (accept(',')) {
      skipSpace();
      if (!accept('@') && !accept('%'))
        fail("section type");
      const std::string_view t = word();
      s.type = t == "note" ? SHT_NOTE : SHT_PROGBITS;
      if (t != "note" && t != "progbits")
        fail("section type");
      skipSpace();
    }
    if (s.flags & SHF_MERGE && (!accept(',') || !(s.entry_size = expression())))
      fail("section without a size of entries");
  } else if (hasPrefix(s.name, ".text") || s.name == ".init" || s.name == ".fini") {
    s.flags = SHF_ALLOC | SHF_EXECINSTR;
  } else if (hasPrefix(s.name, ".data")) {
    s.flags = SHF_ALLOC | SHF_WRITE;
  } else if (hasPrefix(s.name, ".rodata")) {
    s.flags = SHF_ALLOC;
  }
  if (!error.empty())
    return;
  std::vector<AsmSection> &sections = out.extras.sections;
  // Without flags, it is the one before with the name.
  auto it = std::ranges::find_if(sections, [&](const AsmSection &x) {
    return x.name == s.name && (!has_flags || (x.flags == s.flags && x.type == s.type && x.entry_size == s.entry_size));
  });
  const uint32_t n = it - sections.begin() + 1;
  if (it == sections.end())
    sections.push_back(std::move(s));
  enter(n);
}

// Reads the operands of .p2align or .balign: ALIGNMENT, VALUE, MAX. The padding of code is always nops, and MAX, which
// is only for speed, is ignored.
void AsmReader::align(bool is_log2) {
  const uint64_t n = expression();
  const uint64_t alignment = is_log2 && n < 32 ? uint64_t(1) << n : n;
  AsmSection *s = section.current ? &out.extras.sections[section.current - 1] : nullptr;
  constexpr uint64_t SHF_EXECINSTR = 4;
  const bool is_code = !s || s->flags & SHF_EXECINSTR;
  if (!std::has_single_bit(alignment) || alignment > 4096 || (!is_code && peek() == ','))
    return fail("alignment");
  while (!atEnd())
    ++at;
  // The alignment of code in a function is only for speed.
  if (!s)
    return;
  s->align = std::max(s->align, uint32_t(alignment));
  while (out.offset() % alignment)
    out.code.push(is_code ? 0x90 : 0);
}

// Appends `size` times the value that can follow.
void AsmReader::fill(int64_t size) {
  const int64_t byte = accept(',') ? expression() : 0;
  if (size < 0 || size > 1 << 24)
    return badValue("number of bytes");
  const uint32_t begin = out.code.extend(size);
  std::fill_n(out.code.begin() + begin, size, uint8_t(byte));
}

void AsmReader::data(unsigned size) {
  do {
    // In front of a . in the expression.
    const uint32_t offset = out.offset();
    const AsmValue v = value();
    int64_t number = v.number;
    if (!v.isNumber()) {
      number = 0;
      const bool is_relative = v.minus.has_value();
      if (m.target.isMacOS() || (size != 4 && size != 8) || (v.symbol == ~0u && !v.plus) ||
          (is_relative && v.minus->section != section.current)) {
        badValue("expression in '" + std::string(line()) + "'");
      } else {
        auto [symbol, addend] = target(v);
        if (is_relative)
          addend += int64_t(offset) - v.minus->offset;
        const bool is_wide = size == 8;
        out.fixups.push({offset, symbol, addend,
                         is_relative ? is_wide ? Reloc::PC64 : Reloc::PC32
                         : is_wide   ? Reloc::Abs64
                                     : Reloc::Abs32});
      }
    }
    memcpy(&out.code[out.code.extend(size)], &number, size);
  } while (accept(','));
}

void AsmReader::directive(std::string_view name) {
  const unsigned size = name == ".byte"                                                               ? 1
                        : name == ".word" && m.target.isAArch64()                                     ? 4
                        : name == ".word" || name == ".short" || name == ".value" || name == ".2byte" ? 2
                        : name == ".long" || name == ".int" || name == ".4byte"                       ? 4
                        : name == ".quad" || name == ".8byte"                                         ? 8
                                                                                                      : 0;
  if (size)
    return data(size);
  if (name == ".align" || name == ".p2align" || name == ".balign")
    return align(name == ".p2align" || (name == ".align" && m.target.isAArch64()));
  // Mach-O has none of the others.
  const bool is_push = name == ".pushsection";
  if (m.target.isMacOS())
    return fail("directive '" + std::string(name) + "'");
  if (is_push || name == ".section") {
    const SectionState old = section;
    readSection();
    section.previous = old.current;
    if (is_push)
      stack.push_back(old);
  } else if (name == ".text" || name == ".data") {
    const size_t end = at;
    const std::string_view rest = text;
    text = name, at = 0;
    const uint32_t old = section.current;
    readSection();
    section.previous = old, text = rest, at = end;
  } else if (name == ".popsection") {
    if (stack.empty())
      return fail("directive '.popsection'");
    enter(stack.back().current);
    section = stack.back();
    stack.pop_back();
  } else if (name == ".previous") {
    const uint32_t old = section.current;
    enter(section.previous);
    section.previous = old;
  } else if (name == ".ascii" || name == ".asciz" || name == ".string") {
    do {
      const std::string s = string();
      for (const char c : s)
        out.code.push(c);
      // Neighbours are one string.
      skipSpace();
      if (name != ".ascii" && peek() != '"')
        out.code.push(0);
    } while (error.empty() && (accept(',') || peek() == '"'));
  } else if (name == ".incbin") {
    includeFile();
  } else if (name == ".skip" || name == ".space" || name == ".zero") {
    fill(expression());
  } else if (name == ".org") {
    const uint32_t offset = out.offset();
    AsmValue v = value();
    // The name of a label in the section stands for its place.
    if (v.plus)
      v.symbol = ~0u;
    const std::optional<int64_t> size = distance(v, offset);
    size ? fill(*size) : badValue("directive '.org'");
  } else if (name == ".set" || name == ".equ") {
    setVariable();
  } else if (!conditional(name) && !changeSymbol(name)) {
    fail("directive '" + std::string(name) + "'");
  }
}

//===----------------------------------------------------------------------===//
// Statements
//===----------------------------------------------------------------------===//

// Returns the text up to the directive `end` that belongs to this statement, and goes behind it. Directives that start
// with `begin` nest.
std::string_view AsmReader::block(std::string_view begin, std::string_view end) {
  unsigned depth = 0;
  const size_t first = at;
  while (at < text.size()) {
    // Behind the statement.
    at = std::min(text.find_first_of("\n;", at), text.size());
    ++at;
    skipSpace();
    const size_t start = std::min(at, text.size());
    const std::string_view name = word();
    if (name == end && !depth--)
      return text.substr(first, start - first);
    depth += name.starts_with(begin);
  }
  fail("directive '" + std::string(begin) + "' without '" + std::string(end) + "'");
  return {};
}

// Reads the text up to a comma, or to a space outside of parentheses.
std::string AsmReader::macroArgument() {
  skipSpace();
  const size_t begin = at;
  for (unsigned depth = 0; !atEnd(); ++at) {
    const char c = peek();
    if (!depth && (c == ' ' || c == '\t' || c == ','))
      break;
    depth += (c == '(') - (c == ')' && depth);
  }
  const std::string s(text.substr(begin, at - begin));
  skipSpace();
  accept(',');
  skipSpace();
  return s;
}

// Reads `body` with the arguments in place of \parameter.
void AsmReader::expand(std::string_view body, std::span<const std::string> parameters,
                       std::span<const std::string> arguments) {
  constexpr unsigned max_depth = 32;
  if (expansion_depth == max_depth)
    return fail("depth of macros");
  std::string s;
  for (size_t i = 0; i < body.size(); ++i) {
    if (body[i] != '\\') {
      s += body[i];
      continue;
    }
    size_t end = i + 1;
    while (end < body.size() && (isalnum(uint8_t(body[end])) || body[end] == '_'))
      ++end;
    const auto it = std::ranges::find(parameters, body.substr(i + 1, end - i - 1));
    // The body of an inner .irp has parameters of its own.
    if (it == parameters.end())
      s += body.substr(i, end - i);
    else
      s += arguments[it - parameters.begin()];
    i = end - 1;
  }
  const std::string_view old_text = text;
  const size_t old_at = at;
  text = s, at = 0, ++expansion_depth;
  statements();
  text = old_text, at = old_at, --expansion_depth;
}

// .macro NAME PARAMETER:req ..., with a body up to .endm.
void AsmReader::defineMacro() {
  const std::string name(word());
  Macro macro;
  skipSpace();
  accept(',');
  while (error.empty() && !atEnd()) {
    skipSpace();
    macro.parameters.emplace_back(word());
    if (macro.parameters.back().empty() || (accept(':') && word() != "req"))
      return fail("parameters of macro '" + name + "'");
    skipSpace();
    accept(',');
    skipSpace();
  }
  macro.body = block(".macro", ".endm");
  if (!macros.try_emplace(name, std::move(macro)).second)
    fail("second definition of macro '" + name + "'");
}

// The arguments are in the order of the parameters, or PARAMETER=VALUE.
void AsmReader::expandMacro(const Macro &macro) {
  // The body can contain .purgem.
  const Macro m = macro;
  std::vector<std::string> arguments(m.parameters.size());
  for (size_t i = 0; !atEnd(); ++i) {
    std::string s = macroArgument();
    size_t to = i;
    if (const size_t equal = s.find('='); equal != s.npos)
      if (const auto it = std::ranges::find(m.parameters, s.substr(0, equal)); it != m.parameters.end())
        to = it - m.parameters.begin(), s.erase(0, equal + 1);
    if (to >= arguments.size() || !arguments[to].empty())
      return failHere("arguments of a macro");
    arguments[to] = std::move(s);
  }
  if (std::ranges::find(arguments, "") != arguments.end())
    return failHere("arguments of a macro");
  expand(m.body, m.parameters, arguments);
}

// Reads a directive that has others up to its end. Returns false if it is none.
bool AsmReader::conditional(std::string_view name) {
  if (name == ".macro") {
    defineMacro();
  } else if (name == ".purgem") {
    if (!macros.erase(std::string(word())))
      fail("directive '.purgem'");
  } else if (name == ".irp") {
    const std::string parameter = macroArgument();
    std::vector<std::string> values;
    while (!atEnd())
      values.push_back(macroArgument());
    const std::string_view body = block(".irp", ".endr");
    for (const std::string &v : values)
      if (error.empty())
        expand(body, {&parameter, 1}, {&v, 1});
  } else if (name == ".if" || name == ".ifc") {
    bool holds;
    if (name == ".if") {
      holds = expression();
    } else {
      const std::string a = macroArgument(), b = macroArgument();
      holds = a == b;
    }
    const std::string_view body = block(".if", ".endif");
    if (holds)
      expand(body, {}, {});
  } else if (name == ".error") {
    badValue("error '" + string() + "'");
  } else {
    return false;
  }
  return true;
}

bool AsmReader::atComment() const {
  return peek() == comment || (comment == ';' && text.substr(std::min(at, text.size())).starts_with("//"));
}

void AsmReader::statement() {
  skipSpace();
  const std::string_view name = word();
  if (name.empty())
    return;
  if (accept(':')) {
    defineLabel(name);
    return statement();
  }
  skipSpace();
  if (!macros.empty())
    if (const auto it = macros.find(std::string(name)); it != macros.end())
      return expandMacro(it->second);
  name[0] == '.' ? directive(name) : instruction(name);
}

void AsmReader::statements() {
  while (error.empty() && at < text.size()) {
    statement();
    skipSpace();
    if (atComment())
      at = std::min(text.find('\n', at), text.size());
    if (at < text.size() && !accept('\n') && !accept(';'))
      failHere("text");
  }
}

void AsmReader::readAll() {
  ++pass, at = 0;
  known_labels = std::move(labels), labels.clear();
  reads_ahead = is_changed = false, value_error.clear();
  if (is_file)
    directive(".text");
  macros.clear();
  statements();
  if (!is_file && section.current)
    fail("text that ends in another section");
  enter(0);
  section = {}, stack.clear();
}

std::string AsmReader::run() {
  first_outside = out.extras.labels.size();
  for (uint32_t i = 0; i != num_outside; ++i)
    out.extras.labels.push(out.offset());
  struct Size {
    uint32_t content, fixups, align;
  };
  const Size code{out.code.size(), out.fixups.size(), 0};
  SmallVector<Size, 4> sections;
  for (const AsmSection &s : out.extras.sections)
    sections.push_back({s.content.size(), s.fixups.size(), s.align});
  const uint32_t num_labels = out.extras.labels.size();
  const size_t num_changes = out.extras.changes.size();
  for (;;) {
    readAll();
    if (!error.empty() || !reads_ahead || !is_changed)
      break;
    constexpr unsigned max_passes = 16;
    if (pass == max_passes)
      return "labels that depend on themselves";
    out.code.shrink(code.content), out.fixups.shrink(code.fixups);
    for (size_t i = 0; i != out.extras.sections.size(); ++i) {
      const Size old = i < sections.size() ? sections[i] : Size{0, 0, 1};
      AsmSection &s = out.extras.sections[i];
      s.content.shrink(old.content), s.fixups.shrink(old.fixups), s.align = old.align;
    }
    out.extras.labels.shrink(num_labels);
    out.extras.changes.resize(num_changes);
  }
  return error.empty() ? value_error : error;
}

//===----------------------------------------------------------------------===//
// Operands
//===----------------------------------------------------------------------===//

// The address `v` if it is that of an object in the same module plus a constant, or the symbol ~0.
static AsmConstant constantAddress(const ModuleInfo &m, const Func &f, OpId v) {
  int64_t offset = 0;
  // *(int *)(uintptr_t)&x has two casts.
  auto is_cast = [&](OpId x) {
    return f[x].opc == Opcode::PtrToInt ? m.types[f[x].type].bits == 64 : f[x].opc == Opcode::IntToPtr;
  };
  for (; is_cast(v) || (f[v].opc == Opcode::GEP && f[f.operand(v, 1)].opc == Opcode::ConstInt); v = f.operand(v, 0))
    if (f[v].opc == Opcode::GEP)
      offset += int64_t(f.constBits(f.operand(v, 1))) * f[v].extra;
  if (f[v].opc != Opcode::ConstSymbol)
    return {};
  const SymbolInfo &s = m.symbols[f[v].extra];
  offset += f.symbolOffset(v);
  // An address far from the object may be out of the reach of a relocation.
  const bool is_near = offset > -(1 << 24) && offset < 1 << 24;
  return s.is_dso_local && s.tls == TLSModel::None && is_near ? AsmConstant{f[v].extra, offset} : AsmConstant{};
}

bool findAsmConstants(const ModuleInfo &m, const Func &f, const InlineAsm &a, std::span<const OpId> args,
                      OwnedVec<AsmConstant> &constants) {
  for (const InlineAsm::Operand &o : a.operands) {
    AsmConstant &c = constants[constants.push({})];
    OpId v = args[o.argument];
    if (o.kind == InlineAsm::Operand::Memory && o.argument)
      c = constantAddress(m, f, v);
    if (o.argument && !o.is_written && f[v].opc == Opcode::ConstInt && o.size <= 8)
      if (const int64_t value = signExtend(f.constBits(v), 8 * o.size);
          o.first_immediate <= value && value <= o.last_immediate)
        c = {.value = value, .is_immediate = true};
    if (o.kind != InlineAsm::Operand::Constant)
      continue;
    while (f[v].opc == Opcode::PtrToInt || f[v].opc == Opcode::IntToPtr)
      v = f.operand(v, 0);
    if (f[v].opc == Opcode::ConstSymbol)
      c = {f[v].extra, f.symbolOffset(v)};
    else if (const unsigned bits = m.types[f[v].type].bits; f[v].opc == Opcode::ConstInt && bits <= 64)
      c.value = bits == 1 ? f.constBits(v) : int64_t(f.constBits(v) << (64 - bits)) >> (64 - bits);
    else if (f[v].opc != Opcode::ConstNull)
      return false;
  }
  return true;
}

AsmRegisters assignAsmRegisters(const InlineAsm &a, const AsmRegisterInfo &info,
                                std::span<const AsmConstant> constants) {
  using Operand = InlineAsm::Operand;
  AsmRegisters result;
  result.regs.assign(a.operands.size(), NoReg);
  auto refuse = [&](std::string what) {
    result.error = std::move(what);
    return std::move(result);
  };
  auto bit = [](Reg r) { return uint64_t(1) << r; };
  uint64_t reserved = 0;
  // NoReg also if it is one of `taken`.
  auto reserve = [&](const std::string &name, uint64_t taken) {
    const Reg r = info.named(name);
    if (r == NoReg || taken & bit(r))
      return Reg(NoReg);
    reserved |= bit(r);
    return r;
  };
  for (size_t i = 0; i != a.operands.size(); ++i)
    if (const Operand &o = a.operands[i]; o.kind == Operand::Fixed)
      if ((result.regs[i] = reserve(o.name, reserved)) == NoReg)
        return refuse("register '" + o.name + "'");
  const uint64_t of_operands = reserved;
  for (const std::string &name : a.clobbers)
    if (reserve(name, of_operands) == NoReg)
      return refuse("register '" + name + "'");
  // Each operand has a register of its own, so that an early clobber needs nothing.
  auto assign = [&](size_t i) {
    if (!constants.empty() && !constants[i].needsRegister())
      return;
    const Operand::KindTy kind = a.operands[i].kind;
    for (unsigned j = 0; j != (kind == Operand::Vector ? info.num_vectors : info.general.size()); ++j) {
      const Reg r = kind == Operand::Vector ? first_fp_reg + j : info.general[j];
      if (reserved & bit(r) || (kind == Operand::HighByte && !(info.with_high_byte & bit(r))))
        continue;
      reserved |= bit(r);
      result.regs[i] = r;
      return;
    }
    result.error = "more operands than registers";
  };
  for (size_t i = 0; i != a.operands.size(); ++i)
    if (a.operands[i].kind == Operand::HighByte)
      assign(i);
  for (size_t i = 0; i != a.operands.size(); ++i)
    if (const auto k = a.operands[i].kind; k == Operand::General || k == Operand::Vector || k == Operand::Memory)
      assign(i);
  result.clobbered = reserved;
  return result;
}
} // namespace lamvil
