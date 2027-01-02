//===- X86BuildMIR.cpp - From selected instructions to MIR for x86-64 -----===//
#include "Machine/BuildMIR.h"
#include "Target/X86/X86.h"
#include "Target/X86/X86InlineAsm.h"

namespace lamvil::mir {
namespace {
class X86MIRBuilder final : public MIRBuilder {
public:
  X86MIRBuilder(const MFunction &in, MIFunction &f);

private:
  PhysReg physReg(uint32_t r) const override { return r == lamvil::EFLAGS ? PhysReg(X86::EFLAGS) : registerOf(Reg(r)); }
  uint8_t classNumber(RegClass c) const override {
    constexpr uint8_t numbers[] = {X86::GR8, X86::GR16, X86::GR32, X86::GR64, X86::FR32, X86::FR64, X86::VR128};
    return numbers[unsigned(c)];
  }
  bool buildSpecial(const MInst &i) override;
  RegUnits clobbersOf(const MInst &i) override;
  unsigned conditionOn(const Value &flags, unsigned condition) override;
  std::optional<unsigned> eitherOf(unsigned a, unsigned b) override {
    if (a != X86Cond::NotEqual || b != X86Cond::Parity)
      return std::nullopt;
    return X86Cond::NotEqual | X86Cond::FloatParity;
  }
  MOpcode invokeOf(MOpcode call) const override {
    return call == MOpcode::CALL64pcrel32 ? MOpcode::CALL64pcrel32_INVOKE
           : call == MOpcode::CALL64r     ? MOpcode::CALL64r_INVOKE
                                          : MOpcode::CALL64m_INVOKE;
  }
  bool buildZeroExtendedCondition(std::span<const MOperand> operands);
  void buildFloatSelect(std::span<const MOperand> operands);
};
} // namespace

// The registers that a call of a c function may change.
static RegUnits callerSaved() {
  RegUnits units = getClassUnits(X86::VR128) | getUnits(X86::EFLAGS);
  for (PhysReg r : {X86::RAX, X86::RCX, X86::RDX, X86::RSI, X86::RDI, X86::R8, X86::R9, X86::R10, X86::R11})
    units |= getUnits(r);
  return units;
}

X86MIRBuilder::X86MIRBuilder(const MFunction &in, MIFunction &f)
    : MIRBuilder(in, f,
                 {.stack = X86::RSP,
                  .flags = X86::EFLAGS,
                  .exception = X86::RAX,
                  .selector = X86::RDX,
                  .caller_saved = callerSaved(),
                  .callee_saved = getUnits(X86::RBX) | getUnits(X86::R12) | getUnits(X86::R13) | getUnits(X86::R14) |
                                  getUnits(X86::R15),
                  .return_address_bytes = 8,
                  .move = MOpcode::MOV64rr,
                  .move32 = MOpcode::MOV32rr,
                  .address = MOpcode::LEA64r,
                  .branch = MOpcode::JCC_1}) {}

RegUnits X86MIRBuilder::clobbersOf(const MInst &i) {
  if (i.opc != MOpcode::INLINE_ASM)
    return traits.caller_saved;
  RegUnits units = getUnits(X86::EFLAGS);
  const uint64_t n = in.operandsOf(i)[1].imm;
  const uint64_t regs = assignAsmRegisters(in.module->assembly[uint32_t(n)], asmConstantsOf(in, n)).clobbered;
  for (uint64_t r = regs; r; r &= r - 1)
    units |= getUnits(physReg(std::countr_zero(r)));
  return units;
}

// Whether `flags` are those of a comparison of floating-point numbers, whose
// readers test a condition marked so.
static bool isFloatFlags(const Value &flags) {
  switch (flags.getDefiningOperation()->name->opcode) {
  case MOpcode::UCOMISSrr:
  case MOpcode::UCOMISDrr:
  case MOpcode::UCOMISSrm:
  case MOpcode::UCOMISDrm:
    return true;
  default:
    return false;
  }
}

unsigned X86MIRBuilder::conditionOn(const Value &flags, unsigned condition) {
  return condition | (isFloatFlags(flags) ? X86Cond::Float : 0);
}

bool X86MIRBuilder::buildSpecial(const MInst &i) {
  std::span<const MOperand> operands = in.operandsOf(i);
  switch (i.opc) {
  case MOpcode::MOV32ri64:
    buildInstruction(i, MOpcode::MOV32ri);
    return true;
  case MOpcode::CMOV_FR32:
  case MOpcode::CMOV_FR64:
    buildFloatSelect(operands);
    return true;
  case MOpcode::MOVZX32rr8:
    return buildZeroExtendedCondition(operands);
  case MOpcode::VASTART_SAVE_XMM_REGS: {
    Operation &op = buildInstruction(i);
    op.props[op.name->findSpec(OperandSpec::Address)->field].address.address.offset += operands[2].imm;
    return true;
  }
  default:
    return false;
  }
}

// A zero-extended condition needs no extension if its register is zero before.
bool X86MIRBuilder::buildZeroExtendedCondition(std::span<const MOperand> operands) {
  Value *byte = valueOf(operands[1]);
  Operation *set = byte->getDefiningOperation();
  if (set && set->name->opcode == MOpcode::SETCC32r) {
    define(operands[0], *byte);
    return true;
  }
  if (!set || set->name->opcode != MOpcode::SETCCr)
    return false;
  Operation &zero = buildOperation(f, MOpcode::MOV32r0, {});
  Operation &wide = buildOperation(f, MOpcode::SETCC32r, {zero.results[0], set->operands[0]->get()});
  *getTestedCondition(wide) = *getTestedCondition(*set);
  for (Operation *op : {&zero, &wide}) {
    insertBefore(*set, *op);
    op->loc = set->loc;
  }
  byte->replaceAllUsesWith(*wide.results[0]);
  f.addTwin(*byte, *wide.results[0]);
  for (const MOperand &x : operands.first(2))
    define(x, *wide.results[0]);
  return true;
}

// There is no conditional move between XMM registers.
void X86MIRBuilder::buildFloatSelect(std::span<const MOperand> operands) {
  Value *if_false = valueOf(operands[1]), *if_true = valueOf(operands[2]), *flags = phys[traits.flags];
  Operation &jcc = append(buildOperation(f, MOpcode::JCC_1, {flags}));
  *getTestedCondition(jcc) = conditionOn(*flags, operands[3].imm);
  setProbabilities(std::array{1u, 1u});
  Block &from = *current, &other = addBlock(), &merge = addBlock();
  Value &result = merge.addArgument(constraintOf(RegClass::VR128));
  from.addSuccessor(merge).addOperand(if_true);
  from.addSuccessor(other);
  current = &other;
  append(f.createOperation(getOperation(MOpcode::JMP_1)));
  other.addSuccessor(merge).addOperand(if_false);
  current = &merge;
  define(operands[0], result);
}

std::string X86Generator::build(const MFunction &in, MIFunction &f) const { return X86MIRBuilder(in, f).run(); }
} // namespace lamvil::mir
