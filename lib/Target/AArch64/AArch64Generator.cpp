//===- AArch64Generator.cpp - Steps of code generation for AArch64 --------===//
#include "Machine/BuildMIR.h"
#include "Target/AArch64/AArch64.h"
#include "Target/AArch64/AArch64InlineAsm.h"

namespace lamvil::mir {
//===----------------------------------------------------------------------===//
// From selected instructions to MIR
//===----------------------------------------------------------------------===//

// The registers that a call may change. It keeps the lower halves of v8 to v15.
static RegUnits callerSaved() {
  RegUnits units = getClassUnits(A64::VR128) | getUnits(A64::NZCV);
  for (PhysReg r = A64::X0; r <= A64::X15; ++r)
    units |= getUnits(r);
  return units;
}

namespace {
class AArch64MIRBuilder final : public MIRBuilder {
public:
  AArch64MIRBuilder(const MFunction &in, MIFunction &f)
      : MIRBuilder(in, f,
                   {.stack = A64::SP,
                    .flags = A64::NZCV,
                    .exception = A64::X0,
                    .selector = A64::X1,
                    .caller_saved = callerSaved(),
                    .callee_saved = calleeSaved(),
                    .return_address_bytes = 0,
                    .move = MOpcode::MOVXrr,
                    .move32 = MOpcode::MOVWrr,
                    .address = MOpcode::MOVXaddr,
                    .branch = MOpcode::Bcc}) {}

private:
  PhysReg physReg(uint32_t r) const override { return registerOfA64(r); }
  uint8_t classNumber(RegClass c) const override {
    constexpr uint8_t numbers[] = {A64::GR32, A64::GR32, A64::GR32, A64::GR64, A64::FR32, A64::FR64, A64::VR128};
    return numbers[unsigned(c)];
  }
  std::optional<unsigned> eitherOf(unsigned a, unsigned b) override { return a | (b + 1) << 4; }
  RegUnits clobbersOf(const MInst &i) override {
    if (i.opc != MOpcode::INLINE_ASM64)
      return traits.caller_saved;
    RegUnits units = getUnits(A64::NZCV);
    // Nothing is allocated to x16, x17 and x30.
    const InlineAsm &a = in.module->assembly[in.operandsOf(i)[1].imm];
    for (uint64_t r = assignAArch64AsmRegisters(a).clobbered & ~(3ull << a64::X16 | 1ull << a64::X30); r; r &= r - 1)
      units |= getUnits(registerOfA64(std::countr_zero(r)));
    return units;
  }
  MOpcode invokeOf(MOpcode call) const override {
    return call == MOpcode::BL ? MOpcode::BL_INVOKE : MOpcode::BLR_INVOKE;
  }
};
} // namespace

std::string AArch64Generator::build(const MFunction &in, MIFunction &f) const { return AArch64MIRBuilder(in, f).run(); }

//===----------------------------------------------------------------------===//
// Placement and scheduling
//===----------------------------------------------------------------------===//

void AArch64Generator::place(MIFunction &f, const CFGInfo &cfg) const {
  MoveCSE policy(MOpcode::MOVWrr);
  placeOperations(f, cfg, getUnits(A64::NZCV), policy);
  removeUpperHalfClears(f, MOpcode::MOVWrr);
}

bool AArch64Generator::fuses(const Operation &first, const Operation &second) const {
  // A comparison with 0 becomes a part of the branch.
  return second.name->opcode == MOpcode::Bcc && second.operands[0]->get()->getDefiningOperation() == &first;
}

// No instruction that sets the flags does anything else than compute.
Operation *AArch64Generator::recomputeFlags(Operation &op, Operation &before) const {
  Operation &clone = before.parent->getFunction().cloneOperation(op);
  // CCMP and SBCS read the flags of another one.
  for (Operand *o : clone.operands)
    if (const Value *flags = o->get();
        flags && flags->type.kind == Constraint::FixedReg && flags->type.reg == A64::NZCV)
      o->set(recomputeFlags(*flags->getDefiningOperation(), before)->results[flags->number]);
  insertBefore(before, clone);
  return &clone;
}

//===----------------------------------------------------------------------===//
// Register allocation
//===----------------------------------------------------------------------===//

constexpr RegisterMoves::Access a64_accesses[] = {
    {MOpcode::LDRXui, MOpcode::STRXui, 8, false, MOpcode::STRXzero},
    {MOpcode::LDRWui, MOpcode::STRWui, 4, false, MOpcode::STRWzero},
    {MOpcode::LDRQui, MOpcode::STRQui, 16, true},
    {MOpcode::LDRDui, MOpcode::STRDui, 8, true},
    {MOpcode::LDRSui, MOpcode::STRSui, 4, true},
};
constexpr RegisterMoves a64_moves = {
    .general_class = A64::GR64,
    .vector_class = A64::FR,
    .whole_vector_class = A64::VR128,
    .scalar_classes = {A64::FR32, A64::FR64},
    .move32 = MOpcode::MOVWrr,
    .move64 = MOpcode::MOVXrr,
    .move_vector = MOpcode::ORRv16i8,
    .address32 = MOpcode::NONE,
    .accesses = a64_accesses,
};

namespace {
class AArch64RegAlloc final : public TargetRegAlloc {
public:
  AArch64RegAlloc(MIFunction &f, ArrayRef<PhysReg> reserved) : TargetRegAlloc(f, a64_moves, reserved) {}
  void prepare() override {
    narrowValues();
    // Copies for vectors, and for the addresses of tail calls.
    constrainClasses(4);
  }
  bool isConstantPoolLoad(const Operation &op) override {
    return op.name->opcode == MOpcode::LDRQvui &&
           op.props[op.name->findSpec(OperandSpec::Address)->field].address.address.symbol_kind ==
               ConstantAddress::Constant;
  }
  // Zero has a register that is not allocated.
  bool spillConstant(Operation &before, Value &v, StackObject &slot) override {
    uint64_t constant;
    if (slot.size > 8 || !getRegisterConstant(*v.getDefiningOperation(), constant) || constant)
      return false;
    AddressMode mode = getSlotAddress(slot);
    insertBefore(
        before, buildOperation(f, slot.size == 8 ? MOpcode::STRXzero : MOpcode::STRWzero, {}, &getFrameState(), &mode));
    return true;
  }
  bool classify(const Operation &op, ValueTransfer &transfer) override {
    if (TargetRegAlloc::classify(op, transfer))
      return true;
    if (op.name->opcode != MOpcode::STRXzero && op.name->opcode != MOpcode::STRWzero)
      return false;
    transfer.kind = ValueTransfer::SlotConstant;
    transfer.bits = op.name->opcode == MOpcode::STRWzero ? 32 : 0;
    transfer.slot = getSpillSlot(op);
    return transfer.slot;
  }
  // The number of instructions.
  double getRecreationCost(const Value &v) override {
    uint64_t constant;
    const Operation *def = v.getDefiningOperation();
    if (!def || def->name->opcode == MOpcode::MOVXaddr)
      return 2;
    if (!getRegisterConstant(*def, constant))
      return 1;
    unsigned zeros = 0, ones = 0;
    for (unsigned i = 0; i != 64; i += 16)
      zeros += !(constant >> i & 0xffff), ones += (constant >> i & 0xffff) == 0xffff;
    return std::max(1u, 4 - std::max(zeros, ones));
  }
  // Two registers each.
  unsigned getSave(unsigned reg) override { return reg >= A64::V8 ? 5 + (reg - A64::V8) / 2 : (reg - A64::X19) / 2; }
  bool getRegisterConstant(const Operation &op, uint64_t &constant) override {
    return getA64RegisterConstant(op, constant);
  }
};
} // namespace

bool getA64RegisterConstant(const Operation &op, uint64_t &constant) {
  if (op.name->opcode != MOpcode::MOViWmm && op.name->opcode != MOpcode::MOViXmm)
    return false;
  const int64_t c = op.props[op.name->findSpec(OperandSpec::Immediate)->field].integer;
  constant = op.name->opcode == MOpcode::MOViWmm ? uint32_t(c) : c;
  return true;
}

AArch64Generator::AArch64Generator()
    : MachineGenerator({.register_names = A64::register_names,
                        .stack = A64::SP,
                        .frame_pointer = 0,
                        .flags = A64::NZCV,
                        .callee_saved = A64::callee_saved,
                        .moves = a64_moves}) {}

std::unique_ptr<TargetRegAlloc> AArch64Generator::makeRegAlloc(MIFunction &f) const {
  return std::make_unique<AArch64RegAlloc>(f, reservedIn(f));
}
} // namespace lamvil::mir
