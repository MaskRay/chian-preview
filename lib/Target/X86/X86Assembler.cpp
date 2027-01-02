//===- X86Assembler.cpp - The text of inline assembly ---------------------===//
#include "Target/X86/X86Assembler.h"
#include "Support/Containers.h"
#include <tuple>

namespace lamvil {
// An instruction with a VEX or EVEX prefix. The operands are in the order of AT&T syntax.
struct VexRow {
  std::string_view name;
  // `ext` is the reg field of a shift.
  uint8_t prefix, map, byte, ext;
  enum : uint8_t {
    None,  // no operand
    Load,  // rm, reg
    Store, // reg, memory
    Masks, // mask, reg
    Part,  // memory or, for less than 16 bytes, an xmm register; reg
    // These have three operands.
    Three,   // rm, other, reg
    Compare, // Three, whose result with EVEX is a mask
    Shift,   // immediate, rm, other
    General, // Three with general registers
  } operands;
  enum : uint8_t { VEX = 1, EVEX = 2, Both = 3 } prefixes;
  // EVEX.W
  bool is_wide = false;
  // The bytes that are loaded, or 0 for a whole vector.
  uint8_t size = 0;
};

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
constexpr Prefix prefixes[] = {{"lock", 0xf0},  {"rep", 0xf3},   {"repe", 0xf3}, {"repz", 0xf3},
                               {"repne", 0xf2}, {"repnz", 0xf2}, {"cs", 0x2e},   {"ds", 0x3e}};
// Shifts of a vector by a constant. `ext` is the reg field.
struct VectorShift {
  std::string_view name;
  uint8_t byte, ext;
};
constexpr VectorShift vector_shifts[] = {
    {"psrlw", 0x71, 2}, {"psraw", 0x71, 4}, {"psllw", 0x71, 6}, {"psrld", 0x72, 2},  {"psrad", 0x72, 4},
    {"pslld", 0x72, 6}, {"psrlq", 0x73, 2}, {"psllq", 0x73, 6}, {"psrldq", 0x73, 3}, {"pslldq", 0x73, 7},
};
constexpr std::string_view alu_names[] = {"add", "or", "adc", "sbb", "and", "sub", "xor", "cmp"};
constexpr VexRow vex_rows[] = {
    {"vmovups", 0, 1, 0x10, 0, VexRow::Load, VexRow::Both},
    {"vmovups", 0, 1, 0x11, 0, VexRow::Store, VexRow::Both},
    {"vmovaps", 0, 1, 0x28, 0, VexRow::Load, VexRow::Both},
    {"vmovaps", 0, 1, 0x29, 0, VexRow::Store, VexRow::Both},
    {"vmovapd", 0x66, 1, 0x28, 0, VexRow::Load, VexRow::Both, true},
    {"vmovapd", 0x66, 1, 0x29, 0, VexRow::Store, VexRow::Both, true},
    {"vmovdqu", 0xf3, 1, 0x6f, 0, VexRow::Load, VexRow::VEX},
    {"vmovdqu", 0xf3, 1, 0x7f, 0, VexRow::Store, VexRow::VEX},
    {"vmovdqa", 0x66, 1, 0x6f, 0, VexRow::Load, VexRow::VEX},
    {"vmovdqa", 0x66, 1, 0x7f, 0, VexRow::Store, VexRow::VEX},
    {"vmovdqa64", 0x66, 1, 0x6f, 0, VexRow::Load, VexRow::EVEX, true},
    {"vmovdqa64", 0x66, 1, 0x7f, 0, VexRow::Store, VexRow::EVEX, true},
    {"vmovntdq", 0x66, 1, 0xe7, 0, VexRow::Store, VexRow::Both},
    {"vmovntdqa", 0x66, 2, 0x2a, 0, VexRow::Load, VexRow::Both},
    {"vxorps", 0, 1, 0x57, 0, VexRow::Three, VexRow::Both},
    {"vpxor", 0x66, 1, 0xef, 0, VexRow::Three, VexRow::VEX},
    {"vpxorq", 0x66, 1, 0xef, 0, VexRow::Three, VexRow::EVEX, true},
    {"vpand", 0x66, 1, 0xdb, 0, VexRow::Three, VexRow::VEX},
    {"vpandq", 0x66, 1, 0xdb, 0, VexRow::Three, VexRow::EVEX, true},
    {"vpor", 0x66, 1, 0xeb, 0, VexRow::Three, VexRow::VEX},
    {"vpaddb", 0x66, 1, 0xfc, 0, VexRow::Three, VexRow::Both},
    {"vpshufb", 0x66, 2, 0x00, 0, VexRow::Three, VexRow::Both},
    {"vpcmpgtb", 0x66, 1, 0x64, 0, VexRow::Compare, VexRow::Both},
    {"vpcmpeqb", 0x66, 1, 0x74, 0, VexRow::Compare, VexRow::Both},
    {"vptest", 0x66, 2, 0x17, 0, VexRow::Load, VexRow::VEX},
    {"vpsraw", 0x66, 1, 0x71, 4, VexRow::Shift, VexRow::Both},
    {"vpsrlw", 0x66, 1, 0x71, 2, VexRow::Shift, VexRow::Both},
    {"vpsllw", 0x66, 1, 0x71, 6, VexRow::Shift, VexRow::Both},
    {"vpmovm2b", 0xf3, 2, 0x28, 0, VexRow::Masks, VexRow::EVEX},
    {"vpbroadcastb", 0x66, 2, 0x78, 0, VexRow::Part, VexRow::Both, false, 1},
    {"vbroadcasti128", 0x66, 2, 0x5a, 0, VexRow::Part, VexRow::VEX, false, 16},
    {"vbroadcasti64x2", 0x66, 2, 0x5a, 0, VexRow::Part, VexRow::EVEX, true, 16},
    {"vzeroupper", 0, 1, 0x77, 0, VexRow::None, VexRow::VEX},
    {"mulx", 0xf2, 2, 0xf6, 0, VexRow::General, VexRow::VEX},
    {"andn", 0, 2, 0xf2, 0, VexRow::General, VexRow::VEX},
    {"pdep", 0xf2, 2, 0xf5, 0, VexRow::General, VexRow::VEX},
    {"pext", 0xf3, 2, 0xf5, 0, VexRow::General, VexRow::VEX},
};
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
  if (name.size() > 3 && name.substr(1, 2) == "mm" && name[0] >= 'x') {
    if (unsigned n = number(name.substr(3)); n < 32) {
      AsmArgument a = make(XMM0 + n, 16 << (name[0] - 'x'));
      if (n >= 16 || a.size != 16)
        a.kind = AsmArgument::Vector;
      return a;
    }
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
// Operands of inline assembly
//===----------------------------------------------------------------------===//

static std::string nameOf(const AsmArgument &a) {
  if (isXMM(a.reg))
    return "xmm" + std::to_string(a.reg - XMM0);
  static constexpr std::string_view names[] = {"ax", "cx", "dx", "bx", "sp", "bp", "si", "di"};
  if (a.reg >= R8)
    return "r" + std::to_string(a.reg) + (a.size == 1 ? "b" : a.size == 2 ? "w" : a.size == 4 ? "d" : "");
  if (a.is_high)
    return {names[a.reg - 4][0], 'h'};
  const std::string name(names[a.reg]);
  if (a.size == 1)
    return a.reg < RSP ? std::string{name[0], 'l'} : name + "l";
  return a.size == 2 ? name : (a.size == 4 ? "e" : "r") + name;
}

// Of an address without a symbol: 8(%rax,%rcx,4). `has_offset`: also write an offset of 0, as 4+%0 needs one.
static std::string textOf(const Mem &mem, bool has_offset) {
  auto name = [](Reg r) { return r == NoReg ? "" : "%" + nameOf({.size = 8, .reg = r}); };
  return (mem.disp || has_offset ? std::to_string(mem.disp) : "") + "(" + name(mem.base) +
         (mem.index == NoReg ? "" : "," + name(mem.index) + "," + std::to_string(mem.scale)) + ")";
}

std::string expandOperands(std::string_view text, std::span<const AsmArgument> operands, std::string &error) {
  using enum AsmArgument::KindTy;
  std::string s;
  for (size_t at = 0; at < text.size(); ++at) {
    if (text[at] != '%') {
      s += text[at];
      continue;
    }
    auto next = [&] { return at + 1 < text.size() ? text[at + 1] : '\0'; };
    if (next() == '%') {
      s += '%', ++at;
      continue;
    }
    const char modifier = isalpha(uint8_t(next())) ? text[++at] : '\0';
    size_t i = 0;
    const size_t begin = at;
    while (isDigit(next()) && i < operands.size())
      i = 10 * i + (text[++at] - '0');
    if (at == begin || i >= operands.size())
      return error = "reference to an operand", s;
    AsmArgument a = operands[i];
    const unsigned size = modifier == 'k' ? 4 : sizeOfSuffix(modifier);
    bool is_valid = !modifier || size;
    if (a.kind == Register) {
      if (isXMM(a.reg))
        is_valid = !modifier;
      else if (size)
        a.size = size;
      else if (modifier == 'h' && a.reg < RSP)
        a.size = 1, a.is_high = true, a.reg += 4, is_valid = true;
      else if (modifier == 'a')
        a.size = 8, is_valid = true;
      s += modifier == 'a' ? "(%" + nameOf(a) + ")" : "%" + nameOf(a);
    } else if (a.kind == Memory) {
      is_valid = !modifier;
      s += a.symbol == ~0u
               ? textOf(a.mem, s.ends_with('+'))
               : '\1' + std::to_string(a.symbol) + '\1' + (a.value ? "+" + std::to_string(a.value) : "") + "(%rip)";
    } else if (a.kind == Immediate) {
      const bool has_symbol = a.symbol != ~0u;
      const bool is_bare = modifier && strchr("cPpna", modifier);
      is_valid |= is_bare && !(modifier == 'n' && has_symbol);
      if (modifier == 'n')
        a.value = -uint64_t(a.value);
      // The instruction takes the lower bits: andb %b1, %0 with ~128
      if (size && !has_symbol)
        a.value = signExtend(a.value, 8 * size);
      if (!is_bare)
        s += '$';
      if (has_symbol)
        s += '\1' + std::to_string(a.symbol) + '\1';
      if (!has_symbol || a.value)
        s += (has_symbol ? "+" : "") + std::to_string(a.value);
      if (modifier == 'a' && has_symbol)
        s += "(%rip)";
    } else {
      is_valid = false;
    }
    if (!is_valid)
      return error = modifier ? std::string("modifier '") + modifier + "' of an operand" : "reference to an operand", s;
  }
  return s;
}

//===----------------------------------------------------------------------===//
// Reading
//===----------------------------------------------------------------------===//

int64_t Assembler::constantOperand() { return failHere("expression"), 0; }

AsmArgument Assembler::reference() {
  accept('%');
  std::string name(word());
  // %RAX
  for (char &c : name)
    c = tolower(uint8_t(c));
  AsmArgument a = registerNamed(name);
  if (a.kind != AsmArgument::None)
    return a;
  static constexpr std::string_view segments[] = {"es", "cs", "ss", "ds", "fs", "gs"};
  for (uint8_t i = 0; i != std::size(segments); ++i)
    if (name == segments[i])
      return a.kind = AsmArgument::Segment, a.reg = i, a;
  if (name.size() == 3 && name.starts_with("mm") && name[2] >= '0' && name[2] < '8')
    return a.kind = AsmArgument::MMX, a.reg = name[2] - '0', a;
  if (name.size() == 2 && name[0] == 'k' && name[1] >= '0' && name[1] < '8')
    return a.kind = AsmArgument::Mask, a.reg = name[1] - '0', a;
  const bool is_control = name.starts_with("cr");
  if ((is_control || name.starts_with("db") || name.starts_with("dr")) && name.size() == 3 && isDigit(name[2]))
    return a.kind = is_control ? AsmArgument::Control : AsmArgument::Debug, a.reg = name[2] - '0', a;
  fail("register '" + name + "'");
  return a;
}

// Reads DISPLACEMENT(BASE, INDEX, SCALE).
Mem Assembler::address() {
  Mem mem;
  auto at_registers = [&] {
    skipSpace();
    size_t i = at;
    if (peek() != '(')
      return false;
    while (++i < text.size() && (text[i] == ' ' || text[i] == '\t'))
      ;
    return i < text.size() && (text[i] == '%' || text[i] == ',');
  };
  if (!at_registers()) {
    const AsmValue v = value();
    mem.disp = v.number;
    if (v.minus)
      failHere("address");
    else if (!v.isNumber())
      std::tie(mem.symbol, mem.disp) = target(v), mem.reloc = Reloc::Abs32S;
    if (accept('@')) {
      if (word() != "tpoff" || v.isNumber())
        failHere("address");
      mem.reloc = Reloc::TPOFF32;
    }
  }
  if (at_registers()) {
    accept('(');
    auto address_register = [&](Reg &r) {
      skipSpace();
      if (peek() != '%')
        return;
      if (text.substr(at).starts_with("%rip"))
        r = RIP, at += 4;
      else if (const AsmArgument reg = reference();
               reg.kind != AsmArgument::Register || reg.size != 8 || isXMM(reg.reg))
        failHere("address");
      else
        r = reg.reg;
      skipSpace();
    };
    address_register(mem.base);
    if (accept(',')) {
      address_register(mem.index);
      if (accept(','))
        mem.scale = expression();
    }
    if (!accept(')') || !std::has_single_bit(mem.scale) || mem.scale > 8 || mem.index == RSP || mem.index == RIP)
      failHere("address");
    if (mem.base == RIP && (mem.reloc == Reloc::TPOFF32 || mem.index != NoReg))
      failHere("address");
    // A number is the distance itself.
    if (mem.base == RIP && mem.reloc != Reloc::None)
      mem.reloc = Reloc::PC32;
  }
  if (mem.disp != int32_t(mem.disp))
    failHere("address");
  return mem;
}

AsmArgument Assembler::argument() {
  using enum AsmArgument::KindTy;
  AsmArgument a;
  const bool is_indirect = accept('*');
  if (accept('$')) {
    a.kind = Immediate;
    const AsmValue v = value();
    if (v.minus)
      failHere("difference as an operand");
    else if (!v.isNumber())
      std::tie(a.symbol, a.value) = target(v);
    else
      a.value = v.number;
    return a;
  }
  // The port of in and out: inl (%dx), %eax
  if (!is_indirect && text.substr(at).starts_with("(%dx)"))
    return at += strlen("(%dx)"), registerNamed("dx");
  // The segment is a prefix of the instruction.
  const std::string_view segment = text.substr(at, 4);
  if (segment == "%fs:" || segment == "%gs:")
    e.imm(segment[1] == 'f' ? 0x64 : 0x65, 1), at += 4;
  else if (peek() == '%')
    return a = reference(), a.is_indirect = is_indirect, a;
  a.kind = Memory, a.is_indirect = is_indirect;
  a.mem = address();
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

  const bool has_imm = f == F::MI || f == F::MI8 || f == F::WMI8 || f == F::MRI8 || f == F::VVI8 || f == F::GVSI8;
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
                       f == F::VG || f == F::GV || f == F::GVS || f == F::GVSI8 || f == F::GX;
  if (args.size() != 1 + has_reg)
    return false;
  const bool reg_is_source =
      f == F::MR || f == F::WMR || f == F::MRI8 || f == F::MRCL || f == F::VVS || f == F::GVS || f == F::GVSI8;
  const AsmArgument &rm = args[has_reg && reg_is_source];
  const AsmArgument reg = has_reg ? args[!reg_is_source] : AsmArgument{};
  const bool reg_is_xmm = f == F::VV || f == F::VVS || f == F::VVI8 || f == F::VG || f == F::GVS || f == F::GVSI8;
  const bool rm_is_xmm = f == F::VV || f == F::VVS || f == F::VVI8 || f == F::GV || f == F::GX;
  if (has_reg && !(reg_is_xmm ? is_xmm(reg) : is_reg(reg)))
    return false;
  if (rm.kind != Memory && !(rm_is_xmm ? is_xmm(rm) : is_reg(rm)))
    return false;
  if ((f == F::MEM || f == F::WMEM || (i.byte == x86::LEA.byte && !i.map)) && rm.kind != Memory)
    return false;
  if (f == F::GX && (rm.kind == Memory || reg.size < 4))
    return false;
  if ((f == F::CTL) != (rm.is_indirect))
    return false;

  const unsigned rm_size = f == F::X8 ? 1 : f == F::X16 ? 2 : f == F::X32 ? 4 : 0;
  if (f == F::MEM || f == F::WMEM || f == F::VV || f == F::VVS || f == F::VVI8 || f == F::GX || f == F::CTL) {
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
    if (!size && (f == F::VG || f == F::GVS || f == F::GVSI8))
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
  if (args.size() == 2 && a.kind == Immediate && a.value == uint8_t(a.value) && last.kind == Register &&
      isXMM(last.reg))
    for (const VectorShift &s : vector_shifts)
      if (name == s.name) {
        e.raw({F::NONE, 0x66, 1, s.byte, 0}, 0, s.ext, last.reg);
        return e.imm(a.value, 1), true;
      }
  const bool is_reg = last.kind == Register && !isXMM(last.reg) && (!size || size == last.size);
  // movImm clears a register with an instruction that changes the flags.
  if ((name == "mov" || name == "movabs") && args.size() == 2 && a.kind == Immediate && is_reg && a.value) {
    // Also ~N for a large N, whose upper bits are set.
    if (last.size == 4 && (fitsImm(a.value, 4, false) || a.value >> 32 == -1))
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

// Instructions for operating systems that have operands.
bool Assembler::encodeSystem(std::string_view name, unsigned size, std::span<const AsmArgument> args) {
  using enum AsmArgument::KindTy;
  using F = X86Form;
  if (args.empty())
    return false;
  // The register that in and out read or write can be left out: inl %dx
  if (args.size() == 1 && (name == "in" || name == "out") && size) {
    AsmArgument value;
    value.kind = Register, value.reg = RAX, value.size = size;
    const AsmArgument both[] = {name == "in" ? args[0] : value, name == "in" ? value : args[0]};
    return encodeSystem(name, size, both);
  }
  const AsmArgument &a = args[0], &b = args.back();
  auto is_general = [](const AsmArgument &x) { return x.kind == Register && !isXMM(x.reg); };
  auto emit = [&](const X86Inst &i, unsigned size, Reg reg, const AsmArgument &rm) {
    rm.kind == Memory ? e.inst(i, size, reg, rm.mem) : e.inst(i, size, reg, rm.reg);
    return true;
  };
  if (args.size() == 2) {
    if (name == "mov" && is_general(b) && b.size == 8 && (a.kind == Control || a.kind == Debug))
      return e.raw({F::NONE, 0, 1, uint8_t(a.kind == Control ? 0x20 : 0x21), 0}, 0, a.reg, b.reg), true;
    if (name == "mov" && is_general(a) && a.size == 8 && (b.kind == Control || b.kind == Debug))
      return e.raw({F::NONE, 0, 1, uint8_t(b.kind == Control ? 0x22 : 0x23), 0}, 0, b.reg, a.reg), true;
    if (name == "movq" && ((a.kind == MMX && b.kind == Memory) || (a.kind == Memory && b.kind == MMX)))
      return a.kind == MMX ? emit({F::MEM, 0, 1, 0x7f, 0}, 8, a.reg, b) : emit({F::MEM, 0, 1, 0x6f, 0}, 8, b.reg, a);
    // Only the size of a register that is written matters.
    if (name == "mov" && a.kind == Segment && (b.kind == Memory || (is_general(b) && b.size > 1)))
      return emit({F::WRM, 0, 0, 0x8c, a.reg}, b.kind == Memory ? 4 : b.size, NoReg, b);
    if (name == "mov" && b.kind == Segment && (a.kind == Memory || (is_general(a) && a.size > 1)))
      return emit({F::WRM, 0, 0, 0x8e, b.reg}, 4, NoReg, a);
    if ((name == "lar" || name == "lsl") && is_general(b) && b.size > 1 && (a.kind == Memory || is_general(a)))
      return emit({F::WRM, 0, 1, uint8_t(name == "lar" ? 2 : 3), 0}, b.size, b.reg, a);
    if (name == "movnti" && is_general(a) && a.size >= 4 && b.kind == Memory && (!size || size == a.size))
      return emit({F::WRM, 0, 1, 0xc3, 0}, a.size, a.reg, b);
    if ((name == "invept" || name == "invvpid" || name == "invpcid") && a.kind == Memory && is_general(b) &&
        b.size == 8)
      return emit({F::MEM, 0x66, 2,
                   uint8_t(name == "invept"    ? 0x80
                           : name == "invvpid" ? 0x81
                                               : 0x82),
                   0},
                  8, b.reg, a);
    // The field of the control structure is in `field`.
    if (const bool reads = name == "vmread"; reads || name == "vmwrite") {
      const AsmArgument &field = reads ? a : b, &value = reads ? b : a;
      if (!is_general(field) || field.size != 8 || !(value.kind == Memory || (is_general(value) && value.size == 8)))
        return false;
      return emit({F::WRM, 0, 1, uint8_t(reads ? 0x78 : 0x79), 0}, 4, field.reg, value);
    }
    if ((name == "wrssq" || name == "wrussq") && is_general(a) && a.size == 8 && b.kind == Memory)
      return emit(name == "wrssq" ? X86Inst{F::WRM, 0, 2, 0xf6, 0} : X86Inst{F::WRM, 0x66, 2, 0xf5, 0}, 8, a.reg, b);
    if ((name == "adcx" || name == "adox") && is_general(b) && b.size >= 4 && (!size || size == b.size) &&
        (a.kind == Memory || (is_general(a) && a.size == b.size)))
      return emit({F::WRM, uint8_t(name == "adcx" ? 0x66 : 0xf3), 2, 0xf6, 0}, b.size, b.reg, a);
    if (name == "movntdq" && a.kind == Register && isXMM(a.reg) && b.kind == Memory)
      return emit({F::MEM, 0x66, 1, 0xe7, 0}, 4, a.reg, b);
    if (name == "movntdqa" && a.kind == Memory && b.kind == Register && isXMM(b.reg))
      return emit({F::MEM, 0x66, 2, 0x2a, 0}, 8, b.reg, a);
    if (name == "crc32" && size && is_general(b) && b.size == std::max(size, 4u) &&
        (a.kind == Memory || (is_general(a) && a.size == size && !a.is_high)))
      return emit({F::RM, 0xf2, 2, 0xf1, 0}, size, b.reg, a);
    const bool is_in = name == "in";
    if (!is_in && name != "out")
      return false;
    const AsmArgument &port = is_in ? a : b, &value = is_in ? b : a;
    const bool has_number = port.kind == Immediate && port.symbol == ~0u && port.value == uint8_t(port.value);
    if (!is_general(value) || value.reg != RAX || value.is_high || value.size == 8 || (size && size != value.size) ||
        !(has_number || (is_general(port) && port.reg == RDX && port.size == 2)))
      return false;
    if (value.size == 2)
      e.imm(0x66, 1);
    e.imm((has_number ? 0xe4 : 0xec) | (is_in ? 0 : 2) | (value.size != 1), 1);
    if (has_number)
      e.imm(port.value, 1);
    return true;
  }
  if (args.size() != 1)
    return false;
  if ((name == "ljmp" || name == "lcall") && a.is_indirect && a.kind == Memory && size != 1)
    return emit({F::WRM, 0, 0, 0xff, uint8_t(name == "ljmp" ? 5 : 3)}, size ? size : 4, NoReg, a);
  struct Unary {
    std::string_view name;
    uint8_t prefix, byte, ext;
    enum { Sized, Long, Word, Store } kind;
  };
  // Sized: a register of 2 to 8 bytes. Long: of 4 or 8. Word: 2 bytes, also in memory. Store: a register of 2 to 8
  // bytes, or 2 bytes in memory.
  static constexpr Unary unary[] = {
      {"rdrand", 0, 0xc7, 6, Unary::Sized},     {"rdseed", 0, 0xc7, 7, Unary::Sized},
      {"rdfsbase", 0xf3, 0xae, 0, Unary::Long}, {"rdgsbase", 0xf3, 0xae, 1, Unary::Long},
      {"wrfsbase", 0xf3, 0xae, 2, Unary::Long}, {"wrgsbase", 0xf3, 0xae, 3, Unary::Long},
      {"lldt", 0, 0, 2, Unary::Word},           {"ltr", 0, 0, 3, Unary::Word},
      {"verr", 0, 0, 4, Unary::Word},           {"verw", 0, 0, 5, Unary::Word},
      {"sldt", 0, 0, 0, Unary::Store},          {"str", 0, 0, 1, Unary::Store},
  };
  for (const Unary &u : unary) {
    if (name != u.name)
      continue;
    const bool is_memory = a.kind == Memory, is_word = u.kind == Unary::Word;
    if (is_memory ? !is_word && u.kind != Unary::Store
                  : !is_general(a) || (size && size != a.size) || (is_word ? a.size != 2 : a.size < 2) ||
                        (u.kind == Unary::Long && a.size == 2))
      return false;
    return emit({F::WRM, u.prefix, 1, u.byte, u.ext}, is_memory || is_word ? 4 : a.size, NoReg, a);
  }
  // Has no REX.W for its 64 bits.
  if (name == "rdpid" && is_general(a) && a.size == 8)
    return emit({F::WRM, 0xf3, 1, 0xc7, 7}, 4, NoReg, a);
  return false;
}

// Whether the operands are those of the row.
bool Assembler::encodeVex(const VexRow &r, unsigned size, std::span<const AsmArgument> args) {
  using enum AsmArgument::KindTy;
  if (r.operands == VexRow::None)
    return args.empty() && !size && (e.imm(0x77f8c5, 3), true);
  const bool is_shift = r.operands == VexRow::Shift, has_three = r.operands >= VexRow::Three;
  if (args.size() != (has_three ? 3 : 2) || std::ranges::any_of(args, &AsmArgument::is_indirect))
    return false;
  const AsmArgument &last = args.back();
  const AsmArgument &rm = r.operands == VexRow::Store ? last : args[is_shift];
  VexFields v{.prefix = r.prefix, .map = r.map, .byte = r.byte};
  auto emit = [&] {
    rm.kind == Memory ? e.vex(v, rm.mem, is_shift) : e.vex(v, rm.reg >= XMM0 ? rm.reg - XMM0 : rm.reg);
    return true;
  };
  if (r.operands == VexRow::General) {
    auto fits = [&](const AsmArgument &a) { return a.kind == Register && !isXMM(a.reg) && a.size == last.size; };
    if (!fits(last) || last.size < 4 || (size && size != last.size) || !fits(args[1]) ||
        !(rm.kind == Memory || fits(rm)))
      return false;
    v.is_wide = last.size == 8, v.reg = last.reg, v.other = args[1].reg;
    return emit();
  }

  // The operand that gives the size of the vectors.
  const AsmArgument &vector = r.operands == VexRow::Store ? args[0] : r.operands == VexRow::Compare ? args[1] : last;
  auto is_vector = [](const AsmArgument &a, unsigned bytes) {
    return (a.kind == Vector || (a.kind == Register && isXMM(a.reg))) && a.size == bytes;
  };
  const unsigned bytes = vector.size;
  if (size || bytes < 16 || !is_vector(vector, bytes))
    return false;
  v.is_evex = r.prefixes == VexRow::EVEX || bytes == 64 || last.kind == Mask ||
              std::ranges::any_of(args, [](const AsmArgument &a) { return a.kind == Vector && a.reg >= XMM0 + 16; });
  if (!(r.prefixes & (v.is_evex ? VexRow::EVEX : VexRow::VEX)))
    return false;
  if (rm.kind == Memory) {
    if (is_shift && !v.is_evex)
      return false;
  } else if (r.operands == VexRow::Store || (r.operands == VexRow::Part && r.size == 16) ||
             !(r.operands == VexRow::Masks ? rm.kind == Mask
                                           : is_vector(rm, r.operands == VexRow::Part ? 16 : bytes))) {
    return false;
  }
  if (r.size == 16 && bytes == 16)
    return false;
  if (is_shift) {
    if (args[0].kind != Immediate || args[0].symbol != ~0u || args[0].value != uint8_t(args[0].value))
      return false;
    v.reg = r.ext, v.other = last.reg - XMM0;
  } else {
    const AsmArgument &reg = r.operands == VexRow::Store ? args[0] : last;
    const bool is_mask = r.operands == VexRow::Compare && v.is_evex;
    if (is_mask ? reg.kind != Mask : !is_vector(reg, bytes))
      return false;
    v.reg = is_mask ? reg.reg : reg.reg - XMM0;
    if (has_three) {
      if (!is_vector(args[1], bytes))
        return false;
      v.other = args[1].reg - XMM0;
    }
  }
  v.length = std::countr_zero(bytes) - 4, v.is_wide = v.is_evex && r.is_wide,
  v.scale = std::countr_zero(r.size ? r.size : bytes);
  emit();
  if (is_shift)
    e.imm(args[0].value, 1);
  return true;
}

// The table has operands in the names of x87 instructions.
bool Assembler::encodeWithStack(std::string_view name) {
  auto without_spaces = [](std::string_view s) {
    std::string r;
    for (const char c : s)
      if (c != ' ' && c != '\t')
        r += c;
    return r;
  };
  for (const Row &r : rows) {
    const size_t space = r.name.find(' ');
    if (space == r.name.npos || r.name.substr(0, space) != name)
      continue;
    const size_t begin = at;
    while (!atEnd())
      ++at;
    if (without_spaces(text.substr(begin, at - begin)) == without_spaces(r.name.substr(space)))
      return e.inst(r.inst), true;
    at = begin;
  }
  return false;
}

bool Assembler::encodeNamed(std::string_view name, unsigned size, std::span<const AsmArgument> args) {
  if (name == "sal")
    name = "shl";
  if (encodeSpecial(name, size, args) || encodeSystem(name, size, args))
    return true;
  for (const Row &r : rows)
    if (r.name == name && encode(r.inst, size, args))
      return true;
  for (const VexRow &r : vex_rows)
    if (r.name == name && encodeVex(r, size, args))
      return true;
  return name == "movabs" && encodeNamed("mov", 8, args);
}

//===----------------------------------------------------------------------===//
// Statements
//===----------------------------------------------------------------------===//

// Reads the target of a call or jump. The linker makes a PLT entry for a function also without @PLT.
AsmValue Assembler::function() {
  const AsmValue v = value();
  if (text.substr(std::min(at, text.size())).starts_with("@PLT"))
    at += 4;
  if (v.minus || v.isNumber())
    fail("target of a jump");
  return v;
}

// Appends the 32 bits at the end of a jump that reach `v`.
void Assembler::relativeTo(const AsmValue &v) {
  if (const std::optional<int64_t> d = distance(v, e.offset() + 4))
    return e.imm(*d, 4);
  const auto [symbol, offset] = target(v);
  e.fixups.push({e.offset(), symbol, offset - 4, v.symbol != ~0u ? Reloc::PLT32 : Reloc::PC32});
  e.imm(0, 4);
}

void Assembler::instruction(std::string_view name) {
  // With or without a separator before the instruction.
  for (const Prefix &p : prefixes)
    if (name == p.name)
      return e.imm(p.byte, 1), statement();
  const bool is_call = name == "call" || name == "callq";
  const int cc = name[0] == 'j' ? conditionNamed(name.substr(1)) : -1;
  if ((is_call || cc >= 0 || name == "jmp") && peek() != '*') {
    const AsmValue v = function();
    if (!error.empty())
      return;
    cc >= 0 ? e.imm(0x800f | cc << 8, 2) : e.imm(is_call ? 0xe8 : 0xe9, 1);
    return relativeTo(v);
  }
  if (encodeWithStack(name))
    return;
  SmallVector<AsmArgument, 4> args;
  while (error.empty() && !atEnd()) {
    args.push_back(argument());
    skipSpace();
    if (!accept(','))
      break;
    skipSpace();
  }
  if (!error.empty())
    return;
  // An address is encoded as a number of 32 bits, and a relocation replaces it.
  constexpr int64_t placeholder = 0x7fffffff;
  AsmArgument address;
  if (!args.empty() && args[0].kind == AsmArgument::Immediate && args[0].symbol != ~0u)
    address = args[0], args[0].value = placeholder;
  const unsigned size = sizeOfSuffix(name.back());
  // Between a general and an xmm register, movq has the name of movd.
  if (!encodeNamed(name, 0, args) && !(size && encodeNamed(name.substr(0, name.size() - 1), size, args)) &&
      !(name == "movq" && encodeNamed("movd", 8, args)) && !(name == "pextrq" && encodeNamed("pextrd", 8, args)))
    return fail("instruction '" + std::string(name) + "'");
  if (address.kind == AsmArgument::None)
    return;
  uint8_t *const number = e.code.end() - 4;
  if (memcmp(number, &placeholder, 4))
    return fail("address as an operand of '" + std::string(name) + "'");
  memset(number, 0, 4);
  const bool is_unsigned = size == 4 || (args.size() == 2 && args[1].size == 4);
  e.fixups.push({e.offset() - 4, address.symbol, address.value, is_unsigned ? Reloc::Abs32 : Reloc::Abs32S});
}
} // namespace lamvil
