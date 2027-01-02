//===- X86Printer.cpp - Machine code as text ------------------------------===//
#include "Target/X86/X86Printer.h"
#include "Support/Containers.h"
#include "Target/X86/X86Encoder.h"
#include "Target/X86/X86VexRows.h"

#include <algorithm>
#include <cstring>
#include <string_view>

namespace lamvil {
namespace {
struct Row {
  std::string_view text;
  X86Inst inst;
};
constexpr Row rows[] = {
#define INST(Name, Text, Form, Prefix, Map, Byte, Ext) {Text, {X86Form::Form, Prefix, Map, Byte, Ext}},
#include "Target/X86/X86Insts.def"
};

constexpr unsigned num_keys = 4 * 256;
// The numbers of the rows for map << 8 | opcode: those in `list` from begin[key] to begin[key + 1], in their order.
struct RowIndex {
  uint16_t begin[num_keys + 1] = {};
  uint16_t list[2 * std::size(rows)] = {};
};
constexpr RowIndex row_index = [] {
  RowIndex index;
  auto for_each_key = [](auto use) {
    for (unsigned n = 0; n != std::size(rows); ++n) {
      const X86Inst &i = rows[n].inst;
      const unsigned key = i.map << 8 | i.byte;
      use(key, n);
      if (hasByteSize(i.form) && key & 1)
        use(key - 1, n);
    }
  };
  for_each_key([&](unsigned key, unsigned) { ++index.begin[key + 1]; });
  for (unsigned key = 0; key != num_keys; ++key)
    index.begin[key + 1] += index.begin[key];
  uint16_t end[num_keys] = {};
  std::copy_n(index.begin, num_keys, end);
  for_each_key([&](unsigned key, unsigned n) { index.list[end[key]++] = n; });
  return index;
}();

constexpr std::string_view alu_names[] = {"add", "or", "adc", "sbb", "and", "sub", "xor", "cmp"};
constexpr std::string_view conditions[] = {"o", "no", "b", "ae", "e", "ne", "be", "a",
                                           "s", "ns", "p", "np", "l", "ge", "le", "g"};
// Names of the table, which are those of AT&T syntax, and the ones of Intel syntax.
struct Renamed {
  std::string_view from, to;
};
constexpr Renamed renamed[] = {
    {"movzb", "movzx"},
    {"movzw", "movzx"},
    {"movsl", "movsxd"},
    {"cltd", "cdq"},
    {"cltq", "cdqe"},
    {"cwtl", "cwde"},
    {"cwtd", "cwd"},
    {"cqto", "cqo"},
    {"pushf", "pushfq"},
    {"popf", "popfq"},
    {"fucompi %st(1), %st", "fucomip st, st(1)"},
    {"faddp %st, %st(1)", "faddp st(1), st"},
    {"fmulp %st, %st(1)", "fmulp st(1), st"},
    {"fsubrp %st, %st(1)", "fsubp st(1), st"},
    {"fdivrp %st, %st(1)", "fdivp st(1), st"},
    {"fstp %st(0)", "fstp st(0)"},
};
// x87 instructions whose name in AT&T syntax has the size of the operand.
struct Sized {
  std::string_view from, to;
  uint8_t size;
};
constexpr Sized x87_names[] = {
    {"flds", "fld", 4},    {"fldl", "fld", 8},   {"fldt", "fld", 10},   {"fstps", "fstp", 4},   {"fstpl", "fstp", 8},
    {"fstpt", "fstp", 10}, {"fildl", "fild", 4}, {"fildll", "fild", 8}, {"fistpl", "fistp", 4}, {"fistpll", "fistp", 8},
};
// Shifts of a vector by a constant, by opcode - 0x71 and the reg field.
constexpr std::string_view vector_shifts[3][8] = {
    {"", "", "psrlw", "", "psraw", "", "psllw", ""},
    {"", "", "psrld", "", "psrad", "", "pslld", ""},
    {"", "", "psrlq", "psrldq", "", "", "psllq", "pslldq"},
};

class Printer {
  std::span<const uint8_t> bytes;
  const X86References &references;
  PrintedInstruction out;
  uint32_t at = 0;
  bool is_cut = false;

  // Prefixes.
  bool has_66 = false, has_fs = false, has_gs = false, is_locked = false, is_notrack = false, is_cs = false;
  // Whether the instruction writes memory in a way that allows the lock prefix.
  bool uses_lock = false;
  // 0xf2, 0xf3 or 0.
  uint8_t repeat = 0;
  uint8_t rex = 0;
  // The bits of the REX prefix that mean something, and 0x40 if the prefix itself does.
  uint8_t used_rex = 0;
  bool uses_66 = false, uses_repeat = false;
  // For an instruction of SSE in its form of AVX. `other`: the register that only the VEX prefix has.
  bool is_avx = false;
  std::string other;

  // The ModRM byte.
  uint8_t mod = 0, reg = 0, rm = 0;
  // The address of an operand in memory without its size. `{disp32} ` or the like belongs in front of the instruction.
  std::string address;
  std::string_view form;

  uint8_t next() {
    if (at < bytes.size())
      return bytes[at++];
    is_cut = true;
    return 0;
  }
  int64_t number(unsigned size);
  bool isWide() { return used_rex |= 8, rex & 8; }
  unsigned sizeOfOperands(bool is_byte);
  std::string registerName(unsigned n, unsigned size);
  static std::string xmm(unsigned n) { return "xmm" + std::to_string(n); }
  void readModRM();
  void readAddress(unsigned num_trailing);
  // The operand of the r/m field, after readModRM().
  std::string operand(unsigned size, unsigned num_trailing);
  std::string vectorOperand(unsigned size, unsigned num_trailing);
  std::string memory(unsigned size, unsigned num_trailing);
  std::string immediate(unsigned size, bool is_signed = true, int64_t *value = nullptr);

  void write(std::string_view name, std::initializer_list<std::string_view> operands = {});
  void jump(std::string_view name, unsigned size, unsigned short_size);
  bool printAlu(uint8_t opcode);
  bool printBase(uint8_t opcode);
  bool printExtended(uint8_t opcode);
  bool printCRC32(uint8_t map, uint8_t opcode);
  bool printRow(const Row &row);
  bool printFromTable(uint8_t map, uint8_t opcode);
  bool printVex();
  bool printAvx(uint8_t map, uint8_t prefix, uint8_t opcode, uint8_t n);

public:
  Printer(std::span<const uint8_t> bytes, const X86References &references) : bytes(bytes), references(references) {}
  PrintedInstruction run();
};
} // namespace

static std::string_view sizeName(unsigned size) {
  switch (size) {
  case 1:
    return "byte ptr ";
  case 2:
    return "word ptr ";
  case 4:
    return "dword ptr ";
  case 8:
    return "qword ptr ";
  case 10:
    return "tbyte ptr ";
  case 16:
    return "xmmword ptr ";
  case 32:
    return "ymmword ptr ";
  default:
    return "";
  }
}

int64_t Printer::number(unsigned size) {
  if (!size)
    return 0;
  uint64_t v = 0;
  for (unsigned i = 0; i != size; ++i)
    v |= uint64_t(next()) << 8 * i;
  return size == 8 ? int64_t(v) : int64_t(v << (64 - 8 * size)) >> (64 - 8 * size);
}

unsigned Printer::sizeOfOperands(bool is_byte) {
  if (is_byte)
    return 1;
  if (isWide())
    return 8;
  uses_66 |= has_66;
  return has_66 ? 2 : 4;
}

std::string Printer::registerName(unsigned n, unsigned size) {
  static constexpr std::string_view names[] = {"ax", "cx", "dx", "bx", "sp", "bp", "si", "di"};
  if (n >= 8)
    return "r" + std::to_string(n) + (size == 8 ? "" : size == 4 ? "d" : size == 2 ? "w" : "b");
  if (size == 1) {
    if (n >= 4)
      used_rex |= 0x40;
    if (n >= 4 && !rex)
      return std::string{names[n - 4][0], 'h'};
    return n < 4 ? std::string{names[n][0], 'l'} : std::string(names[n]) + "l";
  }
  return (size == 8 ? "r" : size == 4 ? "e" : "") + std::string(names[n]);
}

void Printer::readModRM() {
  const uint8_t x = next();
  used_rex |= 4;
  mod = x >> 6, reg = (x >> 3 & 7) | (rex & 4) << 1, rm = x & 7;
  if (mod == 3)
    used_rex |= 1, rm |= (rex & 1) << 3;
}

// Reads what follows the ModRM byte. Behind it, the instruction has `num_trailing` bytes more.
void Printer::readAddress(unsigned num_trailing) {
  int base = rm | (rex & 1) << 3, index = -1;
  unsigned scale = 1;
  used_rex |= 1;
  bool is_rip = false;
  if (rm == 4) {
    const uint8_t sib = next();
    scale = 1u << (sib >> 6);
    used_rex |= 2;
    index = (sib >> 3 & 7) | (rex & 2) << 2;
    base = (sib & 7) | (rex & 1) << 3;
    if (index == 4) {
      index = -1;
      // Without an index, only an address without a base and one that is rsp or r12 need the byte.
      out.is_exact &= scale == 1 && ((base & 7) == 4 || (mod == 0 && (base & 7) == 5));
    }
    if (mod == 0 && (base & 7) == 5)
      base = -1;
  } else if (mod == 0 && rm == 5) {
    base = -1, is_rip = true;
  }
  const unsigned size = mod == 1 ? 1 : mod == 2 || base < 0 ? 4 : 0;
  const uint32_t disp_at = at;
  const int64_t disp = number(size);
  const std::string symbol = size == 4 ? references.symbol(disp_at, is_rip ? 4 + num_trailing : 0) : "";
  address = has_fs ? "fs:[" : has_gs ? "gs:[" : "[";
  auto add = [&, is_first = true](const std::string &s) mutable {
    address += (is_first ? "" : " + ") + s;
    is_first = false;
  };
  if (is_rip)
    add("rip");
  if (base >= 0)
    add(registerName(base, 8));
  if (index >= 0)
    add((scale != 1 || base < 0 ? std::to_string(scale) + "*" : "") + registerName(index, 8));
  if (!symbol.empty()) {
    add(symbol);
  } else if (is_rip || base < 0 || disp) {
    if (is_rip || base >= 0 || index >= 0)
      address += disp < 0 ? " - " : " + ";
    else if (disp < 0)
      address += "-";
    address += std::to_string(disp < 0 ? -disp : disp);
  }
  address += "]";
  if (base >= 0 && symbol.empty()) {
    const unsigned needed = !disp && (base & 7) != 5 ? 0 : disp == int8_t(disp) ? 1 : 4;
    form = size == needed ? "" : size == 1 ? "{disp8} " : "{disp32} ";
  }
}

std::string Printer::memory(unsigned size, unsigned num_trailing) {
  readAddress(num_trailing);
  return std::string(sizeName(size)) + address;
}
std::string Printer::operand(unsigned size, unsigned num_trailing) {
  return mod == 3 ? registerName(rm, size) : memory(size, num_trailing);
}
std::string Printer::vectorOperand(unsigned size, unsigned num_trailing) {
  return mod == 3 ? xmm(rm) : memory(size, num_trailing);
}

std::string Printer::immediate(unsigned size, bool is_signed, int64_t *value) {
  const uint32_t begin = at;
  const int64_t v = number(size);
  if (size >= 4)
    if (const std::string s = references.symbol(begin, 0); !s.empty()) {
      // No form with a smaller operand has room for an address.
      if (value)
        *value = INT64_MIN;
      return "offset " + s;
    }
  if (value)
    *value = v;
  return std::to_string(is_signed ? v : int64_t(uint8_t(v)));
}

// The operands are in the order of Intel syntax.
void Printer::write(std::string_view name, std::initializer_list<std::string_view> operands) {
  if (is_locked) {
    uses_lock =
        !address.empty() && operands.size() && operands.begin()->ends_with(address) &&
        is_contained<std::string_view>({"add", "or", "adc", "sbb", "and", "sub", "xor", "not", "neg", "inc", "dec",
                                        "bts", "btr", "btc", "xadd", "xchg", "cmpxchg", "cmpxchg8b", "cmpxchg16b"},
                                       name);
    out.text = "lock ";
  }
  out.text += form;
  if (is_avx)
    out.text += 'v';
  out.text += name;
  std::string_view separator = " ";
  auto add = [&](std::string_view s) {
    out.text += separator;
    out.text += s;
    separator = ", ";
  };
  for (const std::string_view s : operands) {
    add(s);
    // Behind the result: vaddps xmm0, xmm1, xmm2
    if (!other.empty())
      add(std::exchange(other, {}));
  }
}

// `short_size`: the size of the form with a distance of one byte, or 0 if there is none.
void Printer::jump(std::string_view name, unsigned size, unsigned short_size) {
  const uint32_t begin = at;
  const int64_t distance = number(size);
  if (size == 4)
    if (const std::string s = references.symbol(begin, 4); !s.empty()) {
      out.excess = short_size ? at - short_size : 0;
      return write(name, {s});
    }
  out.is_jump = true;
  out.distance = distance + at;
  out.excess = size == 4 && short_size ? at - short_size : 0;
  write(name, {references.label(out.distance)});
}

bool Printer::printAlu(uint8_t opcode) {
  const std::string_view name = alu_names[opcode >> 3];
  const unsigned size = sizeOfOperands(!(opcode & 1));
  if (opcode & 4) {
    int64_t v;
    const std::string imm = immediate(std::min(size, 4u), true, &v);
    out.is_exact &= size == 1 || v != int8_t(v);
    return write(name, {registerName(0, size), imm}), true;
  }
  readModRM();
  const std::string other = operand(size, 0), r = registerName(reg, size);
  if (opcode & 2) {
    out.is_exact &= mod != 3;
    write(name, {r, other});
  } else {
    write(name, {other, r});
  }
  return true;
}

// Opcodes of one byte that are no row of the table or have a shorter form. Returns false for others.
bool Printer::printBase(uint8_t opcode) {
  if (opcode < 0x40 && (opcode & 7) < 6)
    return printAlu(opcode);
  auto low_register = [&] { return used_rex |= 1, unsigned(opcode & 7) | (rex & 1) << 3; };
  switch (opcode) {
  case 0x50 ... 0x5f:
    uses_66 |= has_66, out.is_exact &= !has_66;
    return write(opcode < 0x58 ? "push" : "pop", {registerName(low_register(), has_66 ? 2 : 8)}), true;
  case 0x68:
  case 0x6a: {
    int64_t v;
    const std::string imm = immediate(opcode == 0x68 ? 4 : 1, true, &v);
    out.is_exact &= opcode == 0x6a || v != int8_t(v);
    return write("push", {imm}), true;
  }
  case 0x69:
  case 0x6b: {
    const unsigned size = sizeOfOperands(false), imm_size = opcode == 0x6b ? 1 : std::min(size, 4u);
    readModRM();
    const std::string from = operand(size, imm_size);
    int64_t v;
    const std::string imm = immediate(imm_size, true, &v);
    out.is_exact &= opcode == 0x6b || v != int8_t(v);
    return write("imul", {registerName(reg, size), from, imm}), true;
  }
  case 0x70 ... 0x7f:
    return jump("j" + std::string(conditions[opcode & 15]), 1, 2), true;
  case 0x80:
  case 0x81:
  case 0x83: {
    const unsigned size = sizeOfOperands(opcode == 0x80), imm_size = opcode == 0x81 ? std::min(size, 4u) : 1;
    readModRM();
    const std::string to = operand(size, imm_size);
    int64_t v;
    const std::string imm = immediate(imm_size, true, &v);
    const bool is_rax = mod == 3 && rm == 0;
    out.is_exact &= opcode == 0x83 || (!is_rax && (opcode == 0x80 || v != int8_t(v)));
    return write(alu_names[reg & 7], {to, imm}), true;
  }
  case 0x8f:
    readModRM();
    out.is_exact &= mod != 3;
    return !(reg & 7) && (write("pop", {operand(8, 0)}), true);
  case 0xa8:
  case 0xa9: {
    const unsigned size = sizeOfOperands(opcode == 0xa8);
    const std::string imm = immediate(std::min(size, 4u));
    return write("test", {registerName(0, size), imm}), true;
  }
  case 0xb0 ... 0xbf: {
    const bool is_byte = opcode < 0xb8;
    const unsigned size = sizeOfOperands(is_byte);
    const std::string to = registerName(low_register(), size), imm = immediate(size);
    return write(size == 8 ? "movabs" : "mov", {to, imm}), true;
  }
  case 0xc0:
  case 0xc1:
  case 0xd0:
  case 0xd1: {
    static constexpr std::string_view names[] = {"rol", "ror", "rcl", "rcr", "shl", "shr", "", "sar"};
    const unsigned size = sizeOfOperands(!(opcode & 1));
    const bool has_count = opcode < 0xd0;
    readModRM();
    const std::string to = operand(size, has_count);
    int64_t v = 0;
    const std::string imm = has_count ? immediate(1, false, &v) : "1";
    out.is_exact &= v != 1;
    return !names[reg & 7].empty() && (write(names[reg & 7], {to, imm}), true);
  }
  case 0xdf:
    return next() == 0xe0 && (write("fnstsw", {"ax"}), true);
  case 0xcd:
    return write("int", {immediate(1, false)}), true;
  case 0xe8:
    return jump("call", 4, 0), true;
  case 0xe9:
    return jump("jmp", 4, 2), true;
  case 0xeb:
    return jump("jmp", 1, 2), true;
  case 0xff:
    readModRM();
    if ((reg & 7) != 6)
      return false;
    out.is_exact &= mod != 3;
    return write("push", {operand(8, 0)}), true;
  default:
    return false;
  }
}

// The same for those behind 0x0f.
// crc32, whose two operands differ in size, so that it has no row in X86Insts.def.
bool Printer::printCRC32(uint8_t map, uint8_t opcode) {
  if (map != 2 || repeat != 0xf2 || (opcode != 0xf0 && opcode != 0xf1))
    return false;
  const unsigned size = sizeOfOperands(opcode == 0xf0), to = isWide() ? 8 : 4;
  readModRM();
  uses_repeat = true;
  const std::string from = operand(size, 0);
  return write("crc32", {registerName(reg, to), from}), true;
}

bool Printer::printExtended(uint8_t opcode) {
  switch (opcode) {
  case 0x1f: {
    const unsigned size = sizeOfOperands(false);
    readModRM();
    // Nops are longer than their operands need.
    out.is_exact = false;
    return !(reg & 7) && (write("nop", {operand(size, 0)}), true);
  }
  case 0x40 ... 0x4f: {
    const unsigned size = sizeOfOperands(false);
    readModRM();
    const std::string from = operand(size, 0);
    return write("cmov" + std::string(conditions[opcode & 15]), {registerName(reg, size), from}), true;
  }
  case 0x71 ... 0x73: {
    readModRM();
    const std::string_view name = vector_shifts[opcode - 0x71][reg & 7];
    if (!has_66 || mod != 3 || name.empty())
      return false;
    uses_66 = true;
    const std::string from = xmm(rm), count = immediate(1, false);
    return is_avx ? write(name, {std::exchange(other, {}), from, count}) : write(name, {from, count}), true;
  }
  case 0x80 ... 0x8f:
    return jump("j" + std::string(conditions[opcode & 15]), 4, 2), true;
  case 0x90 ... 0x9f:
    readModRM();
    out.is_exact &= !(reg & 7);
    return write("set" + std::string(conditions[opcode & 15]), {operand(1, 0)}), true;
  case 0xc4:
  case 0xc5: {
    if (!has_66)
      return false;
    uses_66 = true;
    readModRM();
    if (opcode == 0xc5 && mod != 3)
      return false;
    const std::string from = opcode == 0xc5 ? xmm(rm) : mod == 3 ? registerName(rm, 4) : memory(2, 1);
    const std::string to = opcode == 0xc5 ? registerName(reg, 4) : xmm(reg);
    return write(opcode == 0xc4 ? "pinsrw" : "pextrw", {to, from, immediate(1, false)}), true;
  }
  case 0xc8 ... 0xcf:
    used_rex |= 1;
    return write("bswap", {registerName(unsigned(opcode & 7) | (rex & 1) << 3, isWide() ? 8 : 4)}), true;
  default:
    return false;
  }
}

// The size of an operand in memory for an instruction with an xmm register.
static unsigned vectorSize(std::string_view name) {
  if (name == "cvtps2pd" || name == "cvtdq2pd" || name == "movq" || name == "movhpd" || name == "movlpd")
    return 8;
  if (name.starts_with("cvt")) {
    const std::string_view from = name.substr(name.starts_with("cvtt") ? 4 : 3, 2);
    return from == "ss" ? 4 : from == "sd" ? 8 : 16;
  }
  // pmovsxbd reads four elements of 8 bits.
  if (name.starts_with("pmovsx") || name.starts_with("pmovzx")) {
    auto size_of = [](char c) { return c == 'b' ? 1 : c == 'w' ? 2 : c == 'd' ? 4 : 8; };
    return 16 * size_of(name[6]) / size_of(name[7]);
  }
  // packssdw and the like are no scalar instructions.
  if (name[0] == 'p')
    return 16;
  return name.ends_with("ss") ? 4 : name.ends_with("sd") ? 8 : 16;
}

// The instruction of the row, whose opcode was read.
bool Printer::printRow(const Row &row) {
  using F = X86Form;
  const X86Inst &i = row.inst;
  const F f = i.form;
  uses_66 |= i.prefix == 0x66, uses_repeat |= i.prefix == 0xf2 || i.prefix == 0xf3;
  std::string_view name = row.text;
  unsigned x87_size = 0;
  for (const Renamed &r : renamed)
    if (r.from == name && (f != F::NONE || name != "movsl"))
      name = r.to;
  for (const Sized &s : x87_names)
    if (s.from == name) {
      name = s.to, x87_size = s.size;
      break;
    }
  if (f == F::NONE) {
    // String operations.
    if (repeat && !uses_repeat) {
      const bool compares = name.starts_with("cmps") || name.starts_with("scas");
      if (!compares && !name.starts_with("movs") && !name.starts_with("stos") && !name.starts_with("lods"))
        return false;
      uses_repeat = true;
      form = repeat == 0xf2 ? "repne " : compares ? "repe " : "rep ";
    }
    if (name.size() == 5 && name[4] == 'l' && name != "cpuid")
      return write(std::string(name.substr(0, 4)) + "d"), true;
    return write(name), true;
  }
  if (f == F::EXT)
    return write(name), true;

  const bool has_imm = f == F::MI || f == F::MI8 || f == F::WMI8 || f == F::MRI8 || f == F::VVI8 || f == F::GVSI8;
  unsigned size = 0;
  if (f == F::CTL)
    size = 8;
  else if (f == F::WMEM)
    isWide();
  else if (f == F::VG || f == F::GV || f == F::GVS || f == F::GVSI8)
    size = isWide() ? 8 : 4;
  else if (f != F::MEM && f != F::VV && f != F::VVS && f != F::VVI8 && f != F::GX)
    size = sizeOfOperands(hasByteSize(f) && !(bytes[at - 2] & 1));
  const unsigned imm_size = f == F::MI ? std::min(size, 4u) : has_imm;
  const bool is_reg = mod == 3;
  const unsigned r = reg, m = rm;
  switch (f) {
  case F::RM:
  case F::WRM: {
    if (name == "lea" && is_reg)
      return false;
    const std::string from = operand(name == "lea" ? 0 : size, 0);
    // clang and gas choose MR between registers, and another order for xchg.
    out.is_exact &= !is_reg || f == F::WRM;
    if (name == "xchg")
      return write(name, {from, registerName(r, size)}), true;
    return write(name, {registerName(r, size), from}), true;
  }
  case F::MR:
  case F::WMR:
    return write(name, {operand(size, 0), registerName(r, size)}), true;
  case F::MRI8: {
    const std::string to = operand(size, 1);
    return write(name, {to, registerName(r, size), immediate(1, false)}), true;
  }
  case F::MRCL:
    return write(name, {operand(size, 0), registerName(r, size), "cl"}), true;
  case F::MCL:
    return write(name, {operand(size, 0), "cl"}), true;
  case F::M:
    return write(name, {operand(size, 0)}), true;
  case F::MI:
  case F::MI8:
  case F::WMI8: {
    const std::string to = operand(size, imm_size);
    const std::string imm = immediate(imm_size, f == F::MI);
    // mov and test have shorter forms for registers and rax.
    if (is_reg && f == F::MI)
      out.is_exact &= name == "mov" ? size == 8 : m != 0;
    return write(name, {to, imm}), true;
  }
  case F::X8:
  case F::X16:
  case F::X32: {
    const unsigned from = f == F::X8 ? 1 : f == F::X16 ? 2 : 4;
    if (size <= from)
      return false;
    const std::string source = operand(from, 0);
    return write(name == "movsb" || name == "movsw" ? "movsx" : name, {registerName(r, size), source}), true;
  }
  case F::CTL:
    return write(name, {operand(8, 0)}), true;
  case F::MEM:
  case F::WMEM:
    return !is_reg && (write(name, {memory(x87_size, 0)}), true);
  case F::VV:
    return write(name, {xmm(r), vectorOperand(vectorSize(name), 0)}), true;
  case F::VVS:
    out.is_exact &= !is_reg;
    return write(name, {vectorOperand(vectorSize(name), 0), xmm(r)}), true;
  case F::VVI8: {
    const std::string from = vectorOperand(vectorSize(name), 1);
    return write(name, {xmm(r), from, immediate(1, false)}), true;
  }
  case F::VG:
  case F::GVS: {
    const bool is_move = name == "movd";
    // movq between xmm and memory has another opcode.
    out.is_exact &= !is_move || size == 4 || is_reg;
    const std::string other = operand(size, 0);
    name = is_move && size == 8 ? "movq" : name;
    return f == F::VG ? write(name, {xmm(r), other}) : write(name, {other, xmm(r)}), true;
  }
  case F::GVSI8: {
    const std::string to = operand(name == "pextrb" && !is_reg ? 1 : size, 1);
    return write(name == "pextrd" && size == 8 ? "pextrq" : name, {to, xmm(r), immediate(1, false)}), true;
  }
  case F::GV:
    return write(name, {registerName(r, size), vectorOperand(vectorSize(name), 0)}), true;
  case F::GX:
    return is_reg && (write(name, {registerName(r, 4), xmm(m)}), true);
  default:
    return false;
  }
}

// `opcode` is the last byte that was read.
bool Printer::printFromTable(uint8_t map, uint8_t opcode) {
  if (map == 3 && has_66 && (opcode == 0x20 || opcode == 0x22)) {
    uses_66 = true;
    readModRM();
    const unsigned size = rex & 8 ? 8 : mod == 3 || opcode == 0x22 ? 4 : 1;
    const std::string from = operand(size, 1);
    return write(opcode == 0x20 ? "pinsrb"
                 : size == 8    ? "pinsrq"
                                : "pinsrd",
                 {xmm(reg), from, immediate(1, false)}),
           true;
  }
  const uint8_t modrm = at < bytes.size() ? bytes[at] : 0;
  const Row *found = nullptr;
  const unsigned key = map << 8 | opcode;
  for (unsigned n = row_index.begin[key]; n != row_index.begin[key + 1]; ++n) {
    const Row &row = rows[row_index.list[n]];
    const X86Inst &i = row.inst;
    using F = X86Form;
    const F f = i.form;
    // Prefixes that choose the instruction.
    if (i.prefix == 0x48 ? !(rex & 8) : i.prefix == 0x66 ? !has_66 : i.prefix && i.prefix != repeat)
      continue;
    const bool has_digit = f == F::M || f == F::MI || f == F::MI8 || f == F::WMI8 || f == F::MCL || f == F::CTL ||
                           f == F::MEM || f == F::WMEM;
    if ((has_digit && i.ext != (modrm >> 3 & 7)) || (f == F::EXT && i.ext != modrm) ||
        ((f == F::MEM || f == F::WMEM) && modrm >> 6 == 3) || (f == F::WMEM && !(rex & 8)))
      continue;
    // An instruction with a prefix of its own or REX.W is a better match.
    if (!found || (i.prefix && !found->inst.prefix) || (i.form == F::WMEM && found->inst.form == F::MEM))
      found = &row;
  }
  if (!found)
    return false;
  if (found->inst.prefix == 0x48)
    used_rex |= 8;
  if (found->inst.form == X86Form::EXT)
    next();
  else if (found->inst.form != X86Form::NONE)
    readModRM();
  return printRow(*found);
}

// Whether the form of AVX of an instruction of SSE reads a register more than ModRM has.
static bool hasThirdRegister(uint8_t map, uint8_t prefix, uint8_t opcode, bool is_mem) {
  const bool is_scalar = prefix == 0xf2 || prefix == 0xf3;
  auto is_in = [&](uint8_t first, uint8_t last) { return opcode >= first && opcode <= last; };
  if (map == 2)
    return !(opcode == 0x17 || is_in(0x1c, 0x1e) || is_in(0x20, 0x25) || opcode == 0x2a || is_in(0x30, 0x35) ||
             opcode == 0x41 || opcode == 0xdb);
  if (map == 3)
    return !(is_in(0x08, 0x09) || is_in(0x14, 0x17) || is_in(0x60, 0x63) || opcode == 0xdf);
  switch (opcode) {
  case 0x10:
  case 0x11:
    return is_scalar && !is_mem;
  case 0x12:
  case 0x16:
    return !is_scalar;
  case 0x2a:
  case 0x51 ... 0x53:
  case 0x5a:
    return is_scalar;
  case 0x13:
  case 0x17:
  case 0x28 ... 0x29:
  case 0x2b ... 0x2f:
  case 0x50:
  case 0x5b:
  case 0x6e ... 0x70:
  case 0x7e ... 0x7f:
  case 0xc5:
  case 0xd6 ... 0xd7:
  case 0xe6 ... 0xe7:
  case 0xf0:
  case 0xf7:
    return false;
  default:
    return true;
  }
}

// An instruction of AVX by the row of SSE. `n`: the register in the prefix.
bool Printer::printAvx(uint8_t map, uint8_t prefix, uint8_t opcode, uint8_t n) {
  is_avx = true;
  if (hasThirdRegister(map, prefix, opcode, at < bytes.size() && bytes[at] >> 6 != 3))
    other = xmm(n);
  has_66 = prefix == 0x66, repeat = prefix == 0x66 ? 0 : prefix;
  const uint32_t behind_opcode = at;
  if (map == 1 && printExtended(opcode))
    return true;
  at = behind_opcode;
  return printFromTable(map, opcode);
}

// The instruction with a VEX prefix, in which the bits of registers are inverted.
bool Printer::printVex() {
  const bool is_short = next() == 0xc5;
  const uint8_t first = next(), second = is_short ? first : next();
  const uint8_t map = is_short ? 1 : first & 31, n = ~second >> 3 & 15;
  const bool is_wide = !is_short && second >> 7;
  rex = (is_short ? ~first >> 5 & 4 : ~first >> 5 & 7) | is_wide << 3;
  const unsigned bytes = second & 4 ? 32 : 16, size = is_wide ? 8 : 4;
  const uint8_t opcode = next(), digit = at < this->bytes.size() ? this->bytes[at] >> 3 & 7 : 0;
  constexpr uint8_t prefixes[] = {0, 0x66, 0xf3, 0xf2};
  const uint8_t prefix = prefixes[second & 3];
  const VexRow *found = nullptr;
  for (const VexRow &r : vex_rows)
    if (r.prefixes & VexRow::VEX && r.map == map && r.byte == opcode && r.prefix == prefix &&
        ((r.operands != VexRow::Shift && r.operands != VexRow::Digit) || r.ext == digit))
      found = &r;
  if (map == 2 && prefix == 0x66 && opcode >= 0x98 && opcode <= 0xbf && opcode & 8) {
    // vfmadd213sd
    constexpr std::string_view operations[] = {"vfmadd", "vfmsub", "vfnmadd", "vfnmsub"},
                               orders[] = {"132", "213", "231"};
    const bool is_scalar = opcode & 1;
    std::string name(operations[opcode >> 1 & 3]);
    name.append(orders[(opcode >> 4) - 9]).append(is_scalar ? "s" : "p").append(is_wide ? "d" : "s");
    readModRM();
    used_rex = 15;
    const std::string from = mod == 3 ? xmm(rm) : memory(is_scalar ? size : 16, 0);
    return write(name, {xmm(reg), xmm(n), from}), bytes == 16;
  }
  if (!found)
    return bytes == 16 && printAvx(map, prefix, opcode, n);
  const VexRow &r = *found;
  if (r.operands == VexRow::None)
    return write(r.name), bytes == 16;
  readModRM();
  used_rex = 15;
  auto vector = [](unsigned r, unsigned r_bytes) { return (r_bytes == 32 ? "ymm" : "xmm") + std::to_string(r); };
  auto operand_of = [&](unsigned n_bytes, unsigned n_trailing) {
    return mod == 3 ? vector(rm, n_bytes) : memory(n_bytes, n_trailing);
  };
  switch (r.operands) {
  case VexRow::Load:
    // Assemblers prefer the opcode of the store if that makes the prefix shorter.
    out.is_exact &= mod != 3 || rm < 8 || reg >= 8;
    return write(r.name, {vector(reg, bytes), operand_of(bytes, 0)}), true;
  case VexRow::Store:
    out.is_exact &= mod != 3 || (rm < 8 && reg >= 8);
    return write(r.name, {operand_of(bytes, 0), vector(reg, bytes)}), true;
  case VexRow::Part:
    return write(r.name, {vector(reg, bytes), mod == 3 ? vector(rm, 16) : memory(r.size, 0)}), true;
  case VexRow::Three:
  case VexRow::Compare: {
    std::string name(r.name);
    if (is_wide)
      name.back() = 'q'; // vpsllvd => vpsllvq
    return write(name, {vector(reg, bytes), vector(n, bytes), operand_of(bytes, 0)}), true;
  }
  case VexRow::Shift: {
    const std::string from = operand_of(bytes, 1);
    return write(r.name, {vector(n, bytes), from, immediate(1, false)}), true;
  }
  case VexRow::Blend: {
    const std::string from = operand_of(bytes, 1);
    return write(r.name, {vector(reg, bytes), vector(n, bytes), from, vector(next() >> 4, bytes)}), true;
  }
  case VexRow::General:
    return write(r.name, {registerName(reg, size), registerName(n, size), operand(size, 0)}), true;
  case VexRow::Count:
    return write(r.name, {registerName(reg, size), operand(size, 0), registerName(n, size)}), true;
  case VexRow::Digit:
    return write(r.name, {registerName(n, size), operand(size, 0)}), true;
  default:
    return false;
  }
}

PrintedInstruction Printer::run() {
  out.is_exact = true;
  for (bool is_prefix = true; is_prefix;) {
    const uint8_t x = at < bytes.size() ? bytes[at] : 0;
    bool *const flag = x == 0x66   ? &has_66
                       : x == 0x64 ? &has_fs
                       : x == 0x65 ? &has_gs
                       : x == 0xf0 ? &is_locked
                       : x == 0x3e ? &is_notrack
                       : x == 0x2e ? &is_cs
                                   : nullptr;
    is_prefix = flag ? !std::exchange(*flag, true) : (x == 0xf2 || x == 0xf3) && !repeat;
    if (is_prefix && !flag)
      repeat = x;
    at += is_prefix;
  }
  if (at < bytes.size() && (bytes[at] == 0xc4 || bytes[at] == 0xc5)) {
    const bool is_known = !has_66 && !repeat && !is_locked && printVex() && !is_cut;
    out.size = at;
    return is_known ? std::move(out) : PrintedInstruction();
  }
  if (at < bytes.size() && bytes[at] >> 4 == 4)
    rex = bytes[at++];
  uint8_t opcode = next(), map = 0;
  if (opcode == 0x0f) {
    opcode = next(), map = 1;
    if (opcode == 0x38 || opcode == 0x3a)
      map = opcode == 0x38 ? 2 : 3, opcode = next();
  }
  const uint32_t behind_opcode = at;
  const PrintedInstruction empty = out;
  bool is_known = map == 0 ? printBase(opcode) : map == 1 ? printExtended(opcode) : printCRC32(map, opcode);
  if (!is_known && !is_cut) {
    at = behind_opcode, out = empty, form = {}, used_rex = 0, uses_66 = uses_repeat = uses_lock = false;
    is_known = printFromTable(map, opcode);
  }
  out.size = at;
  if (!is_known || is_cut)
    return {};
  // The code for thread-local variables has an lea and a call with prefixes that do nothing.
  const bool is_padded = map == 0 && (opcode == 0x8d || opcode == 0xe8);
  if (is_padded && rex == 0x48 && !(used_rex & 8))
    out.text.insert(0, "rex64 "), used_rex |= 8;
  // In front of a call or a jump of a thunk.
  const bool is_branch = map == 0 && (opcode == 0xe8 || opcode == 0xe9);
  if (is_cs && is_branch)
    out.text.insert(0, "cs ");
  const bool is_indirect_jump =
      map == 0 && opcode == 0xff && (out.text.starts_with("jmp ") || out.text.starts_with("call "));
  if (is_indirect_jump && is_notrack)
    out.text.insert(0, "notrack ");
  if (is_padded && has_66 && !uses_66)
    out.text.insert(0, "data16 "), uses_66 = true;
  if ((has_66 && !uses_66) || (repeat && !uses_repeat) || (is_locked && !uses_lock) ||
      (is_notrack && !is_indirect_jump) || (is_cs && !is_branch) || ((has_fs || has_gs) && address.empty()) ||
      (rex & ~used_rex & 0xf) || (rex == 0x40 && !(used_rex & 0x40)))
    return {};
  return std::move(out);
}

PrintedInstruction printInstruction(std::span<const uint8_t> bytes, const X86References &references) {
  return Printer(bytes, references).run();
}

uint32_t sizeOfNop(std::span<const uint8_t> bytes) {
  uint32_t at = 0;
  while (at < bytes.size() && (bytes[at] == 0x66 || bytes[at] == 0x2e))
    ++at;
  if (at < bytes.size() && bytes[at] == 0x90)
    return at + 1;
  if (at + 2 >= bytes.size() || bytes[at] != 0x0f || bytes[at + 1] != 0x1f)
    return 0;
  const uint8_t modrm = bytes[at + 2];
  const uint32_t size = at + 3 + (modrm >> 6 != 3 && (modrm & 7) == 4) +
                        (modrm >> 6 == 1   ? 1
                         : modrm >> 6 == 2 ? 4
                                           : 0);
  return size <= bytes.size() && modrm >> 6 != 3 && (modrm & 7) != 5 ? size : 0;
}
} // namespace lamvil
