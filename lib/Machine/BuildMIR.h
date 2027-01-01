//===- BuildMIR.h - From selected instructions to MIR -----------*- C++ -*-===//
#pragma once

#include "Machine/MIR.h"
#include <optional>
#include <string>

namespace lamvil::mir {
class MIRBuilder {
public:
  virtual ~MIRBuilder() = default;
  // Fills the empty function with the instructions. Returns why it cannot, or
  // an empty string.
  std::string run();

protected:
  // What the target calls the parts that both have.
  struct Traits {
    PhysReg stack, flags;
    // What a landing pad gets.
    PhysReg exception, selector;
    // The registers that a call may change.
    RegUnits caller_saved;
    // Those that a call of a preserve_none function may change besides.
    RegUnits callee_saved;
    // Between the arguments on the stack and the frame, when the function begins.
    unsigned return_address_bytes;
    // Moves of 64 bits, and of 32 that clears those above; the sum of an
    // address; and a jump on a condition.
    MOpcode move, move32, address, branch;
  };
  MIRBuilder(const MFunction &in, MIFunction &f, const Traits &traits) : in(in), f(f), traits(traits) {}

  // The number of a register of the code generator.
  virtual PhysReg physReg(uint32_t r) const = 0;
  virtual uint8_t classNumber(RegClass c) const = 0;
  // Builds an instruction that only this target has; false for any other.
  virtual bool buildSpecial(const MInst &) { return false; }
  // The registers that the call `i` changes.
  virtual RegUnits clobbersOf(const MInst &) { return traits.caller_saved; }
  // The condition of a reader of `flags`.
  virtual unsigned conditionOn(const Value &, unsigned condition) { return condition; }
  // A condition that says whether one of two holds, if there is one.
  virtual std::optional<unsigned> eitherOf(unsigned, unsigned) { return std::nullopt; }
  virtual MOpcode invokeOf(MOpcode call) const = 0;

  void fail(const char *reason) {
    if (failure.empty())
      failure = reason;
  }
  Operation &append(Operation &op) {
    current->operations.push_back(f.alloc, &op);
    op.parent = current;
    op.loc = loc;
    if (in.has_value_records)
      placeRecords(op);
    return op;
  }
  Block &addBlock() {
    Block &b = f.createBlock();
    f.blocks.push(&b);
    source_of.push(number);
    return b;
  }

  Value &makeArbitrary(RegClass c);
  Value &frameState();
  Value &arbitraryState();
  // Behind all loads so far.
  Value &orderedState();

  // Gives `op` the pending records if it is one that has an effect.
  void placeRecords(Operation &op);

  Value *valueOf(const MOperand &x);
  void define(const MOperand &x, Value &v);
  Constraint constraintOf(RegClass c) const {
    const RegisterClass &reg_class = register_classes[classNumber(c)];
    return Constraint::regClass(reg_class.whole, reg_class.part);
  }
  AddressMode address(const MMem &a, Value *&base, Value *&index, bool &in_frame);

  OwnedVec<uint32_t> reversePostOrder() const;
  void createBlocks();
  void buildBlock(uint32_t b);
  void build(const MInst &i);
  void buildCopy(std::span<const MOperand> operands);
  bool isStack(const MOperand &x) const { return x.index < first_virtual && physReg(x.index) == traits.stack; }
  void copyStackPointer(std::span<const MOperand> operands);
  bool isRounded(const OperationName &name) const;
  // `opc`: in place of that of `i`.
  Operation &buildInstruction(const MInst &i, MOpcode opc);
  Operation &buildInstruction(const MInst &i) { return buildInstruction(i, i.opc); }
  void endWithInvoke(Operation &call);
  void buildTerminators(std::span<const uint32_t> insts);
  void branch(unsigned condition, uint32_t taken, uint32_t other);
  void tableJump(const MInst &i);
  void returnFrom(const MInst &i);
  void tailCall(const MInst &i);
  void jump(uint32_t to);
  void setProbabilities(std::span<const uint32_t> weights);
  uint32_t weightOf(uint32_t to) const;
  void fillEdges(uint32_t b);
  void removeEqualStackPointers();

  const MFunction &in;
  MIFunction &f;
  const Traits traits;
  std::string failure;
  OwnedVec<Value *> vregs;
  OwnedVec<StackObject *> slots;
  // By numbers of blocks of the MFunction.
  OwnedVec<Block *> blocks;
  OwnedVec<Value *> end_states, end_stack_pointers;
  OwnedVec<uint32_t> pad_blocks;
  // The block of the MFunction that each block belongs to, by Block::Number.
  OwnedVec<uint32_t> source_of;
  Block *exit = nullptr;
  OwnedVec<MOperand> return_regs;
  OwnedVec<Value *> stack_arguments;

  // Of the current block.
  uint32_t number = 0, loc = 0;
  Block *current = nullptr;
  // The state of memory, and those of the loads that read it.
  Value *effect = nullptr;
  SmallVector<Value *, 8> loads;
  Value *phys[max_registers] = {};
  Value *stack_pointer = nullptr;
  // The slot of the arguments in memory between ADJCALLSTACKDOWN and
  // ADJCALLSTACKUP, and the register with its address.
  StackObject *outgoing = nullptr;
  MReg outgoing_base = no_mreg;
  uint32_t invoke_pad = ~0u;
  SmallVector<RecordPlace, 8> pending_records;
  // The last operation with an effect.
  const Operation *last_effect = nullptr;
  // MIFunction::getNumOperationIds() at the start of the current block.
  uint32_t first_operation = 0;

  Value *frame_state = nullptr, *arbitrary_state = nullptr;
};
} // namespace lamvil::mir
