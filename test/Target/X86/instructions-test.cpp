//===- instructions-test.cpp - Every opcode of the generator as bytes -----===//
// Prints lines `NAME OPERAND... | BYTES`, for check-instructions.py. The
// operands are those of LLVM's instruction: r<register>, i<immediate> or
// m<base>+<index>*<scale>+<displacement>.
#include "Target/X86/X86.h"
#include <cstdio>
#include <map>

using namespace lamvil;
using namespace lamvil::mir;

// Registers whose numbers mean something else in some field.
constexpr PhysReg registers[][4] = {{X86::RAX, X86::RCX, X86::RDX, X86::RBX},
                                    {X86::RSI, X86::RDI, X86::RBP, X86::RCX},
                                    {X86::R8, X86::R13, X86::R12, X86::R15},
                                    {X86::R12, X86::RSI, X86::R13, X86::R9},
                                    {X86::RDI, X86::R14, X86::RBX, X86::R10}};
constexpr int64_t immediates[] = {1, 5, -3, 100000, -128}, displacements[] = {0, 8, -400, 127, 128};
constexpr unsigned num_variants = 5;
enum Shape { base_only, base_and_index, index_only, stack_pointer, num_shapes };

namespace {
class Test {
  MIFunction f{X86::register_names};
  Block &b = f.createBlock();
  Value *values[X86::EFLAGS + 1] = {}, &state = b.addArgument(Constraint::state());
  std::vector<std::string> lines;

  Operation &append(Operation &op) {
    op.parent = &b;
    op.loc = lines.size() + 1;
    b.operations.push_back(f.alloc, &op);
    return op;
  }
  void add(const OperationName &name, unsigned variant, unsigned shape);

public:
  void run();
};
} // namespace

static std::string text(char kind, int64_t v) { return kind + std::to_string(v); }

void Test::add(const OperationName &name, unsigned variant, unsigned shape) {
  const PhysReg *regs = registers[variant];
  unsigned next = 0;
  auto pick = [&](const OperandSpec &s) -> PhysReg {
    if (s.is_fixed_reg)
      return s.reg_or_class;
    PhysReg r = regs[next++ % 4];
    bool is_xmm = s.reg_or_class == X86::VR128 || s.reg_or_class == X86::FR32 || s.reg_or_class == X86::FR64;
    return is_xmm ? r - X86::RAX + X86::XMM0 : r;
  };
  // By their numbers in LLVM.
  std::map<int, std::string> operands;
  std::map<int, PhysReg> reads;
  SmallVector<Value *, 4> sources;
  for (const OperandSpec &s : name.specs)
    if (s.kind == OperandSpec::ReadRegister) {
      PhysReg r = reads[s.index] = pick(s);
      sources.push_back(values[r]);
      operands[s.mc_operand] = text('r', r);
    }
  AddressMode mode;
  mode.address.offset = displacements[variant];
  mode.has_address = mode.address.offset || shape == index_only;
  Value *base = nullptr, *index = nullptr;
  const OperandSpec *address = name.findSpec(OperandSpec::Address);
  if (address) {
    if (shape != index_only)
      base = values[shape == stack_pointer ? PhysReg(X86::RSP) : regs[2]];
    if (shape == base_and_index || shape == index_only)
      index = values[registers[(variant + 1) % num_variants][3]], mode.scale = 3 - variant % 2;
    operands[address->mc_operand] = text('m', base ? base->type.reg : 0) + text('+', index ? index->type.reg : 0) +
                                    text('*', 1 << mode.scale) + text('+', mode.address.offset);
  }
  Operation &op = append(buildOperation(f, name.opcode, sources, &state, address ? &mode : nullptr, base, index));
  for (const OperandSpec &s : name.specs) {
    if (s.kind == OperandSpec::WriteRegister) {
      PhysReg r = op.results[s.index]->type.reg = s.tied_to >= 0 ? reads[s.tied_to] : pick(s);
      operands[s.mc_operand] = text('r', r);
    } else if (s.kind == OperandSpec::Immediate) {
      int64_t v = immediates[variant];
      v = name.enc.imm_bytes == 1 ? int8_t(v) : name.enc.imm_bytes == 2 ? int16_t(v) : v;
      op.props[s.field].integer = v;
      operands[s.mc_operand] = text('i', v);
    } else if (s.kind == OperandSpec::ConditionCode) {
      op.props[s.field].condition_code = 2 + variant;
      operands[s.mc_operand] = text('i', 2 + variant);
    }
  }
  std::string line = name.name;
  for (auto &[number, s] : operands)
    if (number >= 0)
      line += " " + s;
  lines.push_back(line);
}

void Test::run() {
  Block &exit = f.createBlock();
  f.blocks.append({{&b, &exit}});
  for (unsigned r = 1; r <= X86::EFLAGS; ++r) {
    values[r] = &b.addArgument(r == X86::EFLAGS ? Constraint::fixedReg(r)
                                                : Constraint::regClass(r < X86::XMM0 ? X86::GR64 : X86::VR128));
    values[r]->type.reg = r;
  }
  for (unsigned i = 0; i != unsigned(MOpcode::UNREACHABLE); ++i) {
    const OperationName &name = getOperation(MOpcode(i));
    if (name.enc.form == Encoding::Special || name.hasTrait(Trait::Terminator | Trait::Call))
      continue;
    for (unsigned variant = 0; variant != num_variants; ++variant)
      for (unsigned shape = 0; shape != (name.findSpec(OperandSpec::Address) ? num_shapes : 1); ++shape)
        add(name, variant, shape);
  }
  // Where the last line ends.
  append(buildOperation(f, MOpcode::MFENCE, {}, &state));
  append(f.createOperation(getOperation(MOpcode::RET)));
  b.addSuccessor(exit);

  CFGInfo cfg(f);
  FunctionCode out;
  const ModuleInfo m;
  MFunction in;
  in.module = &m;
  if (std::string reason = X86Generator().emit(in, f, cfg, FunctionInfo(), out); !reason.empty())
    puts(reason.c_str());
  std::vector<uint32_t> offsets(lines.size() + 2);
  for (const CodeEvent &x : out.events)
    if (x.kind == CodeEvent::Loc)
      offsets[x.value] = x.offset;
  for (size_t i = 0; i != lines.size(); ++i) {
    printf("%s |", lines[i].c_str());
    for (uint32_t p = offsets[i + 1]; p != offsets[i + 2]; ++p)
      printf(" 0x%02x", out.bytes[p]);
    puts("");
  }
}

int main() {
  Test().run();
  return 0;
}
