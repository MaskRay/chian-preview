//===- encoder-test.cpp - Every instruction form as text and bytes --------===//
// encoder-test OUT.s OUT.enc: `llvm-mc -show-encoding OUT.s` must print the
// encodings of the second file. The assembler for inline assembly must make the
// same of the lines.
#include "Target/X86/X86Assembler.h"
#include <cstdio>
#include <string>
#include <vector>

using namespace lamvil;

namespace {
struct Row {
  const char *name;
  std::string text;
  X86Inst inst;
};
const Row rows[] = {
#define INST(Name, Text, Form, Prefix, Map, Byte, Ext) {#Name, Text, {X86Form::Form, Prefix, Map, Byte, Ext}},
#include "Target/X86/X86Insts.def"
};

const char *const names64[] = {"rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi"};
const char *const names8[] = {"al", "cl", "dl", "bl", "spl", "bpl", "sil", "dil"};

std::string reg(Reg r, unsigned size) {
  if (isXMM(r))
    return "%xmm" + std::to_string(r - XMM0);
  if (r >= R8)
    return "%r" + std::to_string(r) + (size == 8 ? "" : size == 4 ? "d" : size == 2 ? "w" : "b");
  std::string s = names64[r];
  if (size == 1)
    return std::string("%") + names8[r];
  if (size == 4)
    s[0] = 'e';
  return "%" + (size == 2 ? s.substr(1) : s);
}

std::string mem(const Mem &m) {
  std::string s = m.segment == Segment::FS ? "%fs:" : m.segment == Segment::GS ? "%gs:" : "";
  if (m.disp || m.base == NoReg)
    s += std::to_string(m.disp);
  if (m.base == NoReg)
    return s;
  s += "(" + reg(m.base, 8);
  if (m.index != NoReg)
    s += "," + reg(m.index, 8) + "," + std::to_string(m.scale);
  return s + ")";
}

std::string imm(int64_t v) { return "$" + std::to_string(v); }
char suffix(unsigned size) { return size == 8 ? 'q' : size == 4 ? 'l' : size == 2 ? 'w' : 'b'; }

class Test {
  const ModuleInfo m;
  FILE *text, *encodings;
  X86Encoder e;
  uint32_t printed = 0;
  std::string last;
  std::vector<Mem> mems;

  // Before the instruction is encoded; also ends the line of the last one.
  void line(const std::string &s) {
    flush();
    fprintf(text, "%s\n", s.c_str());
    last = s;
  }
  void flush() {
    if (printed == e.offset())
      return;
    X86Encoder other;
    const std::string error = Assembler(m, other, last, /*is_file=*/false).run();
    // The assembler has no .s and no x87 registers.
    if (last.find(".s ") == last.npos && last.find("%st") == last.npos &&
        (!error.empty() || !std::equal(other.code.begin(), other.code.end(), e.code.begin() + printed, e.code.end())))
      ++num_errors <= 20 && printf("%s: %s\n", last.c_str(), error.empty() ? "differs" : error.c_str());
    for (const char *sep = "["; printed != e.offset(); ++printed, sep = ",")
      fprintf(encodings, "%s0x%02x", sep, e.code[printed]);
    fputs("]\n", encodings);
  }
  void one(const Row &row, unsigned size);
  void helpers();

public:
  int num_errors = 0;
  Test(FILE *text, FILE *encodings) : text(text), encodings(encodings) {}
  void run();
};
} // namespace

// Every register as either operand, and every address with some registers.
void Test::one(const Row &row, unsigned size) {
  using F = X86Form;
  F f = row.inst.form;
  bool vector_reg = f == F::VV || f == F::VVS || f == F::VVI8 || f == F::VG || f == F::GVS || f == F::GVSI8;
  bool vector_rm = f == F::VV || f == F::VVS || f == F::VVI8 || f == F::GV || f == F::GX;
  bool has_reg = !(f == F::M || f == F::MCL || f == F::MI || f == F::MI8 || f == F::WMI8 || f == F::CTL ||
                   f == F::MEM || f == F::WMEM);
  bool reg_is_source =
      f == F::MR || f == F::WMR || f == F::MRI8 || f == F::MRCL || f == F::VVS || f == F::GVS || f == F::GVSI8;
  unsigned rm_size = f == F::X8 ? 1 : f == F::X16 ? 2 : f == F::X32 ? 4 : f == F::CTL ? 8 : size;
  std::string op = row.text;
  if (f == F::MEM || f == F::WMEM || f == F::GX)
    ;
  else if (f == F::CTL)
    op += "q *";
  else if ((f == F::VG || f == F::GVS) && row.text == "movd")
    op = size == 8 ? "movq" : "movd";
  else if (f == F::GVSI8)
    op = size == 8 ? "pextrq" : row.text;
  else if (!vector_rm || f == F::GV)
    op += suffix(size);
  // Two encodings move between registers; .s names the one that is less common.
  std::string plain_op = op;
  if (f == F::VVS || (f == F::RM && row.text == "mov"))
    op += ".s";
  std::vector<int64_t> imms{0};
  if (f == F::MI)
    imms = {5, size == 1 ? 100 : 1000, -3};
  else if (f == F::MI8 || f == F::MRI8 || f == F::WMI8 || f == F::VVI8 || f == F::GVSI8)
    imms = {1, 5};
  bool has_imm = imms.size() > 1;
  auto emit = [&](Reg r, const std::string &rm, auto operand) {
    for (int64_t v : imms) {
      std::string s = op + (f == F::CTL ? "" : " ");
      if (has_imm)
        s += imm(v) + ", ";
      if (f == F::MCL || f == F::MRCL)
        s += "%cl, ";
      std::string rs = has_reg ? reg(r, size) : "";
      s += !has_reg ? rm : reg_is_source ? rs + ", " + rm : rm + ", " + rs;
      line(s);
      if (has_imm)
        e.instImm(row.inst, size, has_reg ? r : Reg(NoReg), operand, v);
      else
        e.inst(row.inst, size, has_reg ? r : Reg(NoReg), operand);
    }
  };
  bool is_load_of_address = row.text == "lea";
  // movImm and movsd are shorter than these.
  bool skip_reg = f == F::MEM || f == F::WMEM || is_load_of_address || (f == F::MI && row.text == "mov" && size < 8);
  bool skip_mem = f == F::GX || ((f == F::VG || f == F::GVS) && row.text == "movd");
  for (Reg n = 0; n != 16 && !skip_reg; ++n)
    for (Reg r = 0; r != (has_reg ? 16 : 1); ++r) {
      Reg rm = vector_rm ? XMM0 + n : n;
      if (row.text == "xchg") {
        // xchg with rax has a shorter form, which the encoder does not use.
        if (size == 1 || (n != RAX && r != RAX))
          line(op + " " + reg(n, size) + ", " + reg(r, size)), e.inst(row.inst, size, r, rm);
        continue;
      }
      emit(vector_reg ? XMM0 + r : r, reg(rm, rm_size), rm);
    }
  op = plain_op;
  for (const Mem &m : mems)
    for (Reg r : {RAX, RSI, R9, R15})
      if ((has_reg || r == RAX) && !skip_mem)
        emit(vector_reg ? XMM0 + r : r, mem(m), m);
}

void Test::helpers() {
  static const char *const alu[] = {"add", "or", "adc", "sbb", "and", "sub", "xor", "cmp"};
  for (unsigned i = 0; i != 8; ++i)
    for (unsigned size : {1, 2, 4, 8}) {
      std::string op = std::string(alu[i]) + suffix(size) + " ";
      for (Reg a = 0; a != 16; ++a) {
        for (Reg b = 0; b != 16; ++b) {
          line(op + reg(b, size) + ", " + reg(a, size));
          e.alu(AluOp(i), size, a, b);
        }
        for (int64_t v : {-128, 1, 127, 128, 0x7fff, 0x12345678}) {
          if ((size == 1 && v > 127) || (size == 2 && v > 0x7fff))
            continue;
          line(op + imm(v) + ", " + reg(a, size));
          e.aluImm(AluOp(i), size, a, v);
        }
      }
      for (const Mem &m : mems) {
        line(op + mem(m) + ", " + reg(RSI, size));
        e.alu(AluOp(i), size, RSI, m);
        line(op + reg(RDI, size) + ", " + mem(m));
        e.alu(AluOp(i), size, m, RDI);
        line(op + imm(100) + ", " + mem(m));
        e.aluImm(AluOp(i), size, m, 100);
        if (size > 1) {
          line(op + imm(1000) + ", " + mem(m));
          e.aluImm(AluOp(i), size, m, 1000);
        }
      }
    }
  static const char *const cc[] = {"o", "no", "b", "ae", "e", "ne", "be", "a",
                                   "s", "ns", "p", "np", "l", "ge", "le", "g"};
  for (unsigned i = 0; i != 16; ++i)
    for (Reg a = 0; a != 16; ++a) {
      line(std::string("set") + cc[i] + " " + reg(a, 1));
      e.setcc(CC(i), a);
      for (unsigned size : {4, 8}) {
        std::string op = std::string("cmov") + cc[i] + suffix(size) + " ";
        line(op + reg(15 - a, size) + ", " + reg(a, size));
        e.cmov(CC(i), size, a, Reg(15 - a));
        line(op + mem(mems[a % mems.size()]) + ", " + reg(a, size));
        e.cmov(CC(i), size, a, mems[a % mems.size()]);
      }
    }
  for (Reg a = 0; a != 16; ++a) {
    line("pushq " + reg(a, 8)), e.push(a);
    line("popq " + reg(a, 8)), e.pop(a);
    for (unsigned size : {4, 8}) {
      line("bswap" + std::string(1, suffix(size)) + " " + reg(a, size)), e.bswap(size, a);
      for (int64_t v : {-128, 7, 128, 0x12345678}) {
        line("imul" + std::string(1, suffix(size)) + " " + imm(v) + ", " + reg(15 - a, size) + ", " + reg(a, size));
        e.imulImm(size, a, 15 - a, v);
      }
    }
    line("xorl " + reg(a, 4) + ", " + reg(a, 4)), e.movImm(a, 0);
    line("movl $0x80000000, " + reg(a, 4)), e.movImm(a, 0x80000000);
    line("movq $-5, " + reg(a, 8)), e.movImm(a, -5);
    line("movabsq $0x123456789abcdef0, " + reg(a, 8)), e.movImm(a, 0x123456789abcdef0);
  }
}

void Test::run() {
  for (Reg base : {RAX, RSP, RBP, R12, R13, R15})
    for (int disp : {0, 8, -128, 128, -100000}) {
      mems.push_back({.base = base, .disp = disp});
      for (Reg index : {RCX, RBP, R12})
        mems.push_back({.base = base, .index = index, .scale = uint8_t(disp ? 4 : 1), .disp = disp});
    }
  mems.push_back({.base = RAX, .index = R9, .scale = 2});
  mems.push_back({.base = RAX, .index = R9, .scale = 8});
  mems.push_back({.segment = Segment::FS, .disp = 40});
  mems.push_back({.base = R11, .segment = Segment::FS, .disp = 8});
  mems.push_back({.base = RAX, .segment = Segment::GS, .disp = 8});
  for (const Row &row : rows) {
    using F = X86Form;
    F f = row.inst.form;
    if (f == F::EXT || f == F::NONE) {
      line(row.text);
      e.inst(row.inst);
      if (std::string(row.name) == "CDQ")
        line("cqto"), e.inst(row.inst, 8);
      continue;
    }
    bool no_size = f == F::CTL || f == F::MEM || f == F::WMEM || f == F::VV || f == F::VVS || f == F::VVI8;
    bool from_vector = f == F::VG || f == F::GV || f == F::GVS || f == F::GVSI8;
    for (unsigned size : {1, 2, 4, 8}) {
      if (no_size ? size != 8 : from_vector ? size < 4 : size == 1 && !hasByteSize(f))
        continue;
      if ((f == F::X16 && size == 2) || (f == F::GX && size != 4) || (row.text == "pextrb" && size != 4) ||
          (f == F::X32 && size != 8) || (row.text == "lea" && size == 2))
        continue;
      one(row, size);
    }
  }
  helpers();
  flush();
}

int main(int argc, char **argv) {
  if (argc != 3)
    return 1;
  FILE *text = fopen(argv[1], "w"), *encodings = fopen(argv[2], "w");
  if (!text || !encodings)
    return 1;
  Test test(text, encodings);
  test.run();
  return fclose(text) || fclose(encodings) || test.num_errors;
}
