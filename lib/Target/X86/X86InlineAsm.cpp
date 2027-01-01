//===- X86InlineAsm.cpp - Registers and code of inline assembly -----------===//
#include "Target/X86/X86InlineAsm.h"
#include "Target/X86/X86Assembler.h"

namespace lamvil {
using Operand = InlineAsm::Operand;

AsmRegisters assignAsmRegisters(const InlineAsm &a) {
  static constexpr Reg order[] = {RAX, RCX, RDX, RSI, RDI, R8, R9, R10, R11, RBX, R12, R13, R14, R15};
  static constexpr AsmRegisterInfo info = {
      .named =
          [](std::string_view name) {
            const Reg r = registerNamed(name).reg;
            return r == RSP || r == RBP ? Reg(NoReg) : r;
          },
      .general = order,
      .num_vectors = 16,
      .callee_saved = 1 << RBX | 1 << R12 | 1 << R13 | 1 << R14 | 1 << R15,
      .with_high_byte = 1 << RAX | 1 << RCX | 1 << RDX | 1 << RBX,
  };
  return assignAsmRegisters(a, info);
}

std::string encodeInlineAsm(const ModuleInfo &m, X86Encoder &e, const InlineAsm &a, const Mem &block,
                            std::span<const AsmConstant> constants) {
  const AsmRegisters registers = assignAsmRegisters(a);
  if (!registers.error.empty())
    return registers.error;
  auto memory = [&](size_t i) {
    Mem mem = block;
    mem.disp += 16 * i;
    return mem;
  };
  Mem save = memory(a.operands.size());
  for (Reg r : registers.saved)
    e.inst(x86::MOVmr, 8, r, save), save.disp += 8;
  OwnedVec<AsmArgument> arguments;
  for (size_t i = 0; i != a.operands.size(); ++i) {
    const Operand &o = a.operands[i];
    const Reg r = registers.regs[i];
    AsmArgument argument;
    const unsigned size = asmOperandSize(a, i);
    if (o.kind == Operand::Immediate) {
      argument.kind = AsmArgument::Immediate, argument.value = o.value;
    } else if (o.kind == Operand::Constant) {
      argument.kind = AsmArgument::Immediate;
      argument.symbol = constants[0].symbol, argument.value = constants[0].value;
      constants = constants.subspan(1);
    } else if (o.kind == Operand::Tied) {
      argument = arguments[o.value];
    } else if (o.kind == Operand::StackPointer) {
      argument.kind = AsmArgument::Register, argument.reg = RSP;
    } else if (o.kind == Operand::Memory) {
      argument.kind = AsmArgument::Memory, argument.mem = {.base = r};
      e.inst(x86::MOVrm, 8, r, memory(i));
    } else if (r != NoReg) {
      argument.kind = AsmArgument::Register, argument.reg = r;
      if (!o.is_read)
        ;
      else if (isXMM(r))
        e.inst(size == 4 ? x86::MOVSSrm : size == 8 ? x86::MOVSDrm : x86::MOVUPSrm, 4, r, memory(i));
      else
        e.inst(size == 1 ? x86::MOVZX8 : size == 2 ? x86::MOVZX16 : x86::MOVrm, std::max(size, 4u), r, memory(i));
    }
    argument.size = o.size;
    arguments.push(argument);
  }
  std::string error;
  const std::string text = a.has_operands ? expandOperands(a.text, arguments, error) : a.text;
  if (error.empty())
    error = Assembler(m, e, text, /*is_file=*/false).run();
  if (!error.empty())
    return error;
  for (size_t i = 0; i != a.operands.size(); ++i) {
    const Operand &o = a.operands[i];
    const Reg r = registers.regs[i];
    if (o.kind == Operand::Flag) {
      const int cc = conditionNamed(o.name);
      if (cc < 0)
        return "condition '" + o.name + "'";
      e.inst(X86Inst{X86Form::X8, 0, 1, uint8_t(0x90 | cc), 0}, 4, memory(i));
    } else if (!o.is_written) {
      continue;
    } else if (isXMM(r)) {
      e.inst(o.size == 4 ? x86::MOVSSmr : o.size == 8 ? x86::MOVSDmr : x86::MOVUPSmr, 4, r, memory(i));
    } else {
      e.inst(x86::MOVmr, o.size, r, memory(i));
    }
  }
  for (size_t i = registers.saved.size(); i--;)
    save.disp -= 8, e.inst(x86::MOVrm, 8, registers.saved[i], save);
  return {};
}
} // namespace lamvil
