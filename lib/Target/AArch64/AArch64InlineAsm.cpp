//===- AArch64InlineAsm.cpp - Registers and code of inline assembly -------===//
#include "Target/AArch64/AArch64InlineAsm.h"

namespace lamvil {
using namespace a64;
using Operand = InlineAsm::Operand;

namespace {
struct Argument {
  enum KindTy : uint8_t {
    None,
    Register,
    // [base, index] or [base, disp]
    Memory,
    Immediate,
    // A shift or an extension with its number and an amount.
    Shift,
    Extension,
    // Another name.
    Name,
  } kind = None;
  // In bytes; 0: only the number is known.
  uint8_t size = 0;
  bool is_sp = false;
  // [base, disp]!
  bool is_updated = false;
  bool has_amount = false;
  Reg reg = NoReg;
  Mem mem{};
  int64_t value = 0;
  std::string_view name;

  bool isGeneral() const { return kind == Register && !isFP(reg) && size; }
  bool isFloat() const { return kind == Register && isFP(reg) && size; }
  uint32_t number() const { return reg & 31; }
};

struct Named {
  std::string_view name;
  uint32_t word;
};
} // namespace

static constexpr Named conditions[] = {{"eq", 0},  {"ne", 1},  {"hs", 2},  {"cs", 2},  {"lo", 3}, {"cc", 3},
                                       {"mi", 4},  {"pl", 5},  {"vs", 6},  {"vc", 7},  {"hi", 8}, {"ls", 9},
                                       {"ge", 10}, {"lt", 11}, {"gt", 12}, {"le", 13}, {"al", 14}};
// rd, rn, rm of one size
static constexpr Named three_registers[] = {{"udiv", UDIV}, {"sdiv", SDIV}, {"lslv", LSLV},      {"lsrv", LSRV},
                                            {"asrv", ASRV}, {"rorv", RORV}, {"mul", 0x1b007c00}, {"mneg", 0x1b00fc00},
                                            {"adc", ADC},   {"adcs", ADCS}, {"sbc", SBC},        {"sbcs", SBCS}};
// rd and ra have 64 bits, rn and rm 32.
static constexpr Named long_products[] = {
    {"smaddl", SMADDL}, {"umaddl", UMADDL}, {"smsubl", 0x9b208000}, {"umsubl", 0x9ba08000}};
static constexpr Named two_registers[] = {{"rbit", RBIT}, {"rev16", 0x5ac00400}, {"clz", CLZ}, {"cls", 0x5ac01400}};
static constexpr Named arithmetic[] = {{"add", ADD}, {"adds", ADDS}, {"sub", SUB}, {"subs", SUBS}};
// Bit 21 inverts rm.
static constexpr Named logical[] = {{"and", AND},        {"orr", ORR}, {"eor", EOR},        {"ands", ANDS},
                                    {"bic", 0x0a200000}, {"orn", ORN}, {"eon", 0x4a200000}, {"bics", 0x6a200000}};
static constexpr Named selects[] = {{"csel", CSEL}, {"csinc", CSINC}, {"csinv", 0x5a800000}, {"csneg", 0x5a800400}};
static constexpr Named shifts[] = {{"lsl", 0}, {"lsr", 1}, {"asr", 2}, {"ror", 3}};
static constexpr Named extensions[] = {{"uxtb", 0}, {"uxth", 1}, {"uxtw", 2}, {"uxtx", 3},
                                       {"sxtb", 4}, {"sxth", 5}, {"sxtw", 6}, {"sxtx", 7}};
static constexpr Named moves[] = {{"movn", 0x12800000}, {"movz", 0x52800000}, {"movk", 0x72800000}};
static constexpr Named checksums[] = {{"crc32b", 0x1ac04000},  {"crc32h", 0x1ac04400},  {"crc32w", 0x1ac04800},
                                      {"crc32x", 0x9ac04c00},  {"crc32cb", 0x1ac05000}, {"crc32ch", 0x1ac05400},
                                      {"crc32cw", 0x1ac05800}, {"crc32cx", 0x9ac05c00}};
static constexpr Named plain[] = {{"nop", 0xd503201f},   {"yield", YIELD},    {"wfe", 0xd503205f},
                                  {"wfi", 0xd503207f},   {"sev", 0xd503209f}, {"sevl", 0xd50320bf},
                                  {"clrex", 0xd5033f5f}, {"isb", 0xd5033fdf}, {"ret", RET}};
static constexpr Named barriers[] = {{"sy", 15}, {"st", 14},   {"ld", 13},   {"ish", 11}, {"ishst", 10}, {"ishld", 9},
                                     {"nsh", 7}, {"nshst", 6}, {"nshld", 5}, {"osh", 3},  {"oshst", 2},  {"oshld", 1}};
static constexpr Named with_number[] = {
    {"svc", 0xd4000001}, {"hvc", 0xd4000002}, {"smc", 0xd4000003}, {"brk", BRK}, {"hlt", 0xd4400000}};
// op0, op1, CRn, CRm and op2, as in mrs and msr.
static constexpr uint32_t systemRegister(uint32_t op0, uint32_t op1, uint32_t n, uint32_t m, uint32_t op2) {
  return op0 << 19 | op1 << 16 | n << 12 | m << 8 | op2 << 5;
}
static constexpr Named system_registers[] = {
    {"nzcv", systemRegister(3, 3, 4, 2, 0)},          {"dit", systemRegister(3, 3, 4, 2, 5)},
    {"fpcr", systemRegister(3, 3, 4, 4, 0)},          {"fpsr", systemRegister(3, 3, 4, 4, 1)},
    {"tpidr_el0", systemRegister(3, 3, 13, 0, 2)},    {"tpidrro_el0", systemRegister(3, 3, 13, 0, 3)},
    {"cntfrq_el0", systemRegister(3, 3, 14, 0, 0)},   {"cntpct_el0", systemRegister(3, 3, 14, 0, 1)},
    {"cntvct_el0", systemRegister(3, 3, 14, 0, 2)},   {"cntpctss_el0", systemRegister(3, 3, 14, 0, 5)},
    {"cntvctss_el0", systemRegister(3, 3, 14, 0, 6)}, {"ctr_el0", systemRegister(3, 3, 0, 0, 1)},
    {"dczid_el0", systemRegister(3, 3, 0, 0, 7)}};
static constexpr Named cache_operations[] = {{"zva", systemRegister(1, 3, 7, 4, 1)},
                                             {"cvac", systemRegister(1, 3, 7, 10, 1)},
                                             {"cvau", systemRegister(1, 3, 7, 11, 1)},
                                             {"civac", systemRegister(1, 3, 7, 14, 1)},
                                             {"ivac", systemRegister(1, 0, 7, 6, 1)}};
static constexpr Named float_two[] = {
    {"fabs", FABS},     {"fneg", FNEG},     {"fsqrt", FSQRT},       {"frintn", 0x1e244000}, {"frintp", FRINTP},
    {"frintm", FRINTM}, {"frintz", FRINTZ}, {"frinta", 0x1e264000}, {"frintx", 0x1e274000}, {"frinti", 0x1e27c000}};
static constexpr Named float_three[] = {{"fadd", FADD},       {"fsub", FSUB},       {"fmul", FMUL},
                                        {"fdiv", FDIV},       {"fmaxnm", FMAXNM},   {"fminnm", FMINNM},
                                        {"fmax", 0x1e204800}, {"fmin", 0x1e205800}, {"fnmul", 0x1e208800}};
static constexpr Named float_four[] = {
    {"fmadd", FMADD}, {"fmsub", 0x1f008000}, {"fnmadd", 0x1f200000}, {"fnmsub", 0x1f208000}};
static constexpr Named float_to_integer[] = {{"fcvtns", 0x1e200000}, {"fcvtnu", 0x1e210000}, {"fcvtas", 0x1e240000},
                                             {"fcvtau", 0x1e250000}, {"fcvtps", 0x1e280000}, {"fcvtpu", 0x1e290000},
                                             {"fcvtms", 0x1e300000}, {"fcvtmu", 0x1e310000}, {"fcvtzs", FCVTZS},
                                             {"fcvtzu", FCVTZU}};
// The operation of an atomic update; that of a swap is 8.
static constexpr Named updates[] = {{"add", 0},  {"clr", 1},  {"eor", 2},  {"set", 3},
                                    {"smax", 4}, {"smin", 5}, {"umax", 6}, {"umin", 7}};

static std::optional<uint32_t> find(std::span<const Named> table, std::string_view name) {
  for (const Named &n : table)
    if (n.name == name)
      return n.word;
  return std::nullopt;
}

// Without a size if the name is that of a whole vector register.
static Argument registerNamed(std::string_view name) {
  Argument a;
  auto make = [&](unsigned reg, unsigned size, bool is_sp = false) {
    a.kind = Argument::Register, a.reg = reg, a.size = size, a.is_sp = is_sp;
    return a;
  };
  if (name == "sp" || name == "wsp")
    return make(SP, name == "sp" ? 8 : 4, true);
  if (name == "xzr" || name == "wzr")
    return make(XZR, name == "xzr" ? 8 : 4);
  if (name == "fp" || name == "lr")
    return make(name == "fp" ? X29 : X30, 8);
  if (name.size() < 2 || name.size() > 3 || (name.size() == 3 && name[1] == '0'))
    return a;
  unsigned n = 0;
  for (char c : name.substr(1)) {
    if (c < '0' || c > '9')
      return a;
    n = 10 * n + (c - '0');
  }
  if ((name[0] == 'x' || name[0] == 'w') && n < 31)
    return make(n, name[0] == 'x' ? 8 : 4);
  constexpr std::string_view letters = "vbhsdq";
  const size_t kind = letters.find(name[0]);
  return kind != letters.npos && n < 32 ? make(V0 + n, kind ? 1 << (kind - 1) : 0) : a;
}

namespace {
class AArch64Assembler final : public AsmReader {
  AArch64Encoder &e;
  std::span<const Argument> operands;
  bool has_operands;
  OwnedVec<Argument> args;

  using K = Argument::KindTy;

  Argument reference();
  Argument argument();
  Argument address();
  int64_t immediate();
  void resolve(uint32_t jump, int64_t bytes);
  void readArguments();

  bool is(size_t i, K kind) const { return i < args.size() && args[i].kind == kind; }
  // Whether the first `n` arguments are general-purpose registers of the size of the first one, and not the stack
  // pointer.
  bool areGeneral(size_t n) const;
  bool areFloats(size_t n) const;
  uint32_t wide() const { return uint32_t(args[0].size == 8) << 31; }
  // The bits of the type of a scalar.
  static uint32_t floatType(const Argument &a) { return a.size == 4 ? 0 : a.size == 8 ? 1 << 22 : 3 << 22; }
  uint32_t registers(size_t n) const;
  std::optional<uint32_t> condition(size_t i) const {
    return is(i, K::Name) ? find(conditions, args[i].name) : std::nullopt;
  }
  bool put(uint32_t word) { return e.word(word), true; }

  bool encodeArithmetic(uint32_t i);
  bool encodeLogical(uint32_t i);
  bool encodeMove();
  bool encodeInteger(std::string_view name);
  bool encodeBitfield(std::string_view name);
  bool encodeSelect(std::string_view name);
  bool encodeAccess(std::string_view name);
  bool encodePair(std::string_view name);
  bool encodeAtomic(std::string_view name);
  bool encodeFloat(std::string_view name);
  bool encodeSystem(std::string_view name);
  bool encodeBranch(std::string_view name);

  int64_t constantOperand() override;
  void instruction(std::string_view name) override;

public:
  // Only on macOS is a semicolon the start of a comment.
  AArch64Assembler(const ModuleInfo &m, AArch64Encoder &e, std::string_view text, std::span<const Argument> operands,
                   bool has_operands)
      : AsmReader(m, e, text, m.target.isMacOS() ? ';' : '\0'), e(e), operands(operands), has_operands(has_operands) {}
};
} // namespace

//===----------------------------------------------------------------------===//
// Reading
//===----------------------------------------------------------------------===//

// % with the number of an operand and perhaps a letter that says how to write it.
Argument AArch64Assembler::reference() {
  accept('%');
  const char modifier = isalpha(uint8_t(peek())) ? text[at++] : '\0';
  size_t i = 0, begin = at;
  while (peek() >= '0' && peek() <= '9' && i < operands.size())
    i = 10 * i + (text[at++] - '0');
  if (!has_operands || at == begin || i >= operands.size()) {
    fail("reference to an operand");
    return {};
  }
  Argument a = operands[i];
  if (a.kind == K::Register && !isFP(a.reg)) {
    if (!modifier || modifier == 'x' || modifier == 'w')
      return a.size = modifier == 'w' ? 4 : 8, a;
    if (modifier == 'a')
      return a.kind = K::Memory, a.mem = {.base = a.reg}, a;
  } else if (a.kind == K::Register) {
    constexpr std::string_view letters = "bhsdq";
    if (const size_t kind = letters.find(modifier); modifier && kind != letters.npos)
      return a.size = 1 << kind, a;
  } else if (a.kind == K::Immediate) {
    const bool is_register = modifier == 'w' || modifier == 'x';
    if (is_register && !a.value)
      return registerNamed(modifier == 'w' ? "wzr" : "xzr");
    if (is_register || modifier == 'c')
      return a;
  }
  if (modifier)
    fail(std::string("modifier '") + modifier + "' of an operand");
  return a;
}

int64_t AArch64Assembler::constantOperand() {
  const Argument a = reference();
  if (a.kind != K::Immediate)
    fail("expression");
  return a.value;
}

int64_t AArch64Assembler::immediate() {
  accept('#');
  return expression();
}

// Behind the [.
Argument AArch64Assembler::address() {
  Argument a;
  a.kind = K::Memory;
  skipSpace();
  const Argument base = argument();
  if (!base.isGeneral() || base.size != 8 || (base.reg == XZR && !base.is_sp))
    fail("address");
  a.mem.base = base.reg;
  skipSpace();
  if (accept(',')) {
    skipSpace();
    const Argument offset = argument();
    if (offset.kind == K::Immediate) {
      a.mem.disp = offset.value;
    } else if (offset.isGeneral() && !offset.is_sp) {
      a.mem.index = offset.reg, a.mem.extension = 3;
      bool is_extended = false;
      skipSpace();
      if (accept(',')) {
        skipSpace();
        const Argument how = argument();
        const bool is_shift = how.kind == K::Shift && !how.value && how.has_amount;
        if ((!is_shift && (how.kind != K::Extension || !(how.value & 2))) || how.reg > 4)
          fail("address");
        is_extended = !is_shift;
        a.mem.extension = is_shift ? 3 : how.value;
        a.mem.scale = 1 << (how.reg & 7);
        a.has_amount = how.has_amount;
      }
      if ((offset.size == 8) != ((a.mem.extension & 1) != 0) || (offset.size == 4 && !is_extended))
        fail("address");
    } else {
      fail("address");
    }
    skipSpace();
  }
  if (!accept(']'))
    fail("address");
  a.is_updated = accept('!');
  return a;
}

Argument AArch64Assembler::argument() {
  Argument a;
  if (accept('['))
    return address();
  if (peek() == '%') {
    const size_t begin = at;
    a = reference();
    if (a.kind != K::Immediate)
      return a;
    at = begin;
  }
  if (std::string_view("#%-~(0123456789").find(peek()) != std::string_view::npos && peek()) {
    a.kind = K::Immediate, a.value = immediate();
    return a;
  }
  std::string_view name = word();
  if (a = registerNamed(name); a.kind != K::None) {
    if (!a.size)
      fail("vector register");
    return a;
  }
  const std::optional<uint32_t> shift = find(shifts, name), extension = find(extensions, name);
  a.kind = shift ? K::Shift : extension ? K::Extension : K::Name;
  a.name = name;
  if (!shift && !extension) {
    if (name.empty())
      fail("operand");
    return a;
  }
  a.value = shift ? *shift : *extension;
  // The amount is in `reg`.
  a.reg = 0;
  skipSpace();
  if (!atEnd() && peek() != ']' && peek() != ',') {
    const int64_t amount = immediate();
    if (amount < 0 || amount > 63)
      fail("shift");
    a.reg = amount, a.has_amount = true;
  }
  return a;
}

void AArch64Assembler::readArguments() {
  args.clear();
  while (error.empty() && !atEnd()) {
    args.push(argument());
    skipSpace();
    if (!accept(','))
      break;
    skipSpace();
  }
}

//===----------------------------------------------------------------------===//
// Integers
//===----------------------------------------------------------------------===//

bool AArch64Assembler::areGeneral(size_t n) const {
  for (size_t i = 0; i != n; ++i)
    if (i >= args.size() || !args[i].isGeneral() || args[i].is_sp || args[i].size != args[0].size)
      return false;
  return true;
}

bool AArch64Assembler::areFloats(size_t n) const {
  for (size_t i = 0; i != n; ++i)
    if (i >= args.size() || !args[i].isFloat() || args[i].size < 2 || args[i].size > 8 || args[i].size != args[0].size)
      return false;
  return true;
}

// rd, rn, rm and ra from the first arguments.
uint32_t AArch64Assembler::registers(size_t n) const {
  static constexpr uint8_t places[] = {0, 5, 16, 10};
  uint32_t word = 0;
  for (size_t i = 0; i != n; ++i)
    word |= args[i].number() << places[i];
  return word;
}

// rd, rn and an immediate or a register, which can be shifted or extended.
bool AArch64Assembler::encodeArithmetic(uint32_t i) {
  if (args.size() < 3 || args.size() > 4 || !args[0].isGeneral() || !args[1].isGeneral() ||
      args[0].size != args[1].size)
    return false;
  const bool sets_flags = i & 1 << 29;
  const Argument &c = args[2];
  const Argument *how = args.size() == 4 ? &args[3] : nullptr;
  const uint32_t word = i | wide() | registers(2);
  if (c.kind == K::Immediate) {
    // These have the stack pointer in place of zero.
    if ((args[0].reg == XZR && args[0].is_sp == sets_flags) || (args[1].reg == XZR && !args[1].is_sp))
      return false;
    const bool is_negative = c.value < 0;
    uint64_t value = is_negative ? -uint64_t(c.value) : c.value;
    bool is_shifted = false;
    if (how) {
      if (how->kind != K::Shift || how->value || (how->reg != 0 && how->reg != 12))
        return false;
      is_shifted = how->reg == 12;
    } else if (value >= 4096 && !(value & 0xfff)) {
      value >>= 12, is_shifted = true;
    }
    if (value >= 4096)
      return false;
    return put(((word & ~0x0b000000) | 0x11000000 | uint32_t(is_shifted) << 22 | uint32_t(value) << 10) ^
               uint32_t(is_negative) << 30);
  }
  if (!c.isGeneral() || c.is_sp || (sets_flags && args[0].is_sp))
    return false;
  const bool has_sp = args[0].is_sp || args[1].is_sp;
  if (how ? how->kind == K::Extension : has_sp || c.size != args[0].size) {
    if (!how)
      return has_sp && c.size == args[0].size && put(word | 0x00200000 | c.reg << 16 | (c.size == 8 ? 3 : 2) << 13);
    // Zero is not possible where the stack pointer is.
    if ((args[1].reg == XZR && !args[1].is_sp) || (args[0].reg == XZR && !args[0].is_sp && !sets_flags) ||
        how->reg > 4 || c.size != ((how->value & 3) == 3 ? 8 : 4) || c.size > args[0].size)
      return false;
    return put(word | 0x00200000 | c.reg << 16 | uint32_t(how->value) << 13 | how->reg << 10);
  }
  if (c.size != args[0].size)
    return false;
  if (has_sp)
    return how->kind == K::Shift && !how->value && how->reg <= 4 &&
           put(word | 0x00200000 | c.reg << 16 | (c.size == 8 ? 3 : 2) << 13 | how->reg << 10);
  if (how && (how->kind != K::Shift || !how->has_amount || how->value == 3 || how->reg >= 8 * c.size))
    return false;
  return put(word | c.reg << 16 | (how ? uint32_t(how->value) << 22 | how->reg << 10 : 0));
}

bool AArch64Assembler::encodeLogical(uint32_t i) {
  if (args.size() < 3 || !args[0].isGeneral() || !args[1].isGeneral() || args[1].is_sp || args[0].size != args[1].size)
    return false;
  const Argument &c = args[2];
  if (c.kind == K::Immediate) {
    if (args.size() != 3 || (args[0].reg == XZR && args[0].is_sp == ((i & ANDS) == ANDS)))
      return false;
    const bool is_inverted = i & 1 << 21, is64 = args[0].size == 8;
    if (!is64 && c.value != int32_t(c.value) && c.value != uint32_t(c.value))
      return false;
    const std::optional<uint32_t> bits = encodeLogicalImm(is_inverted ? ~c.value : c.value, is64);
    return bits && put((i & 0x60000000) | 0x12000000 | wide() | registers(2) | *bits);
  }
  if (!areGeneral(3) || args.size() > 4)
    return false;
  uint32_t shift = 0;
  if (args.size() == 4) {
    const Argument &how = args[3];
    if (how.kind != K::Shift || !how.has_amount || how.reg >= 8 * c.size)
      return false;
    shift = uint32_t(how.value) << 22 | how.reg << 10;
  }
  return put(i | wide() | registers(3) | shift);
}

bool AArch64Assembler::encodeMove() {
  if (args.size() != 2 || !args[0].isGeneral())
    return false;
  const bool is64 = args[0].size == 8;
  if (args[1].kind == K::Immediate) {
    const int64_t given = args[1].value;
    if (!is64 && given != int32_t(given) && given != uint32_t(given))
      return false;
    const uint64_t mask = is64 ? ~0ull : ~0u, v = given & mask;
    for (bool is_inverted : {false, true})
      for (unsigned i = 0; i != (is64 ? 4 : 2) && !args[0].is_sp; ++i)
        if (const uint64_t part = is_inverted ? ~v & mask : v; !(part & ~(0xffffull << 16 * i)))
          return put((is_inverted ? 0x12800000 : 0x52800000) | wide() | i << 21 | uint32_t(part >> 16 * i) << 5 |
                     args[0].reg);
    if (args[0].reg == XZR && !args[0].is_sp)
      return false;
    const std::optional<uint32_t> bits = encodeLogicalImm(v, is64);
    return bits && put(0x32000000 | wide() | *bits | XZR << 5 | args[0].reg);
  }
  if (!args[1].isGeneral() || args[1].size != args[0].size)
    return false;
  if (args[0].is_sp || args[1].is_sp) {
    if ((args[0].reg == XZR && !args[0].is_sp) || (args[1].reg == XZR && !args[1].is_sp))
      return false;
    return put(0x11000000 | wide() | registers(2));
  }
  return put(ORR | wide() | args[1].reg << 16 | XZR << 5 | args[0].reg);
}

bool AArch64Assembler::encodeBitfield(std::string_view name) {
  static constexpr Named inserted[] = {{"sbfiz", 0x13000000}, {"bfi", 0x33000000}, {"ubfiz", 0x53000000}};
  static constexpr Named extracted[] = {{"sbfx", 0x13000000}, {"bfxil", 0x33000000}, {"ubfx", 0x53000000}};
  static constexpr Named raw[] = {{"sbfm", 0x13000000}, {"bfm", 0x33000000}, {"ubfm", 0x53000000}};
  const std::optional<uint32_t> insert = find(inserted, name), extract = find(extracted, name),
                                plain_ = find(raw, name);
  if (insert || extract || plain_) {
    if (args.size() != 4 || !areGeneral(2) || !is(2, K::Immediate) || !is(3, K::Immediate))
      return false;
    const int64_t bits = 8 * args[0].size, a = args[2].value, b = args[3].value;
    if (a < 0 || a >= bits || b < !plain_ || (plain_ ? b >= bits : a + b > bits))
      return false;
    const uint32_t immr = insert ? -a & (bits - 1) : a, imms = insert ? b - 1 : extract ? a + b - 1 : b;
    return put((insert    ? *insert
                : extract ? *extract
                          : *plain_) |
               wide() | wide() >> 9 | immr << 16 | imms << 10 | registers(2));
  }
  // sxtb and the like; the source is a register of 32 bits.
  if (const std::optional<uint32_t> how = find(extensions, name)) {
    const unsigned kind = *how & 3;
    const bool is_signed = *how & 4;
    if (args.size() != 2 || !args[0].isGeneral() || !args[1].isGeneral() || args[0].is_sp || args[1].is_sp ||
        args[1].size != 4 || kind == 3 || (kind == 2 && (!is_signed || args[0].size != 8)))
      return false;
    // One without a sign clears the upper half.
    const uint32_t i = is_signed ? 0x13000000 | wide() | wide() >> 9 : 0x53000000;
    return put(i | ((8 << kind) - 1) << 10 | registers(2));
  }
  if (name == "extr" && args.size() == 4 && areGeneral(3) && is(3, K::Immediate) && args[3].value >= 0 &&
      args[3].value < 8 * args[0].size)
    return put(0x13800000 | wide() | wide() >> 9 | registers(3) | uint32_t(args[3].value) << 10);
  // By a register or by a constant.
  const std::optional<uint32_t> shift = find(shifts, name);
  if (!shift || args.size() != 3 || !areGeneral(2))
    return false;
  if (areGeneral(3))
    return put((LSLV + *shift * 0x400) | wide() | registers(3));
  const uint32_t bits = 8 * args[0].size;
  if (!is(2, K::Immediate) || uint64_t(args[2].value) >= bits)
    return false;
  const uint32_t n = args[2].value;
  if (*shift == 0)
    e.shiftLeft(bits == 64, args[0].reg, args[1].reg, n);
  else if (*shift == 3)
    e.rotateRight(bits == 64, args[0].reg, args[1].reg, args[1].reg, n);
  else
    e.bitfield(*shift == 2, bits == 64, args[0].reg, args[1].reg, n, bits - n);
  return true;
}

bool AArch64Assembler::encodeSelect(std::string_view name) {
  if (const auto i = find(selects, name)) {
    const auto cc = condition(3);
    return args.size() == 4 && cc && areGeneral(3) && put(*i | wide() | registers(3) | *cc << 12);
  }
  if (name == "cset" || name == "csetm") {
    const auto cc = condition(1);
    return args.size() == 2 && cc && *cc < 14 && areGeneral(1) &&
           put((name == "cset" ? uint32_t(CSINC) : 0x5a800000) | wide() | XZR << 16 | XZR << 5 | (*cc ^ 1) << 12 |
               args[0].reg);
  }
  if (name == "cinc" || name == "cinv" || name == "cneg") {
    const auto cc = condition(2);
    const uint32_t i = name == "cinc" ? uint32_t(CSINC) : name == "cinv" ? 0x5a800000 : 0x5a800400;
    return args.size() == 3 && cc && *cc < 14 && areGeneral(2) &&
           put(i | wide() | registers(2) | args[1].reg << 16 | (*cc ^ 1) << 12);
  }
  if (name != "ccmp" && name != "ccmn")
    return false;
  const auto cc = condition(3);
  if (args.size() != 4 || !cc || !areGeneral(1) || !is(2, K::Immediate) || uint64_t(args[2].value) > 15)
    return false;
  const uint32_t i =
      (name == "ccmp" ? 0x7a400000 : 0x3a400000) | wide() | args[0].reg << 5 | *cc << 12 | uint32_t(args[2].value);
  if (is(1, K::Immediate))
    return uint64_t(args[1].value) < 32 && put(i | 0x800 | uint32_t(args[1].value) << 16);
  return areGeneral(2) && put(i | args[1].reg << 16);
}

bool AArch64Assembler::encodeInteger(std::string_view name) {
  auto insert_zero = [&](uint32_t i) {
    args.push(registerNamed(args[0].size == 8 ? "xzr" : "wzr"));
    std::rotate(args.begin() + i, args.end() - 1, args.end());
  };
  // Names for one with the zero register.
  if (!args.empty() && args[0].isGeneral()) {
    if (name == "cmp" || name == "cmn" || name == "tst") {
      insert_zero(0);
      name = name == "cmp" ? "subs" : name == "cmn" ? "adds" : "ands";
    } else if (name == "neg" || name == "negs" || name == "mvn" || name == "ngc" || name == "ngcs") {
      if (args.size() < 2 || args[1].kind != K::Register || args[1].is_sp || args[0].is_sp)
        return false;
      insert_zero(1);
      name = name == "neg" ? "sub" : name == "negs" ? "subs" : name == "mvn" ? "orn" : name == "ngc" ? "sbc" : "sbcs";
    }
  }
  if (const auto i = find(arithmetic, name))
    return encodeArithmetic(*i);
  if (const auto i = find(logical, name))
    return encodeLogical(*i);
  if (name == "mov")
    return encodeMove();
  if (const auto i = find(three_registers, name))
    return args.size() == 3 && areGeneral(3) && put(*i | wide() | registers(3));
  if (const auto i = find(two_registers, name))
    return args.size() == 2 && areGeneral(2) && put(*i | wide() | registers(2));
  if (name == "rev" || name == "rev32")
    return args.size() == 2 && areGeneral(2) && (name == "rev" || args[0].size == 8) &&
           put((name == "rev" && args[0].size == 8 ? REV64 : REV32) | wide() | registers(2));
  if (name == "madd" || name == "msub")
    return args.size() == 4 && areGeneral(4) && put((name == "madd" ? MADD : MSUB) | wide() | registers(4));
  if (name == "umulh" || name == "smulh")
    return args.size() == 3 && areGeneral(3) && args[0].size == 8 &&
           put((name == "umulh" ? UMULH : SMULH) | 1u << 31 | registers(3));
  if (name == "smull" || name == "umull") {
    while (args.size() < 3)
      args.push({});
    args.push(registerNamed("xzr"));
    name = name == "smull" ? "smaddl" : "umaddl";
  }
  auto is_general = [&](size_t i, unsigned size) {
    return i < args.size() && args[i].isGeneral() && !args[i].is_sp && args[i].size == size;
  };
  if (const auto i = find(long_products, name))
    return args.size() == 4 && is_general(0, 8) && is_general(1, 4) && is_general(2, 4) && is_general(3, 8) &&
           put(*i | 1u << 31 | registers(4));
  if (const auto i = find(checksums, name))
    return args.size() == 3 && is_general(0, 4) && is_general(1, 4) && is_general(2, *i >> 31 ? 8 : 4) &&
           put(*i | registers(3));
  if (const auto i = find(moves, name)) {
    if (args.size() < 2 || args.size() > 3 || !areGeneral(1) || !is(1, K::Immediate) || uint64_t(args[1].value) > 65535)
      return false;
    uint32_t shift = 0;
    if (args.size() == 3) {
      if (args[2].kind != K::Shift || args[2].value || args[2].reg % 16 || args[2].reg >= 8 * args[0].size)
        return false;
      shift = args[2].reg / 16;
    }
    return put(*i | wide() | shift << 21 | uint32_t(args[1].value) << 5 | args[0].reg);
  }
  return encodeBitfield(name) || encodeSelect(name);
}

//===----------------------------------------------------------------------===//
// Memory
//===----------------------------------------------------------------------===//

// ldr, ldur and others for one register.
bool AArch64Assembler::encodeAccess(std::string_view name) {
  const bool is_prefetch = name == "prfm", is_load = name.starts_with("ld");
  if (!is_prefetch && !is_load && !name.starts_with("st"))
    return false;
  uint32_t kind = 0, prefetch = 0;
  unsigned size = 8;
  bool is_unscaled = false;
  if (is_prefetch) {
    if (!is(0, K::Name))
      return false;
    // pld, pli or pst, l1 to l3, keep or strm
    const std::string_view what = args[0].name;
    static constexpr Named types[] = {{"pld", 0}, {"pli", 8}, {"pst", 16}};
    const auto type = what.size() == 9 ? find(types, what.substr(0, 3)) : std::nullopt;
    if (!type || what[3] != 'l' || what[4] < '1' || what[4] > '3' ||
        (!what.ends_with("keep") && !what.ends_with("strm")))
      return false;
    prefetch = *type | (what[4] - '1') << 1 | what.ends_with("strm"), kind = 2;
  } else {
    std::string_view rest = name.substr(2);
    is_unscaled = rest.starts_with("ur");
    if (!is_unscaled && !rest.starts_with('r'))
      return false;
    rest.remove_prefix(is_unscaled ? 2 : 1);
    if (args.empty() || args[0].kind != K::Register || args[0].is_sp || !args[0].size)
      return false;
    kind = is_load, size = args[0].size;
    if (!rest.empty()) {
      const bool is_signed = rest.starts_with('s');
      rest.remove_prefix(is_signed);
      if (!args[0].isGeneral() || (is_signed && !is_load) || rest.size() != 1)
        return false;
      size = rest == "b" ? 1 : rest == "h" ? 2 : rest == "w" && is_signed && args[0].size == 8 ? 4 : 0;
      if (!size || (!is_signed && args[0].size != 4))
        return false;
      if (is_signed)
        kind = args[0].size == 8 ? 2 : 3;
    }
  }
  if (!is(1, K::Memory))
    return false;
  const Argument &a = args[1];
  const Mem &mem = a.mem;
  if ((a.is_updated || args.size() == 3) && !is_prefetch && args[0].reg == mem.base && mem.base != SP)
    return false;
  uint32_t word = is_prefetch ? prefetch : uint32_t(isFP(args[0].reg)) << 26 | args[0].number();
  word |= size == 16 ? (kind | 2) << 22 : uint32_t(std::countr_zero(size)) << 30 | kind << 22;
  word |= mem.base << 5;
  const int64_t disp = args.size() == 3 ? args[2].value : mem.disp;
  const bool fits_short = disp >= -256 && disp < 256;
  if (args.size() == 3)
    return !is_prefetch && !is_unscaled && args[2].kind == K::Immediate && mem.index == NoReg && !mem.disp &&
           !a.is_updated && fits_short && put(word | 0x38000400 | (uint32_t(disp) & 0x1ff) << 12);
  if (args.size() != 2)
    return false;
  if (mem.index != NoReg)
    return !a.is_updated && !is_unscaled && (mem.scale == 1 || mem.scale == size) &&
           put(word | 0x38200800 | mem.index << 16 | uint32_t(mem.extension) << 13 |
               uint32_t(size == 1 ? a.has_amount : mem.scale != 1) << 12);
  if (a.is_updated)
    return !is_prefetch && !is_unscaled && fits_short && put(word | 0x38000c00 | (uint32_t(disp) & 0x1ff) << 12);
  if (!is_unscaled && disp >= 0 && disp < int64_t(4096 * size) && !(disp & (size - 1)))
    return put(word | 0x39000000 | uint32_t(disp / size) << 10);
  return fits_short && put(word | 0x38000000 | (uint32_t(disp) & 0x1ff) << 12);
}

bool AArch64Assembler::encodePair(std::string_view name) {
  const bool is_signed = name == "ldpsw", is_load = is_signed || name == "ldp";
  if ((!is_load && name != "stp") || args.size() < 3 || args.size() > 4 || !is(2, K::Memory) || !args[0].size ||
      !(args[0].isGeneral() ? areGeneral(2) : args[0].isFloat() && args[1].isFloat() && args[0].size == args[1].size))
    return false;
  const Argument &a = args[2];
  const bool is_float = isFP(args[0].reg), is_behind = args.size() == 4;
  if (args[0].size < 4 || (is_signed && (is_float || args[0].size != 8)) || a.mem.index != NoReg ||
      (is_behind && (args[3].kind != K::Immediate || a.is_updated || a.mem.disp)))
    return false;
  // What these would do is not defined.
  if ((is_load && args[0].reg == args[1].reg) ||
      ((is_behind || a.is_updated) && a.mem.base != SP && (args[0].reg == a.mem.base || args[1].reg == a.mem.base)))
    return false;
  const int64_t size = is_signed ? 4 : args[0].size, disp = is_behind ? args[3].value : a.mem.disp;
  if (disp % size || disp / size < -64 || disp / size > 63)
    return false;
  const uint32_t kind = is_float ? std::countr_zero(uint64_t(size)) - 2 : is_signed ? 1 : size == 8 ? 2 : 0;
  return put(0x28000000 | kind << 30 | uint32_t(is_float) << 26 |
             (is_behind      ? 0x00800000
              : a.is_updated ? 0x01800000
                             : 0x01000000) |
             uint32_t(is_load) << 22 | (uint32_t(disp / size) & 0x7f) << 15 | args[1].number() << 10 | a.mem.base << 5 |
             args[0].number());
}

// What needs only a register for the address: exclusive and ordered accesses, and atomic updates.
bool AArch64Assembler::encodeAtomic(std::string_view name) {
  if (args.empty() || args.back().kind != K::Memory)
    return false;
  const Mem &mem = args.back().mem;
  if (mem.index != NoReg || mem.disp || args.back().is_updated)
    return false;
  const size_t n = args.size() - 1;
  const std::string_view full = name;
  // The size of the value and its bits, from the name or the register `r`.
  auto size_bits = [&](size_t r) -> std::optional<uint32_t> {
    if (r >= n || !args[r].isGeneral() || args[r].is_sp)
      return std::nullopt;
    const bool is_byte = name.ends_with('b'), is_half = name.ends_with('h');
    if (!is_byte && !is_half)
      return args[r].size == 8 ? 3u << 30 : 2u << 30;
    name.remove_suffix(1);
    return args[r].size == 4 ? std::optional(uint32_t(is_half) << 30) : std::nullopt;
  };
  // The register of the status is none of the others.
  auto is_apart = [&] {
    for (size_t i = 1; i != n; ++i)
      if (args[i].reg == args[0].reg)
        return false;
    return args[0].reg != mem.base || mem.base == SP;
  };
  static constexpr Named pairs[] = {
      {"ldxp", 0x887f0000}, {"ldaxp", 0x887f8000}, {"stxp", 0x88200000}, {"stlxp", 0x88208000}};
  if (const auto i = find(pairs, name)) {
    const bool is_store = name[0] == 's';
    if (n != 2u + is_store || (is_store && !(areGeneral(1) && args[0].size == 4 && is_apart())))
      return false;
    const Argument &a = args[is_store], &b = args[is_store + 1];
    return a.isGeneral() && b.isGeneral() && !a.is_sp && !b.is_sp && a.size == b.size &&
           put(*i | uint32_t(a.size == 8) << 30 | (is_store ? args[0].reg << 16 : 0) | b.reg << 10 | mem.base << 5 |
               a.reg);
  }
  static constexpr Named one[] = {{"ldxr", 0x085f7c00}, {"ldaxr", 0x085ffc00}, {"ldar", LDAR},
                                  {"stlr", STLR},       {"ldapr", 0x38bfc000}, {"ldlar", 0x08df7c00}};
  if (n == 1)
    if (const auto size = size_bits(0)) {
      if (const auto i = find(one, name))
        return put(*i | *size | mem.base << 5 | args[0].reg);
      name = full;
    }
  if (n == 2 && areGeneral(1) && args[0].size == 4 && name.starts_with("st"))
    if (const auto size = size_bits(1)) {
      if (name == "stxr" || name == "stlxr")
        return is_apart() && put((name == "stxr" ? 0x08007c00 : 0x0800fc00) | *size | args[0].reg << 16 |
                                 mem.base << 5 | args[1].reg);
      name = full;
    }
  // st<op> does not give the old value.
  const bool is_store = name.starts_with("st"), is_swap = name.starts_with("swp"), is_cas = name.starts_with("cas");
  if ((!is_store && !is_swap && !is_cas && !name.starts_with("ld")) || n != (is_store ? 1 : 2) || !areGeneral(n))
    return false;
  const auto size = size_bits(0);
  if (!size)
    return false;
  name.remove_prefix(is_swap || is_cas ? 3 : 2);
  std::optional<uint32_t> operation = is_swap || is_cas ? std::optional(8u) : std::nullopt;
  if (!operation)
    for (const Named &u : updates)
      if (name.starts_with(u.name))
        operation = u.word, name.remove_prefix(u.name.size());
  const bool acquires = name.starts_with('a');
  name.remove_prefix(acquires);
  const bool releases = name.starts_with('l');
  name.remove_prefix(releases);
  if (!operation || !name.empty() || (is_store && acquires))
    return false;
  const uint32_t regs = *size | args[0].reg << 16 | mem.base << 5 | (is_store ? uint32_t(XZR) : args[1].reg);
  if (is_cas)
    return put(0x08a07c00 | uint32_t(acquires) << 22 | uint32_t(releases) << 15 | regs);
  return put(0x38200000 | *operation << 12 | uint32_t(acquires) << 23 | uint32_t(releases) << 22 | regs);
}

//===----------------------------------------------------------------------===//
// Other instructions
//===----------------------------------------------------------------------===//

bool AArch64Assembler::encodeFloat(std::string_view name) {
  if (name[0] != 'f' && name != "scvtf" && name != "ucvtf")
    return false;
  auto is_float = [&](size_t i) {
    return i < args.size() && args[i].isFloat() && args[i].size >= 2 && args[i].size <= 8;
  };
  if (args.size() < 2)
    return false;
  const uint32_t type = floatType(args[0]);
  if (const auto i = find(float_two, name))
    return args.size() == 2 && areFloats(2) && put(*i | type | registers(2));
  if (const auto i = find(float_three, name))
    return args.size() == 3 && areFloats(3) && put(*i | type | registers(3));
  if (const auto i = find(float_four, name))
    return args.size() == 4 && areFloats(4) && put(*i | type | registers(4));
  if (name == "fcsel") {
    const auto cc = condition(3);
    return args.size() == 4 && cc && areFloats(3) && put(FCSEL | type | registers(3) | *cc << 12);
  }
  if (args.size() != 2)
    return false;
  if (name == "fcmp" || name == "fcmpe") {
    const uint32_t i = FCMP | type | args[0].number() << 5 | (name == "fcmpe" ? 0x10 : 0);
    return areFloats(2) && put(i | args[1].number() << 16);
  }
  if (name == "fcvt")
    return is_float(0) && is_float(1) && args[0].size != args[1].size &&
           put(0x1e224000 | floatType(args[1]) | type >> 7 | registers(2));
  if (const auto i = find(float_to_integer, name))
    return areGeneral(1) && is_float(1) && put(*i | wide() | floatType(args[1]) | registers(2));
  auto is_general = [&](size_t i) { return args[i].isGeneral() && !args[i].is_sp; };
  if (name == "scvtf" || name == "ucvtf")
    return is_float(0) && is_general(1) &&
           put((name == "scvtf" ? SCVTF : UCVTF) | uint32_t(args[1].size == 8) << 31 | type | registers(2));
  if (name != "fmov")
    return false;
  if (areFloats(2))
    return put(FMOV | type | registers(2));
  // Half precision goes to registers of both sizes.
  if (is_float(0) && is_general(1) && (args[0].size == args[1].size || args[0].size == 2))
    return put(FMOVtoFP | uint32_t(args[1].size == 8) << 31 | type | registers(2));
  return is_general(0) && is_float(1) && (args[0].size == args[1].size || args[1].size == 2) &&
         put(FMOVtoGP | wide() | floatType(args[1]) | registers(2));
}

bool AArch64Assembler::encodeSystem(std::string_view name) {
  if (const auto i = find(plain, name); i && args.empty())
    return put(*i);
  if (name == "isb")
    return args.size() == 1 && args[0].name == "sy" && put(0xd5033fdf);
  if (name == "dmb" || name == "dsb") {
    if (args.size() != 1)
      return false;
    const auto option = is(0, K::Name)                                        ? find(barriers, args[0].name)
                        : is(0, K::Immediate) && uint64_t(args[0].value) < 16 ? std::optional(uint32_t(args[0].value))
                                                                              : std::nullopt;
    return option && put((name == "dmb" ? 0xd50330bf : 0xd503309f) | *option << 8);
  }
  if (name == "hint")
    return args.size() == 1 && is(0, K::Immediate) && uint64_t(args[0].value) < 128 &&
           put(0xd503201f | uint32_t(args[0].value) << 5);
  if (const auto i = find(with_number, name))
    return args.size() == 1 && is(0, K::Immediate) && uint64_t(args[0].value) < 65536 &&
           put(*i | uint32_t(args[0].value) << 5);
  if (name == "br" || name == "blr" || name == "ret")
    return args.size() == 1 && areGeneral(1) && args[0].size == 8 &&
           put((name == "br"    ? 0xd61f0000
                : name == "blr" ? 0xd63f0000
                                : 0xd65f0000) |
               args[0].reg << 5);
  if (args.size() != 2)
    return false;
  const bool is_read = name == "mrs";
  if (is_read || name == "msr") {
    const Argument &r = args[!is_read], &from = args[is_read];
    if (!r.isGeneral() || r.is_sp || r.size != 8 || from.kind != K::Name)
      return false;
    std::string lower(from.name);
    for (char &c : lower)
      c = tolower(uint8_t(c));
    std::optional<uint32_t> number = find(system_registers, lower);
    unsigned op0, op1, crn, crm, op2;
    int end = 0;
    if (!number && sscanf(lower.c_str(), "s%1u_%1u_c%2u_c%2u_%1u%n", &op0, &op1, &crn, &crm, &op2, &end) == 5 &&
        size_t(end) == lower.size() && (op0 == 2 || op0 == 3) && op1 < 8 && crn < 16 && crm < 16 && op2 < 8)
      number = systemRegister(op0, op1, crn, crm, op2);
    return number && put((is_read ? 0xd5200000 : 0xd5000000) | *number | r.reg);
  }
  if (name != "dc" && name != "ic")
    return false;
  const auto operation = !is(0, K::Name)          ? std::nullopt
                         : name == "dc"           ? find(cache_operations, args[0].name)
                         : args[0].name == "ivau" ? std::optional(systemRegister(1, 3, 7, 5, 1))
                                                  : std::nullopt;
  return operation && args[1].isGeneral() && !args[1].is_sp && args[1].size == 8 &&
         put(0xd5000000 | *operation | args[1].reg);
}

// Makes the jump at an offset one over `bytes`.
void AArch64Assembler::resolve(uint32_t jump, int64_t bytes) {
  const int64_t distance = bytes / 4;
  const uint32_t w = e.getWord(jump);
  // b has 26 bits, tbz 14 and the others 19.
  if ((w & 0x7c000000) == 0x14000000)
    return e.setWord(jump, w | (uint32_t(distance) & 0x3ffffff));
  const unsigned bits = (w & 0x7e000000) == 0x36000000 ? 14 : 19;
  if (distance < -(int64_t(1) << (bits - 1)) || distance >= int64_t(1) << (bits - 1))
    fail("distance of a jump");
  e.setWord(jump, w | (uint32_t(distance) & ((1u << bits) - 1)) << 5);
}

// The target is a label, which looks like a number.
bool AArch64Assembler::encodeBranch(std::string_view name) {
  std::optional<uint32_t> i;
  if (name == "b" || name == "bl") {
    if (isalpha(uint8_t(peek())) || peek() == '_') {
      std::string_view target = word();
      // Names have an underscore in front on macOS, which those of symbols do not show.
      if (m.target.isMacOS() && target.starts_with('_'))
        target.remove_prefix(1);
      e.branch(name == "bl", symbol(target));
      return true;
    }
    i = B;
    if (name == "bl")
      return false;
  } else if (name.starts_with('b')) {
    if (const auto cc = find(conditions, name.substr(name.starts_with("b.") ? 2 : 1)))
      i = Bcond | *cc;
  } else if (name == "cbz" || name == "cbnz" || name == "tbz" || name == "tbnz") {
    const bool is_test = name[0] == 't';
    for (int n = 0; n != 1 + is_test; ++n) {
      args.push(argument());
      skipSpace();
      if (!accept(','))
        return false;
      skipSpace();
    }
    if (!areGeneral(1))
      return false;
    i = (is_test ? 0x36000000 : 0x34000000) | uint32_t(name.size() == 4) << 24 | args[0].reg;
    if (is_test) {
      if (!is(1, K::Immediate) || uint64_t(args[1].value) >= 8 * args[0].size)
        return false;
      const uint32_t bit = args[1].value;
      *i |= (bit & 31) << 19 | bit >> 5 << 31;
    } else {
      *i |= wide();
    }
  }
  if (!i)
    return false;
  const uint32_t jump = e.offset();
  e.word(*i);
  if (const std::optional<int64_t> bytes = distance(value(), jump))
    resolve(jump, *bytes);
  else
    fail("target of a jump");
  return true;
}

void AArch64Assembler::instruction(std::string_view name) {
  args.clear();
  if (name != "bic" && name != "bics" && name != "bfi" && name != "bfxil" && name != "bfm" && name != "br" &&
      name != "blr" && name != "brk" && (name[0] == 'b' || name.starts_with("cb") || name.starts_with("tb"))) {
    if (!encodeBranch(name))
      fail("instruction '" + std::string(name) + "'");
    return;
  }
  readArguments();
  if (!error.empty())
    return;
  if (!encodeInteger(name) && !encodeAccess(name) && !encodePair(name) && !encodeAtomic(name) && !encodeFloat(name) &&
      !encodeSystem(name))
    fail("instruction '" + std::string(name) + "'");
}

//===----------------------------------------------------------------------===//
// Operands
//===----------------------------------------------------------------------===//

AsmRegisters assignAArch64AsmRegisters(const InlineAsm &a) {
  static constexpr Reg order[] = {9, 10, 11, 12, 13, 14, 15, 0,  1,  2,  3,  4,  5,
                                  6, 7,  8,  19, 20, 21, 22, 23, 24, 25, 26, 27, 28};
  // x19 to x28, x30 and the lower halves of v8 to v15.
  static constexpr AsmRegisterInfo info = {
      .named =
          [](std::string_view name) {
            const Argument r = registerNamed(name);
            return r.kind != Argument::Register || r.reg == 18 || r.reg == X29 || r.reg == XZR ? Reg(NoReg) : r.reg;
          },
      .general = order,
      .num_vectors = 32,
      .callee_saved = 0x3ffull << 19 | 1ull << X30 | 0xffull << (V0 + 8),
      .with_high_byte = 0,
  };
  return assignAsmRegisters(a, info);
}

std::string encodeInlineAsm(const ModuleInfo &m, AArch64Encoder &e, const InlineAsm &a, const Mem &block) {
  const AsmRegisters registers = assignAArch64AsmRegisters(a);
  if (!registers.error.empty())
    return registers.error;
  // x16 and x17 are for addresses far away.
  for (Reg r : registers.regs)
    if ((r == X16 || r == X17) && block.disp + a.blockSize() > 32760)
      return "operand in x16 or x17 of a function with a large frame";
  auto access = [&](Access kind, Reg r, unsigned size, int64_t offset) {
    Mem mem = block;
    mem.disp += offset;
    if (!AArch64Encoder::isValid(mem, size)) {
      e.instImm(ADD, true, X16, mem.base, mem.disp);
      mem = {.base = X16};
    }
    e.access(kind, r, size, mem);
  };
  const int64_t save = 16 * a.operands.size();
  for (size_t i = 0; i != registers.saved.size(); ++i)
    access(Access::Store, registers.saved[i], 8, save + 8 * i);
  OwnedVec<Argument> arguments;
  for (size_t i = 0; i != a.operands.size(); ++i) {
    const Operand &o = a.operands[i];
    const Reg r = registers.regs[i];
    Argument argument;
    if (o.kind == Operand::Immediate) {
      argument.kind = Argument::Immediate, argument.value = o.value;
    } else if (o.kind == Operand::Tied) {
      argument = arguments[o.value];
    } else if (o.kind == Operand::Memory) {
      argument.kind = Argument::Memory, argument.mem = {.base = r};
      access(Access::Load, r, 8, 16 * i);
    } else if (r != NoReg) {
      argument.kind = Argument::Register, argument.reg = r;
      if (o.is_read)
        access(Access::Load, r, asmOperandSize(a, i), 16 * i);
    }
    arguments.push(argument);
  }
  if (std::string error = AArch64Assembler(m, e, a.text, arguments, a.has_operands).run(); !error.empty())
    return error;
  for (size_t i = 0; i != a.operands.size(); ++i)
    if (a.operands[i].is_written && a.operands[i].kind != Operand::Flag)
      access(Access::Store, registers.regs[i], a.operands[i].size, 16 * i);
  // Behind the others, as x16 can be one of them.
  for (size_t i = 0; i != a.operands.size(); ++i)
    if (const Operand &o = a.operands[i]; o.kind == Operand::Flag) {
      const std::optional<uint32_t> cc = find(conditions, o.name);
      if (!cc || *cc > 13)
        return "condition '" + o.name + "'";
      Mem mem = block;
      mem.disp += 16 * i;
      if (!AArch64Encoder::isValid(mem, 1))
        return "condition as an operand of a function with a large frame";
      e.select(CSINC, false, X16, XZR, XZR, *cc ^ 1);
      e.access(Access::Store, X16, 1, mem);
    }
  for (size_t i = 0; i != registers.saved.size(); ++i)
    access(Access::Load, registers.saved[i], 8, save + 8 * i);
  return {};
}
} // namespace lamvil
