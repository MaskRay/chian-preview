//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Register allocation for x86: the classes values and operands get before it,
// and the moves it inserts.
//
//===----------------------------------------------------------------------===//

#include "Target/X86/X86.h"

namespace lamvil::mir {
// The value of the register that op, an instruction without register
// operands, sets to an integer, as an unsigned number; false for any other.
static bool getRegisterConstant(const Operation &op, uint64_t &constant) {
  bool wide = false;
  switch (op.name->opcode) {
  // Clobbers the flags.
  case MOpcode::MOV32r0:
    constant = 0;
    return true;
  case MOpcode::MOV64ri32:
  case MOpcode::MOV64ri:
    wide = true;
    [[fallthrough]];
  case MOpcode::MOV32ri: {
    const Property &source = op.props[op.name->findSpec(OperandSpec::Immediate)->field];
    // The address of a symbol is no number yet.
    if (source.is_address)
      return false;
    constant = wide ? uint64_t(source.integer) : uint32_t(source.integer);
    return true;
  }
  default:
    return false;
  }
}

constexpr RegisterMoves::Access x86_accesses[] = {
    {MOpcode::MOV64rm, MOpcode::MOV64mr, 8, false, MOpcode::MOV64mi32},
    {MOpcode::MOV32rm, MOpcode::MOV32mr, 4, false, MOpcode::MOV32mi},
    {MOpcode::MOVUPSrm, MOpcode::MOVUPSmr, 16, true},
    {MOpcode::MOVSDrm_alt, MOpcode::MOVSDmr, 8, true},
    {MOpcode::MOVSSrm_alt, MOpcode::MOVSSmr, 4, true},
};
constexpr RegisterMoves x86_moves = {
    .general_class = X86::GR64,
    .vector_class = X86::VR128,
    .whole_vector_class = X86::VR128,
    .scalar_classes = {X86::FR32, X86::FR64},
    .move32 = MOpcode::MOV32rr,
    .move64 = MOpcode::MOV64rr,
    .move_vector = MOpcode::MOVAPSrr,
    .address32 = MOpcode::LEA64_32r,
    .accesses = x86_accesses,
};

namespace {
class X86RegAlloc final : public TargetRegAlloc {
public:
  X86RegAlloc(MIFunction &f, ArrayRef<PhysReg> reserved) : TargetRegAlloc(f, x86_moves, reserved) {}
  void prepare() override;

  Value &rematerialize(Operation &before, Value &v) override;
  void getCommutations(const Operation &op, SmallVectorImpl<Commutation> &swaps) override {
    SmallVector<std::pair<unsigned, unsigned>, 2> pairs;
    getX86Commutations(op, pairs);
    for (auto [index0, index1] : pairs)
      swaps.push_back({index0, index1, isPlainX86Commutation(op)});
  }
  void commute(Operation &op, const Commutation &swap) override {
    RegAllocTarget::commute(op, swap);
    adjustX86Commutation(op);
  }
  bool spillConstant(Operation &before, Value &v, StackObject &slot) override;
  bool swap(Operation &before, Value &first, Value &second, std::pair<Value *, Value *> &swapped) override;
  Operation *foldReload(Operation &op, unsigned index, StackObject &slot, ArrayRef<unsigned> dying,
                        ArrayRef<unsigned> living_on, DenseMap<unsigned, unsigned> &moved) override;
  bool foldsReload(const Operation &op, unsigned index) override { return foldsX86Reload(op, index); }
  Operation *foldConstant(Operation &op, unsigned index, Value &constant,
                          DenseMap<unsigned, unsigned> &moved) override {
    return foldX86Constant(op, index, constant, moved);
  }
  bool isConstantPoolLoad(const Operation &op) override { return isX86ConstantPoolLoad(op); }
  bool classify(const Operation &op, ValueTransfer &transfer) override;
  // A 64-bit immediate: `movabs` takes ten bytes, a copy three.
  double getRecreationCost(const Value &v) override {
    const Operation *def = v.getDefiningOperation();
    return def && def->name->opcode == MOpcode::MOV64ri ? 2.0 : 1.0;
  }
  void getReplacementOperands(const OperationName &original, const Operation &op,
                              std::vector<std::vector<OperandSource>> &mappings) override;
  void getRecreated(const Operation &op, SmallVectorImpl<const OperationName *> &names) override;
  bool getConstantRead(const Operation &op, ConstantKey &key) override { return getX86ConstantRead(op, key); }
  bool getRegisterConstant(const Operation &op, uint64_t &constant) override {
    return mir::getRegisterConstant(op, constant);
  }
};
} // namespace

Value &X86RegAlloc::rematerialize(Operation &before, Value &v) {
  const Operation &def = *v.getDefiningOperation();
  if (def.name->opcode == MOpcode::MOV32r0) {
    // The flags may be live here.
    Operation &op = buildOperation(f, MOpcode::MOV32ri, {});
    insertBefore(before, op);
    return *op.results[0];
  }
  return TargetRegAlloc::rematerialize(before, v);
}

bool X86RegAlloc::spillConstant(Operation &before, Value &v, StackObject &slot) {
  uint64_t constant;
  if (!getRegisterConstant(*v.getDefiningOperation(), constant))
    return false;
  // An immediate of 32 bits, sign-extended for a slot of 8 bytes.
  MOpcode opcode;
  int64_t source;
  if (slot.size == 4) {
    opcode = MOpcode::MOV32mi;
    source = int32_t(constant);
  } else if (slot.size == 8) {
    opcode = MOpcode::MOV64mi32;
    source = int64_t(constant);
    if (!isInt<32>(source))
      return false;
  } else {
    return false;
  }
  AddressMode mode = getSlotAddress(slot);
  Operation &op = buildOperation(f, opcode, {}, &getFrameState(), &mode);
  op.props[op.name->findSpec(OperandSpec::Immediate)->field].integer = source;
  insertBefore(before, op);
  return true;
}

bool X86RegAlloc::swap(Operation &before, Value &first, Value &second, std::pair<Value *, Value *> &swapped) {
  // Vector registers have no exchange.
  if (getCopyClass(first) == X86::VR128 || getCopyClass(second) == X86::VR128)
    return false;
  MOpcode opcode = isNarrowMove(first) && isNarrowMove(second) ? MOpcode::XCHG32rr : MOpcode::XCHG64rr;
  Operation &op = buildOperation(f, opcode, {&first, &second});
  insertBefore(before, op);
  // Each result is tied to the register of its operand: the first holds what
  // the second operand did.
  swapped = {op.results[op.name->findMCOperand(1)->index], op.results[op.name->findMCOperand(0)->index]};
  return true;
}

Operation *X86RegAlloc::foldReload(Operation &op, unsigned index, StackObject &slot, ArrayRef<unsigned> dying,
                                   ArrayRef<unsigned> living_on, DenseMap<unsigned, unsigned> &moved) {
  // The slot is read at the operation, as a reload in front of it would have.
  ConstantAddress address = getSlotAddress(slot).address;
  Value &state = getFrameState();
  if (Operation *folded = foldX86Operand(op, index, address, state, &moved))
    return folded;
  MOpcode opcode = op.name->opcode;
  if (opcode == MOpcode::LEA64_32r || opcode == MOpcode::LEA64r)
    return foldX86Lea(op, index, address, state, dying, is_contained(living_on, unsigned(X86::EFLAGS)), moved);
  // An integer comparison reads its left operand from memory with its
  // operands swapped, where every reader of the flags has a condition for
  // that.
  if (!isX86IntegerComparison(opcode))
    return nullptr;
  SmallVector<Commutation, 2> swaps;
  getCommutations(op, swaps);
  if (swaps.empty() || (index != swaps[0].index0 && index != swaps[0].index1))
    return nullptr;
  Commutation swap = swaps[0];
  unsigned other = index == swap.index0 ? swap.index1 : swap.index0;
  commute(op, swap);
  DenseMap<unsigned, unsigned> swapped;
  Operation *folded = foldX86Operand(op, other, address, state, &swapped);
  if (!folded) {
    commute(op, swap);
    return nullptr;
  }
  // The indices are those of the operation as it was.
  for (auto [old, fresh] : swapped)
    moved[old == swap.index0 ? swap.index1 : old == swap.index1 ? swap.index0 : old] = fresh;
  return folded;
}

bool X86RegAlloc::classify(const Operation &op, ValueTransfer &transfer) {
  if (TargetRegAlloc::classify(op, transfer))
    return true;
  const OperationName &name = *op.name;
  switch (name.opcode) {
  case MOpcode::XCHG32rr:
    transfer.bits = 32;
    [[fallthrough]];
  case MOpcode::XCHG64rr:
    // The first result gets what the second operand held.
    transfer.kind = ValueTransfer::Move;
    transfer.moves.push_back({name.findMCOperand(2)->index, name.findMCOperand(1)->index});
    transfer.moves.push_back({name.findMCOperand(3)->index, name.findMCOperand(0)->index});
    return true;
  case MOpcode::MOV32mi:
    transfer.bits = 32;
    [[fallthrough]];
  case MOpcode::MOV64mi32: {
    const Property &constant = op.props[name.findSpec(OperandSpec::Immediate)->field];
    transfer.kind = ValueTransfer::SlotConstant;
    transfer.slot = getSpillSlot(op);
    transfer.constant = transfer.bits ? uint32_t(constant.integer) : uint64_t(constant.integer);
    return transfer.slot && !constant.is_address;
  }
  default:
    return false;
  }
}

void X86RegAlloc::getReplacementOperands(const OperationName &original, const Operation &op,
                                         std::vector<std::vector<OperandSource>> &mappings) {
  getX86ReplacementOperands(original, op, mappings);
}

void X86RegAlloc::getRecreated(const Operation &op, SmallVectorImpl<const OperationName *> &names) {
  uint64_t constant;
  if (op.name->opcode == MOpcode::MOV32ri && mir::getRegisterConstant(op, constant) && !constant)
    names.push_back(&getOperation(MOpcode::MOV32r0));
}

void X86RegAlloc::prepare() {
  widenSignExtendedX86Arguments(f);
  narrowValues();
  for (Block *b : f.blocks)
    for (Operation *op : b->operations)
      if (foldsX86WholeRegister(*op->name))
        for (Operand *o : op->operands)
          if (o->c.kind == Constraint::RegClass && !o->c.sub_reg && o->get()->type.sub_reg)
            whole.insert(o->get());
  // Copies for the addresses of tail calls.
  constrainClasses(4);
}

constexpr PhysReg callee_saved[] = {X86::RBX, X86::RBP, X86::R12, X86::R13, X86::R14, X86::R15};

X86Generator::X86Generator()
    : MachineGenerator({.register_names = X86::register_names,
                        .stack = X86::RSP,
                        .frame_pointer = X86::RBP,
                        .flags = X86::EFLAGS,
                        .callee_saved = callee_saved,
                        .moves = x86_moves}) {}

std::unique_ptr<TargetRegAlloc> X86Generator::makeRegAlloc(MIFunction &f) const {
  return std::make_unique<X86RegAlloc>(f, reservedIn(f));
}
} // namespace lamvil::mir
