//===- X86InlineAsm.cpp - Registers and code of inline assembly -----------===//
#include "Target/X86/X86InlineAsm.h"
#include "Target/X86/X86Assembler.h"

namespace lamvil {
using Operand = InlineAsm::Operand;

AsmRegisters assignAsmRegisters(const InlineAsm &a) {
  AsmRegisters result;
  result.regs.assign(a.operands.size(), NoReg);
  auto refuse = [&](std::string what) {
    result.error = std::move(what);
    return result;
  };
  auto bit = [](Reg r) { return uint64_t(1) << r; };
  uint64_t reserved = 0;
  // The register, or NoReg if it is not known, has a use of its own or is one of `taken`.
  auto reserve = [&](const std::string &name, uint64_t taken) {
    const Reg r = registerNamed(name).reg;
    if (r == NoReg || r == RSP || r == RBP || taken & bit(r))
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
    if (name != "flags" && name != "fpsr" && name != "dirflag" && reserve(name, of_operands) == NoReg)
      return refuse("register '" + name + "'");
  // Each operand has a register of its own, so that an early clobber needs nothing.
  static constexpr Reg order[] = {RAX, RCX, RDX, RSI, RDI, R8, R9, R10, R11, RBX, R12, R13, R14, R15};
  auto assign = [&](size_t i) {
    const Operand::KindTy kind = a.operands[i].kind;
    for (unsigned j = 0; j != (kind == Operand::Vector ? 16 : std::size(order)); ++j) {
      const Reg r = kind == Operand::Vector ? XMM0 + j : order[j];
      if (reserved & bit(r) || (kind == Operand::HighByte && r > RBX))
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
  for (Reg r : {RBX, R12, R13, R14, R15})
    if (reserved & bit(r))
      result.saved.push_back(r);
  assert(8 * result.saved.size() <= a.save_size);
  result.clobbered = reserved & ~(bit(RBX) | bit(R12) | bit(R13) | bit(R14) | bit(R15));
  return result;
}

std::string encodeInlineAsm(const ModuleInfo &m, X86Encoder &e, const InlineAsm &a, const Mem &block) {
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
  std::vector<AsmArgument> arguments;
  for (size_t i = 0; i != a.operands.size(); ++i) {
    const Operand &o = a.operands[i];
    const Reg r = registers.regs[i];
    AsmArgument argument;
    unsigned size = o.size;
    if (o.kind == Operand::Immediate) {
      argument.kind = AsmArgument::Immediate, argument.value = o.value;
    } else if (o.kind == Operand::Tied) {
      argument = arguments[o.value];
    } else if (o.kind == Operand::Memory) {
      argument.kind = AsmArgument::Memory, argument.mem = {.base = r};
      e.inst(x86::MOVrm, 8, r, memory(i));
    } else if (r != NoReg) {
      argument.kind = AsmArgument::Register, argument.reg = r;
      // A tied operand can be wider than the output.
      for (const Operand &other : a.operands)
        if (other.kind == Operand::Tied && size_t(other.value) == i)
          size = std::max(size, other.size);
      if (!o.is_read)
        ;
      else if (isXMM(r))
        e.inst(size == 4 ? x86::MOVSSrm : size == 8 ? x86::MOVSDrm : x86::MOVUPSrm, 4, r, memory(i));
      else
        e.inst(size == 1 ? x86::MOVZX8 : size == 2 ? x86::MOVZX16 : x86::MOVrm, std::max(size, 4u), r, memory(i));
    }
    argument.size = o.size;
    arguments.push_back(argument);
  }
  if (std::string error = Assembler(m, e, a.text, arguments, a.has_operands).run(); !error.empty())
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
