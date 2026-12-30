//===- X86Assembler.cpp - The text of inline assembly ---------------------===//
#include "Target/X86/X86Assembler.h"

namespace lamvil {
namespace {
struct Row {
  std::string_view name;
  X86Inst inst;
};
constexpr Row rows[] = {
#define INST(Name, Text, Form, Prefix, Map, Byte, Ext) {Text, x86::Name},
#include "Target/X86/X86Insts.def"
};
struct Prefix {
  std::string_view name;
  uint8_t byte;
};
constexpr Prefix prefixes[] = {{"lock", 0xf0}, {"rep", 0xf3},   {"repe", 0xf3},
                               {"repz", 0xf3}, {"repne", 0xf2}, {"repnz", 0xf2}};
constexpr std::string_view alu_names[] = {"add", "or", "adc", "sbb", "and", "sub", "xor", "cmp"};
struct Condition {
  std::string_view name;
  CC cc;
};
constexpr Condition conditions[] = {
    {"o", CC::O},   {"no", CC::NO}, {"b", CC::B},   {"c", CC::B},   {"nae", CC::B}, {"ae", CC::AE},
    {"nb", CC::AE}, {"nc", CC::AE}, {"e", CC::E},   {"z", CC::E},   {"ne", CC::NE}, {"nz", CC::NE},
    {"be", CC::BE}, {"na", CC::BE}, {"a", CC::A},   {"nbe", CC::A}, {"s", CC::S},   {"ns", CC::NS},
    {"p", CC::P},   {"pe", CC::P},  {"np", CC::NP}, {"po", CC::NP}, {"l", CC::L},   {"nge", CC::L},
    {"ge", CC::GE}, {"nl", CC::GE}, {"le", CC::LE}, {"ng", CC::LE}, {"g", CC::G},   {"nle", CC::G},
};
} // namespace

static unsigned sizeOfSuffix(char c) { return c == 'b' ? 1 : c == 'w' ? 2 : c == 'l' ? 4 : c == 'q' ? 8 : 0; }
static bool isDigit(char c) { return c >= '0' && c <= '9'; }

int conditionNamed(std::string_view name) {
  for (const Condition &c : conditions)
    if (c.name == name)
      return int(c.cc);
  return -1;
}

AsmArgument registerNamed(std::string_view name) {
  static constexpr std::string_view names[] = {"ax", "cx", "dx", "bx", "sp", "bp", "si", "di"};
  auto make = [](unsigned reg, unsigned size) {
    AsmArgument a;
    a.kind = AsmArgument::Register, a.reg = reg, a.size = size;
    return a;
  };
  // The number that `s` is, or 99.
  auto number = [](std::string_view s) {
    unsigned v = s.empty() || s.size() > 2 ? 99 : 0;
    for (char c : s)
      v = isDigit(c) && v != 99 ? 10 * v + (c - '0') : 99;
    return v;
  };
  if (name.starts_with("xmm")) {
    if (unsigned n = number(name.substr(3)); n < 16)
      return make(XMM0 + n, 16);
  } else if (name.size() > 1 && name[0] == 'r' && isDigit(name[1])) {
    const unsigned size = sizeOfSuffix(name.back() == 'd' ? 'l' : name.back());
    if (unsigned n = number(name.substr(1, name.size() - 1 - (size != 0))); n >= 8 && n < 16)
      return make(n, size ? size : 8);
  } else {
    const bool is_wide = name.size() == 3 && (name[0] == 'r' || name[0] == 'e');
    for (unsigned i = 0; i != 8; ++i) {
      if (name == names[i] || (is_wide && name.substr(1) == names[i]))
        return make(i, !is_wide ? 2 : name[0] == 'r' ? 8 : 4);
      if (i >= 4 && name.size() == 3 && name.substr(0, 2) == names[i] && name[2] == 'l')
        return make(i, 1);
      if (i < 4 && name.size() == 2 && name[0] == names[i][0] && (name[1] == 'l' || name[1] == 'h')) {
        AsmArgument a = make(name[1] == 'h' ? i + 4 : i, 1);
        a.is_high = name[1] == 'h';
        return a;
      }
    }
  }
  return {};
}

//===----------------------------------------------------------------------===//
// Reading
//===----------------------------------------------------------------------===//

bool Assembler::accept(char c) {
  if (at == text.size() || text[at] != c)
    return false;
  ++at;
  return true;
}

void Assembler::skipSpace() {
  while (peek() == ' ' || peek() == '\t')
    ++at;
}

std::string_view Assembler::word() {
  const size_t begin = at;
  while (isalnum(uint8_t(peek())) || peek() == '_' || peek() == '.')
    ++at;
  return text.substr(begin, at - begin);
}

// A sum of numbers and operands.
int64_t Assembler::expression() {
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
      const AsmArgument a = reference();
      if (a.kind != AsmArgument::Immediate)
        fail("expression");
      v = a.value;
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

// A register, or % with the number of an operand and perhaps a letter that says how to write it.
AsmArgument Assembler::reference() {
  accept('%');
  if (!has_operands || accept('%')) {
    const std::string_view name = word();
    AsmArgument a = registerNamed(name);
    if (a.kind == AsmArgument::None)
      fail("register '" + std::string(name) + "'");
    return a;
  }
  const char modifier = isalpha(uint8_t(peek())) ? text[at++] : '\0';
  size_t i = 0, begin = at;
  while (isDigit(peek()) && i < operands.size())
    i = 10 * i + (text[at++] - '0');
  if (at == begin || i >= operands.size()) {
    fail("reference to an operand");
    return {};
  }
  AsmArgument a = operands[i];
  using enum AsmArgument::KindTy;
  if (a.kind == Register && !isXMM(a.reg)) {
    if (unsigned size = modifier == 'k' ? 4 : sizeOfSuffix(modifier))
      return a.size = size, a;
    if (modifier == 'h' && a.reg < RSP)
      return a.size = 1, a.is_high = true, a.reg += 4, a;
    if (modifier == 'a') {
      a.mem = {.base = a.reg}, a.kind = Memory, a.size = 0;
      return a;
    }
  } else if (a.kind == Immediate) {
    if (modifier == 'c' || modifier == 'P' || modifier == 'p')
      return a;
    if (modifier == 'n')
      return a.value = -a.value, a;
  }
  if (modifier)
    fail(std::string("modifier '") + modifier + "' of an operand");
  return a;
}

uint32_t Assembler::symbol(std::string_view name) {
  for (uint32_t i = 0; i != m.symbols.size(); ++i)
    if (m.symbols[i].name == name)
      return i;
  fail("symbol '" + std::string(name) + "'");
  return 0;
}

AsmArgument Assembler::argument() {
  using enum AsmArgument::KindTy;
  AsmArgument a;
  const bool is_indirect = accept('*');
  if (accept('$')) {
    a.kind = Immediate, a.value = expression();
    return a;
  }
  Mem mem;
  if (const std::string_view fs = has_operands ? "%%fs:" : "%fs:"; text.substr(at).starts_with(fs)) {
    at += fs.size();
    mem.is_fs = true;
  } else if (peek() == '%') {
    a = reference();
    // An operand that is a number can be a displacement.
    if (a.kind != Immediate || peek() != '(') {
      a.is_indirect = is_indirect;
      return a;
    }
    mem.disp = a.value;
  }
  a = {};
  a.kind = Memory, a.is_indirect = is_indirect;
  if (isalpha(uint8_t(peek())) || peek() == '_') {
    mem.symbol = symbol(word());
    if (peek() == '+' || peek() == '-')
      mem.disp = expression();
    const std::string_view rip = has_operands ? "(%%rip)" : "(%rip)";
    if (accept('@') && word() == "tpoff")
      mem.reloc = Reloc::TPOFF32;
    else if (text.substr(at).starts_with(rip))
      at += rip.size(), mem.base = RIP, mem.reloc = Reloc::PC32;
    else
      fail("absolute address");
    a.mem = mem;
    return a;
  }
  if (peek() != '(' && !mem.disp)
    mem.disp = expression();
  if (accept('(')) {
    auto address_register = [&](Reg &r) {
      skipSpace();
      if (peek() != '%')
        return;
      const AsmArgument reg = reference();
      if (reg.kind != Register || reg.size != 8 || isXMM(reg.reg))
        fail("address");
      r = reg.reg;
      skipSpace();
    };
    address_register(mem.base);
    if (accept(',')) {
      address_register(mem.index);
      if (accept(','))
        mem.scale = expression();
    }
    if (!accept(')') || !std::has_single_bit(mem.scale) || mem.scale > 8 || mem.index == RSP)
      fail("address");
  } else if (!mem.is_fs) {
    fail("absolute address");
  }
  if (mem.disp != int32_t(mem.disp))
    fail("address");
  a.mem = mem;
  return a;
}

//===----------------------------------------------------------------------===//
// Instructions
//===----------------------------------------------------------------------===//

static bool fitsImm(int64_t v, unsigned size, bool is_signed) {
  const unsigned bits = 8 * std::min(size, 4u);
  return v >= -(int64_t(1) << (bits - 1)) && v < int64_t(1) << (bits - is_signed);
}

// Whether the operands are those of the form. `size` is that of a suffix, or 0.
bool Assembler::encode(X86Inst i, unsigned size, std::span<const AsmArgument> args) {
  using enum AsmArgument::KindTy;
  using F = X86Form;
  const F f = i.form;
  if (f == F::NONE || f == F::EXT)
    return args.empty() && !size && (e.inst(i), true);
  auto is_reg = [](const AsmArgument &a) { return a.kind == Register && !isXMM(a.reg); };
  auto is_xmm = [](const AsmArgument &a) { return a.kind == Register && isXMM(a.reg); };

  const bool has_imm = f == F::MI || f == F::MI8 || f == F::WMI8 || f == F::MRI8 || f == F::VVI8;
  const bool has_cl = f == F::MCL || f == F::MRCL;
  int64_t imm = 1;
  // Shifts have a form without the count.
  if (has_imm && !(args.size() == 1 && i.byte == x86::SHLi.byte)) {
    if (args.empty() || args[0].kind != Immediate)
      return false;
    imm = args[0].value;
    args = args.subspan(1);
  } else if (has_cl) {
    if (args.empty() || !is_reg(args[0]) || args[0].reg != RCX || args[0].size != 1)
      return false;
    args = args.subspan(1);
  }

  const bool has_reg = f == F::RM || f == F::MR || f == F::WRM || f == F::WMR || f == F::MRI8 || f == F::MRCL ||
                       f == F::X8 || f == F::X16 || f == F::X32 || f == F::VV || f == F::VVS || f == F::VVI8 ||
                       f == F::VG || f == F::GV || f == F::GVS;
  if (args.size() != 1 + has_reg)
    return false;
  const bool reg_is_source = f == F::MR || f == F::WMR || f == F::MRI8 || f == F::MRCL || f == F::VVS || f == F::GVS;
  const AsmArgument &rm = args[has_reg && reg_is_source];
  const AsmArgument reg = has_reg ? args[!reg_is_source] : AsmArgument{};
  const bool reg_is_xmm = f == F::VV || f == F::VVS || f == F::VVI8 || f == F::VG || f == F::GVS;
  const bool rm_is_xmm = f == F::VV || f == F::VVS || f == F::VVI8 || f == F::GV;
  if (has_reg && !(reg_is_xmm ? is_xmm(reg) : is_reg(reg)))
    return false;
  if (rm.kind != Memory && !(rm_is_xmm ? is_xmm(rm) : is_reg(rm)))
    return false;
  if ((f == F::MEM || f == F::WMEM || (i.byte == x86::LEA.byte && !i.map)) && rm.kind != Memory)
    return false;
  if ((f == F::CTL) != (rm.is_indirect))
    return false;

  const unsigned rm_size = f == F::X8 ? 1 : f == F::X16 ? 2 : f == F::X32 ? 4 : 0;
  if (f == F::MEM || f == F::WMEM || f == F::VV || f == F::VVS || f == F::VVI8 || f == F::CTL) {
    if (size && f != F::CTL)
      return false;
    size = 8;
  } else {
    // The registers give or confirm the size.
    for (const AsmArgument *a : {&reg, &rm}) {
      if (!is_reg(*a) || (a == &rm && rm_size))
        continue;
      if (size && a->size != size)
        return false;
      size = a->size;
    }
    if (!size && (f == F::VG || f == F::GVS))
      size = 4;
    if (!size) {
      fail("size of an instruction");
      return true;
    }
    if ((size == 1 && !hasByteSize(f)) || size <= rm_size || (rm_size && is_reg(rm) && rm.size != rm_size))
      return false;
  }
  // 0x83 extends its operand, and so does REX.W.
  if (has_imm && !fitsImm(imm, f == F::MI ? size : 1, f == F::MI ? size == 8 : i.byte == 0x83))
    return false;
  if (reg.is_high || rm.is_high) {
    // With a REX prefix, 4 to 7 are others; only sizes from 4 on have none.
    for (const AsmArgument *a : {&reg, &rm})
      if (is_reg(*a) && !a->is_high && a->size == 1 && a->reg >= RSP)
        return false;
    if (size == 8 || (is_reg(reg) && reg.reg >= R8) ||
        (rm.kind == Memory && ((rm.mem.base >= R8 && rm.mem.base != NoReg && rm.mem.base != RIP) ||
                               (rm.mem.index >= R8 && rm.mem.index != NoReg))))
      return false;
    if (hasByteSize(f)) {
      i.byte &= ~1;
      size = 4;
    }
    i.form = f == F::MI ? F::MI8 : f == F::X8 ? F::X32 : f;
  }
  auto emit = [&](const auto &operand) {
    has_imm ? e.instImm(i, size, reg.reg, operand, imm) : e.inst(i, size, reg.reg, operand);
  };
  rm.kind == Memory ? emit(rm.mem) : emit(rm.reg);
  return true;
}

// What is not a row of the table, or has a shorter form.
bool Assembler::encodeSpecial(std::string_view name, unsigned size, std::span<const AsmArgument> args) {
  using enum AsmArgument::KindTy;
  using F = X86Form;
  for (uint8_t i = 0; i != 8; ++i)
    if (name == alu_names[i]) {
      // al and rax have a shorter form.
      if (args.size() == 2 && args[0].kind == Immediate && args[1].kind == Register && args[1].reg == RAX &&
          (!size || size == args[1].size) && fitsImm(args[0].value, args[1].size, args[1].size == 8))
        return e.aluImm(AluOp(i), args[1].size, RAX, args[0].value), true;
      const uint8_t byte = i << 3;
      const X86Inst forms[] = {{F::MI8, 0, 0, 0x83, i},
                               {F::MI, 0, 0, 0x81, i},
                               {F::MR, 0, 0, uint8_t(byte | 1), 0},
                               {F::RM, 0, 0, uint8_t(byte | 3), 0}};
      const bool is_byte = size == 1 || (args.size() == 2 && args[1].kind == Register && args[1].size == 1);
      for (const X86Inst &inst : std::span(forms).subspan(is_byte))
        if (encode(inst, size, args))
          return true;
      return false;
    }
  if (name.starts_with("cmov"))
    if (int cc = conditionNamed(name.substr(4)); cc >= 0)
      return encode({F::WRM, 0, 1, uint8_t(0x40 | cc), 0}, size, args);
  if (args.empty())
    return false;
  const AsmArgument &a = args[0], &last = args.back();
  if (args.size() == 2 && ((name == "test" && a.kind == Memory && last.kind == Register) ||
                           (name == "xchg" && a.kind == Register && last.kind == Memory))) {
    const AsmArgument swapped[] = {last, a};
    return encodeNamed(name, size, swapped);
  }
  const bool is_reg = last.kind == Register && !isXMM(last.reg) && (!size || size == last.size);
  // movImm clears a register with an instruction that changes the flags.
  if ((name == "mov" || name == "movabs") && args.size() == 2 && a.kind == Immediate && is_reg && a.value) {
    if (last.size == 4 && fitsImm(a.value, 4, false))
      return e.movImm(last.reg, uint32_t(a.value)), true;
    if (last.size == 8 && a.value != int32_t(a.value))
      return e.movImm(last.reg, a.value), true;
  }
  if (name == "imul" && a.kind == Immediate && args.size() > 1 && is_reg && last.size > 1 && args[1].kind == Register &&
      args[1].size == last.size)
    return e.imulImm(last.size, last.reg, args[1].reg, a.value), true;
  if (args.size() != 1)
    return false;
  if (name == "bswap" && is_reg && last.size >= 4)
    return e.bswap(last.size, last.reg), true;
  if (name == "int" && a.kind == Immediate)
    return e.imm(0xcd | a.value << 8, 2), true;
  if (name.starts_with("set"))
    if (int cc = conditionNamed(name.substr(3)); cc >= 0 && !size && (a.kind == Memory || (is_reg && a.size == 1))) {
      const X86Inst inst{a.is_high ? F::X32 : F::X8, 0, 1, uint8_t(0x90 | cc), 0};
      return a.kind == Memory ? e.inst(inst, 4, a.mem) : e.inst(inst, 4, a.reg), true;
    }
  const bool is_push = name == "push";
  if ((!is_push && name != "pop") || (size && size != 8))
    return false;
  if (is_reg && a.size == 8)
    return is_push ? e.push(a.reg) : e.pop(a.reg), true;
  if (a.kind == Memory)
    return e.inst(is_push ? X86Inst{F::CTL, 0, 0, 0xff, 6} : X86Inst{F::CTL, 0, 0, 0x8f, 0}, 8, a.mem), true;
  if (a.kind == Immediate && is_push && a.value == int32_t(a.value))
    return e.imm(0x68 | a.value << 8, 5), true;
  return false;
}

bool Assembler::encodeNamed(std::string_view name, unsigned size, std::span<const AsmArgument> args) {
  if (name == "sal")
    name = "shl";
  if (encodeSpecial(name, size, args))
    return true;
  // The table has operands in the names of x87 instructions.
  for (const Row &r : rows)
    if (r.name.substr(0, r.name.find(' ')) == name && encode(r.inst, size, args))
      return true;
  return name == "movabs" && encodeNamed("mov", 8, args);
}

//===----------------------------------------------------------------------===//
// Statements
//===----------------------------------------------------------------------===//

void Assembler::defineLabel(unsigned number) {
  for (size_t i = 0; i != jumps.size();) {
    if (jumps[i].number != number) {
      ++i;
      continue;
    }
    const uint32_t distance = e.offset() - jumps[i].offset;
    memcpy(&e.code[jumps[i].offset - 4], &distance, 4);
    jumps[i] = jumps.back();
    jumps.pop_back();
  }
  labels.push_back({number, e.offset()});
}

void Assembler::jump(int cc, std::string_view label) {
  const char direction = label.empty() ? '\0' : label.back();
  if ((direction != 'f' && direction != 'b') || label.size() > 8 ||
      label.find_first_not_of("0123456789") != label.size() - 1)
    return fail("jump to '" + std::string(label) + "'");
  const unsigned number = atoi(std::string(label).c_str());
  cc >= 0 ? e.imm(0x800f | cc << 8, 2) : e.imm(0xe9, 1);
  const uint32_t end = e.offset() + 4;
  if (direction == 'f') {
    e.imm(0, 4);
    return jumps.push_back({number, end});
  }
  for (size_t i = labels.size(); i--;)
    if (labels[i].number == number)
      return e.imm(int64_t(labels[i].offset) - end, 4);
  fail("label");
}

void Assembler::directive(std::string_view name) {
  // Alignment is only for speed.
  if (name == ".align" || name == ".p2align" || name == ".balign") {
    while (at < text.size() && peek() != '\n' && peek() != ';')
      ++at;
    return;
  }
  const unsigned size = name == ".byte"                                           ? 1
                        : name == ".word" || name == ".short" || name == ".value" ? 2
                        : name == ".long" || name == ".int"                       ? 4
                        : name == ".quad"                                         ? 8
                                                                                  : 0;
  if (!size)
    return fail("directive '" + std::string(name) + "'");
  do
    e.imm(expression(), size);
  while (accept(','));
}

void Assembler::statement() {
  skipSpace();
  if (peek() == '#') {
    while (at < text.size() && peek() != '\n')
      ++at;
    return;
  }
  const std::string_view name = word();
  if (name.empty())
    return;
  if (accept(':')) {
    if (name.size() > 8 || name.find_first_not_of("0123456789") != name.npos)
      return fail("label '" + std::string(name) + "'");
    defineLabel(atoi(std::string(name).c_str()));
    return statement();
  }
  skipSpace();
  if (name[0] == '.')
    return directive(name);
  // With or without a separator before the instruction.
  for (const Prefix &p : prefixes)
    if (name == p.name)
      return e.imm(p.byte, 1), statement();
  if ((name == "call" || name == "callq") && peek() != '*')
    return e.branch(/*is_call=*/true, symbol(word()));
  if (name[0] == 'j' && peek() != '*')
    if (const int cc = name == "jmp" ? -1 : conditionNamed(name.substr(1)); cc >= 0 || name == "jmp")
      return jump(cc, word());
  std::vector<AsmArgument> args;
  while (error.empty() && at < text.size() && std::string_view("\n;#").find(peek()) == std::string_view::npos) {
    args.push_back(argument());
    skipSpace();
    if (!accept(','))
      break;
    skipSpace();
  }
  if (!error.empty() || encodeNamed(name, 0, args))
    return;
  if (const unsigned size = sizeOfSuffix(name.back()); size && encodeNamed(name.substr(0, name.size() - 1), size, args))
    return;
  // Between a general and an xmm register, movq has the name of movd.
  if (name != "movq" || !encodeNamed("movd", 8, args))
    fail("instruction '" + std::string(name) + "'");
}

std::string Assembler::run() {
  while (error.empty() && at < text.size()) {
    statement();
    skipSpace();
    if (peek() == '#')
      statement();
    if (at < text.size() && !accept('\n') && !accept(';'))
      fail("text");
  }
  if (!jumps.empty())
    fail("label");
  return error;
}
} // namespace lamvil
