//===- TargetRegAlloc.h - Copies, spills and reloads of a target -*- C++ -*-===//
#pragma once

#include "Machine/IdMap.h"
#include "Machine/RegAlloc.h"
#include <span>

namespace lamvil::mir {
// The registers of a target and the instructions that move them.
struct RegisterMoves {
  // An instruction that stores or loads `size` bytes.
  struct Access {
    MOpcode load, store;
    uint8_t size;
    bool is_vector;
    // Stores an immediate; NONE if there is none.
    MOpcode store_constant = MOpcode::NONE;
  };
  uint8_t general_class, vector_class;
  // The vector registers of which a call keeps all 128 bits or none. On AArch64, a call keeps the lower halves of v8 to
  // v15.
  uint8_t whole_vector_class;
  // What instructions declare for scalars of 32 and 64 bits in a vector register.
  uint8_t scalar_classes[2];
  // The one of 32 bits clears those above.
  MOpcode move32, move64, move_vector;
  // Computes an address, of which 32 bits count; or NONE.
  MOpcode address32;
  std::span<const Access> accesses;
};

// Whether op does nothing but copy a general purpose or vector register, as
// allocation makes such copies. A 32-bit move that clears the upper half for a
// reader does more.
bool isRegisterCopy(const RegisterMoves &moves, const Operation &op);
// Copy v, allocated, into reg in front of before.
Value &copyInto(MIFunction &f, const RegisterMoves &moves, Operation &before, Value &v, unsigned reg);
// The spill slot that the memory operand of op addresses, if it is nothing
// else; null for an incoming slot of an argument, which nothing stores to.
StackObject *getSpillSlot(const Operation &op);
// The bytes that a plain store to a spill slot writes, 0 for any other
// operation.
unsigned getStoredBytes(const RegisterMoves &moves, const Operation &op);

// Answers what follows from the RegisterMoves. A target adds what it folds.
class TargetRegAlloc : public RegAllocTarget {
protected:
  MIFunction &f;
  const RegisterMoves &moves;
  // The results that are read only as 32 bits or fewer although their
  // instruction writes a whole register.
  IdSet narrow;
  // The narrow values that an instruction reads as a whole register, which
  // it could read from their slot instead: the slot keeps 8 bytes.
  IdSet whole;
  // The slots of vector registers.
  DenseSet<const StackObject *> vector_slots;
  // The vector values that are scalars, with their bits.
  const DenseMap<const Value *, unsigned> scalars;
  // The frame-ready state, which the stack accesses read.
  Value *frame_state = nullptr;

  TargetRegAlloc(MIFunction &f, const RegisterMoves &moves, ArrayRef<PhysReg> reserved);
  Value &getFrameState() {
    if (!frame_state)
      frame_state = &makeFrameState(f);
    return *frame_state;
  }
  static AddressMode getSlotAddress(StackObject &slot) {
    AddressMode mode;
    mode.has_address = true;
    mode.address.symbol_kind = ConstantAddress::Slot;
    mode.address.object = &slot;
    return mode;
  }
  const RegisterMoves::Access &accessOf(bool is_vector, uint64_t size) const {
    return *std::find_if(moves.accesses.begin(), moves.accesses.end(),
                         [&](const auto &x) { return x.is_vector == is_vector && x.size == size; });
  }
  // Whether 32 bits are all that a move of v has to carry.
  bool isNarrowMove(const Value &v) const;
  void narrowValues();
  // Has operands of a class with fewer registers than others read copies.
  void constrainClasses(unsigned min_registers);

public:
  // Narrow the values and constrain the classes of f for allocation.
  virtual void prepare() { narrowValues(); }

  Value &makeCopy(Operation &before, Value &v, unsigned reg_class) override;
  Value &rematerialize(Operation &before, Value &v) override;
  void getCommutations(const Operation &, SmallVectorImpl<Commutation> &) override {}
  StackObject &makeSpillSlot(const Value &v) override;
  Value &spill(Operation &before, Value &v, StackObject &slot) override;
  Value &reload(Operation &before, StackObject &slot) override;
  bool swap(Operation &, Value &, Value &, std::pair<Value *, Value *> &) override { return false; }
  Operation *foldReload(Operation &, unsigned, StackObject &, ArrayRef<unsigned>, ArrayRef<unsigned>,
                        DenseMap<unsigned, unsigned> &) override {
    return nullptr;
  }
  bool foldsReload(const Operation &, unsigned) override { return false; }
  Operation *foldConstant(Operation &, unsigned, Value &, DenseMap<unsigned, unsigned> &) override { return nullptr; }
  bool isConstantPoolLoad(const Operation &) override { return false; }
  bool classify(const Operation &op, ValueTransfer &transfer) override;
  unsigned getCopyClass(const Value &v) override;
  unsigned getWrittenClass(const Value &v) override;
  Constraint getStandInType(const Value &v, unsigned reg_class) override;
  void getReplacementOperands(const OperationName &, const Operation &,
                              std::vector<std::vector<OperandSource>> &) override {}
  void getRecreated(const Operation &, SmallVectorImpl<const OperationName *> &) override {}
  unsigned getValueBits(const Value &v) override;
  unsigned getMovedBits(const Value &v) override;
  unsigned getOperandBits(const Operation &op, unsigned index) override;
  bool getConstantRead(const Operation &, ConstantKey &) override { return false; }
};
} // namespace lamvil::mir
