//===- X86InlineAsm.cpp - Registers and code of inline assembly -----------===//
#include "Target/X86/X86InlineAsm.h"
#include "Target/X86/X86Assembler.h"

namespace lamvil {
using Operand = InlineAsm::Operand;

AsmRegisters assignAsmRegisters(const InlineAsm &a, std::span<const AsmConstant> constants) {
  static constexpr Reg order[] = {RAX, RCX, RDX, RSI, RDI, R8, R9, R10, R11, RBX, R12, R13, R14, R15};
  static constexpr AsmRegisterInfo info = {
      .named =
          [](std::string_view name) {
            const Reg r = registerNamed(name).reg;
            return r == RSP || r == RBP || (isXMM(r) && r >= XMM0 + 16) ? Reg(NoReg) : r;
          },
      .general = order,
      .num_vectors = 16,
      .with_high_byte = 1 << RAX | 1 << RCX | 1 << RDX | 1 << RBX,
  };
  return assignAsmRegisters(a, info, constants);
}

std::span<const AsmConstant> asmConstantsOf(const MFunction &in, uint64_t immediate) {
  return std::span(in.asm_constants.begin(), in.asm_constants.size())
      .subspan(immediate >> 32, in.module->assembly[uint32_t(immediate)].operands.size());
}

std::string encodeInlineAsm(const ModuleInfo &m, X86Encoder &e, const InlineAsm &a, const Mem &block,
                            std::span<const AsmConstant> constants, bool leaves_labels) {
  const AsmRegisters registers = assignAsmRegisters(a, constants);
  if (!registers.error.empty())
    return registers.error;
  auto memory = [&](size_t i) {
    Mem mem = block;
    mem.disp += 16 * i;
    return mem;
  };
  OwnedVec<AsmArgument> arguments;
  for (size_t i = 0; i != a.operands.size(); ++i) {
    const Operand &o = a.operands[i];
    const Reg r = registers.regs[i];
    AsmArgument argument;
    const unsigned size = a.registerSize(i);
    if (o.kind == Operand::Immediate) {
      argument.kind = AsmArgument::Immediate, argument.value = o.value;
    } else if (o.kind == Operand::Constant || constants[i].is_immediate) {
      argument.kind = AsmArgument::Immediate;
      argument.symbol = constants[i].symbol, argument.value = constants[i].value;
    } else if (o.kind == Operand::Tied) {
      argument = arguments[o.value];
    } else if (o.kind == Operand::StackPointer) {
      argument.kind = AsmArgument::Register, argument.reg = RSP;
    } else if (o.kind == Operand::Memory) {
      argument.kind = AsmArgument::Memory, argument.mem = {.base = r};
      if (constants[i].is_address) {
        // The text can have written a register of the results or of `clobbers` before it reads the address.
        for (const Reg part : {block.base, block.index})
          if (part != NoReg && part != RSP && registers.clobbered >> part & 1)
            return "register of an address";
        argument.mem = block;
      } else if (!o.argument) {
        e.inst(x86::MOVrm, 8, r, memory(i));
      } else {
        argument.symbol = constants[i].symbol, argument.value = constants[i].value;
      }
    } else if (r != NoReg) {
      argument.kind = AsmArgument::Register, argument.reg = r;
      if (!o.is_read || o.argument)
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
  const std::string source = leaves_labels ? a.text.substr(0, a.labels_at) : a.text;
  const std::string text = a.has_operands ? expandOperands(source, arguments, error) : source;
  if (error.empty()) {
    Assembler assembler(m, e, text, /*is_file=*/false);
    assembler.num_outside = leaves_labels ? a.num_labels : 0;
    error = assembler.run();
  }
  if (!error.empty())
    return error;
  for (size_t i = 0; i != a.operands.size(); ++i) {
    const Operand &o = a.operands[i];
    const Reg r = registers.regs[i];
    if (o.kind == Operand::Flag && !o.result) {
      const int cc = conditionNamed(o.name);
      if (cc < 0)
        return "condition '" + o.name + "'";
      const X86Inst set{X86Form::X8, 0, 1, uint8_t(0x90 | cc), 0};
      e.inst(set, 4, memory(i));
    } else if (!o.is_written || o.result) {
      continue;
    } else if (isXMM(r)) {
      e.inst(o.size == 4 ? x86::MOVSSmr : o.size == 8 ? x86::MOVSDmr : x86::MOVUPSmr, 4, r, memory(i));
    } else {
      e.inst(x86::MOVmr, o.size, r, memory(i));
    }
  }
  return {};
}
} // namespace lamvil
