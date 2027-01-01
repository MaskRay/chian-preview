//===- AsmReader.cpp - What inline assembly of all targets shares ---------===//
#include "CodeGen/AsmReader.h"

namespace lamvil {
bool AsmReader::accept(char c) {
  if (at == text.size() || text[at] != c)
    return false;
  ++at;
  return true;
}

void AsmReader::skipSpace() {
  for (;;) {
    while (peek() == ' ' || peek() == '\t')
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

int64_t AsmReader::expression() {
  uint64_t sum = 0;
  for (bool is_negative = false;;) {
    skipSpace();
    bool is_inverted = false;
    for (;; ++at)
      if (peek() == '-')
        is_negative = !is_negative;
      else if (peek() == '~' && !is_inverted)
        is_inverted = true;
      else
        break;
    uint64_t v = 0;
    if (accept('(')) {
      v = expression();
      if (!accept(')'))
        fail("expression");
    } else if (peek() == '%') {
      v = constantOperand();
    } else {
      const std::string digits(word());
      char *end;
      v = strtoull(digits.c_str(), &end, 0);
      if (digits.empty() || *end)
        fail("expression");
    }
    v = is_inverted ? ~v : v;
    sum += is_negative ? -v : v;
    skipSpace();
    if ((peek() != '+' && peek() != '-') || !error.empty())
      return sum;
    is_negative = text[at++] == '-';
  }
}

uint32_t AsmReader::symbol(std::string_view name) {
  if (file && !name.empty())
    return file->symbol(name);
  for (uint32_t i = 0; i != m.symbols.size(); ++i)
    if (m.symbols[i].name == name)
      return i;
  fail("symbol '" + std::string(name) + "'");
  return 0;
}

static bool isLabelNumber(std::string_view s) {
  return !s.empty() && s.size() <= 7 && s.find_first_not_of("0123456789") == s.npos;
}

void AsmReader::defineLabel(unsigned number) {
  for (size_t i = 0; i != jumps.size();) {
    if (jumps[i].number != number) {
      ++i;
      continue;
    }
    resolve(jumps[i].offset, out.offset());
    jumps[i] = jumps.back();
    jumps.pop();
  }
  labels.push({number, out.offset()});
}

std::optional<uint32_t> AsmReader::target(std::string_view label, uint32_t jump) {
  const char direction = label.empty() ? '\0' : label.back();
  if ((direction != 'f' && direction != 'b') || !isLabelNumber(label.substr(0, label.size() - 1))) {
    fail("jump to '" + std::string(label) + "'");
    return std::nullopt;
  }
  const unsigned number = atoi(std::string(label).c_str());
  if (direction == 'f') {
    jumps.push({number, jump});
    return std::nullopt;
  }
  for (size_t i = labels.size(); i--;)
    if (labels[i].number == number)
      return labels[i].offset;
  fail("label");
  return std::nullopt;
}

void AsmReader::forgetLabels() {
  if (!jumps.empty())
    fail("label");
  labels.clear();
}

void AsmReader::directive(std::string_view name) {
  if (file && file->directive(*this, name))
    return;
  // Alignment is only for speed.
  if (name == ".align" || name == ".p2align" || name == ".balign") {
    while (!atEnd())
      ++at;
    return;
  }
  const unsigned size = name == ".byte"                                           ? 1
                        : name == ".word" && m.target.isAArch64()                 ? 4
                        : name == ".word" || name == ".short" || name == ".value" ? 2
                        : name == ".long" || name == ".int"                       ? 4
                        : name == ".quad"                                         ? 8
                                                                                  : 0;
  if (!size)
    return fail("directive '" + std::string(name) + "'");
  do {
    const int64_t v = expression();
    memcpy(&out.code[out.code.extend(size)], &v, size);
  } while (accept(','));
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
    if (isLabelNumber(name))
      defineLabel(atoi(std::string(name).c_str()));
    else if (file)
      file->defineLabel(*this, name);
    else
      return fail("label '" + std::string(name) + "'");
    return statement();
  }
  skipSpace();
  name[0] == '.' ? directive(name) : instruction(name);
}

std::string AsmReader::run() {
  while (error.empty() && at < text.size()) {
    statement();
    skipSpace();
    if (atComment())
      at = std::min(text.find('\n', at), text.size());
    if (at < text.size() && !accept('\n') && !accept(';'))
      fail("text");
  }
  forgetLabels();
  if (file && error.empty())
    file->finish(*this);
  return error;
}

AsmRegisters assignAsmRegisters(const InlineAsm &a, const AsmRegisterInfo &info) {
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
  for (uint64_t r = reserved & info.callee_saved; r; r &= r - 1)
    result.saved.push(std::countr_zero(r));
  if (8 * result.saved.size() > a.save_size)
    result.error = "more registers to save than places";
  result.clobbered = reserved & ~info.callee_saved;
  return result;
}

unsigned asmOperandSize(const InlineAsm &a, size_t i) {
  unsigned size = a.operands[i].size;
  for (const InlineAsm::Operand &o : a.operands)
    if (o.kind == InlineAsm::Operand::Tied && size_t(o.value) == i)
      size = std::max(size, o.size);
  return size;
}
} // namespace lamvil
