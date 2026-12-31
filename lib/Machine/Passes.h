//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The target-independent analyses and passes on MIR.
//
//===----------------------------------------------------------------------===//

#pragma once

#include "Machine/Analysis.h"
#include "Machine/MIR.h"
#include <optional>

namespace lamvil::mir {
// The values live at the boundaries of each block: SSA liveness, which looks
// at neither physical registers nor frame slots. An edge operand is read
// behind the terminator of its source. An arbitrary value is never live.
class Liveness {
  // The live-ins of the block numbered N are values[begin[2N]..begin[2N+1]],
  // and the live-outs follow up to begin[2N+2].
  std::vector<Value *> values;
  std::vector<unsigned> begin;
  // Per value, the boundaries it is live at, numbered as the lists above, in no order.
  std::vector<unsigned> blocks_of;
  std::vector<unsigned> blocks_begin;

  ArrayRef<Value *> get(unsigned index) const {
    return ArrayRef<Value *>(values).slice(begin[index], begin[index + 1] - begin[index]);
  }
  ArrayRef<unsigned> getBoundaries(const Value &v) const {
    return ArrayRef<unsigned>(blocks_of).slice(blocks_begin[v.id], blocks_begin[v.id + 1] - blocks_begin[v.id]);
  }
  bool isLive(const Block &b, const Value &v, bool out) const;

public:
  explicit Liveness(const MIFunction &f);
  ArrayRef<Value *> getLiveIn(const Block &b) const { return get(2 * b.number); }
  ArrayRef<Value *> getLiveOut(const Block &b) const { return get(2 * b.number + 1); }
  bool isLiveIn(const Block &b, const Value &v) const { return isLive(b, v, /*out=*/false); }
  bool isLiveOut(const Block &b, const Value &v) const { return isLive(b, v, /*out=*/true); }
  // The numbers of the blocks v is live into, in no order.
  template <typename Fn> void forEachLiveIn(const Value &v, Fn visit) const {
    if (v.id + 1 < blocks_begin.size())
      for (unsigned at : getBoundaries(v))
        if (at % 2 == 0)
          visit(at / 2);
  }
};

// What makes operations equal for common subexpression elimination: those
// with the same words are candidates for merging.
class CSEKey {
  SmallVector<uint64_t, 32> words;

public:
  void add(uint64_t v) { words.push_back(v); }
  void addPointer(const void *p) { add(uint64_t(uintptr_t(p))); }
  void addProperties(const Operation &op);
  // The opcode, the properties and the constraints of the operands.
  void addOpcodeAndProperties(const Operation &op);
  void clear() { words.clear(); }
  ArrayRef<uint64_t> get() const { return words; }
  bool operator==(const CSEKey &other) const { return words == other.words; }
};

class CSEPolicy {
public:
  virtual ~CSEPolicy();
  // Put into Key what op is equal by; false keeps op out.
  virtual bool getKey(const Operation &op, CSEKey &key) const = 0;
  // Make one operation stand for both, redirecting the uses of the other and
  // removing it; the survivor, or null to decline. Existing was seen first
  // and is in a block that dominates that of New, or in the same one; New may
  // survive only in the same one.
  virtual Operation *merge(Operation &existing, Operation &fresh) = 0;
  // The value of which v holds the same bits because a move defines v, as far
  // as the types of both say; null for any other v.
  virtual Value *getMoved(const Value &) const { return nullptr; }
};

// Equal opcodes, operand values and properties make equal operations; the one
// seen first stays. Terminators, kept and distinct operations stay out.
class StructuralCSE : public CSEPolicy {
public:
  bool getKey(const Operation &op, CSEKey &key) const override;
  Operation *merge(Operation &existing, Operation &fresh) override;
};

// For a target on which `move32` moves 32 bits and clears those above.
class MoveCSE : public StructuralCSE {
  const MOpcode move32;

protected:
  static void addResultClasses(const Operation &op, CSEKey &key);

public:
  explicit MoveCSE(MOpcode move32) : move32(move32) {}
  bool getKey(const Operation &op, CSEKey &key) const override;
  Value *getMoved(const Value &v) const override;
};

// The import clears the upper half of what need not have it clear, such as a
// block argument. Where that turned out to be the result of an instruction
// that does so itself, drop the move.
void removeUpperHalfClears(MIFunction &f, MOpcode move32);

// Let every use of a result of op read that result of replacement instead,
// and remove op.
void replaceOperation(Operation &op, Operation &replacement);

// Merge the operations that policy finds equal. Blocks are visited in
// preorder, that of the dominator tree, and an operation merges only with an
// earlier one whose block dominates its own.
void eliminateCommonSubexpressions(const DomTree &dt, ArrayRef<Block *> preorder, CSEPolicy &policy);

// Put every operation that is free to move into the block that suits it:
// hoist each to the deepest definition among its operands, merge common
// subexpressions with policy and the block arguments that then hold what
// another value holds, and sink each to the least frequent block that still
// dominates its uses. A constant gets a definition for each group of its uses
// that one definition above would not serve on every path. Operations that
// nothing reads are removed.
//
// values in the registers of unspillable cannot cross a block boundary.
void placeOperations(MIFunction &f, const CFGInfo &cfg, const RegUnits &unspillable, CSEPolicy &policy);

// Disjoint whole registers that the same values compete for.
struct PressureBank {
  RegUnits registers;

  unsigned getCapacity() const { return std::popcount(registers.bits); }
  // The registers a value of this type, or an operand with this constraint,
  // may be in.
  uint64_t domain(const Constraint &c) const {
    switch (c.kind) {
    case Constraint::FixedReg:
      return (registers & getUnits(c.reg)).bits;
    case Constraint::RegClass:
      return (registers & getClassUnits(c.reg_class)).bits;
    default:
      return 0;
    }
  }
};

struct ScheduleOptions {
  // Registers the allocator cannot save, such as a flags register: no value
  // of one may be live across a write of it, nor into another block than one
  // whose only predecessor defines it.
  ArrayRef<PhysReg> unspillable;
  // Registers the allocator does not assign, such as the stack pointer: their
  // values pass between blocks, but every read of one comes before the next
  // definition.
  ArrayRef<PhysReg> single_registers;
  // Insert in front of before a cheaper, repeatable computation of the
  // unspillable result of original; null, with nothing changed, if there is
  // none. What it reads of such a register is computed right in front of it.
  function_ref<Operation *(Operation &original, Operation &before)> recompute;
  // Turn the producer of result into one that can be repeated, in its place,
  // and redirect the uses of the old results; the new value of result, or
  // null with nothing changed.
  function_ref<Value *(Value &result)> prepare;
};

// Order the operations of each block of the placed f so that register
// pressure stays low, with unscheduled operations first and the terminator
// last, and repair the lifetimes of the unspillable registers. Return why
// one could not be repaired, where the target has no way to compute its value
// again; f is of no use then.
[[nodiscard]] std::string scheduleFunction(MIFunction &f, const DomTree &dt, const ScheduleOptions &options);

// Whether the target wants second, which reads a result of first in its
// block, right behind First: a pair such as a comparison and a branch that
// the processor fuses.
using ShouldScheduleAdjacent = function_ref<bool(const Operation &first, const Operation &second)>;
// The pairs of operands of an operation that register allocation may swap.
using CanCommute = function_ref<void(const Operation &op, SmallVectorImpl<std::pair<unsigned, unsigned>> &swaps)>;
// Whether an operation with a tied operand needs no copy of it, because the
// target has a form with a separate result.
using HasSeparateResult = function_ref<bool(const Operation &op)>;

// Reorder the blocks of the scheduled, unallocated f where a bounded search
// finds an order that needs fewer spills, copies or saved registers without
// raising the peak demand of a bank above that of the given order and its
// capacity.
void schedulePressure(MIFunction &f, const Liveness &live, ArrayRef<PressureBank> banks, ArrayRef<PhysReg> unspillable,
                      ShouldScheduleAdjacent policy, CanCommute commute, HasSeparateResult is_separate);

// Move an operation in front of a call where fewer values live across the call
// then, or as many and one of them is the result of an earlier call, which
// needs a copy to do so. Banks says which registers can stand in for others.
void hoistCallReaders(MIFunction &f, const Liveness &live, ArrayRef<PressureBank> banks);

// Where the reader of the flags of a producer waits for a chain of operations
// that the producer does not depend on, the producer would issue behind the
// chain. Move each producer of one of registers that has no other result in
// use and touches neither the flags nor memory up past what its first reader
// in the block depends on, with the operations right in front of it that only
// feed it. Pairs that policy wants adjacent stay.
void hoistFlagProducers(MIFunction &f, ArrayRef<PhysReg> registers, ShouldScheduleAdjacent policy);

// Let spill slots of the allocated f share memory where they are not live at
// the same time. get_stored_bytes says how many bytes an operation that does
// nothing but store to the start of a slot writes, 0 for any other.
void shareSpillSlots(MIFunction &f, function_ref<unsigned(const Operation &)> get_stored_bytes);

// How a target copies a value from one register to another, and reloads one.
struct RegisterCopies {
  // Whether an operation does nothing but copy its operand to its result.
  function_ref<bool(const Operation &)> is;
  // Copy a value into reg in front of before.
  function_ref<Value &(Operation &before, Value &v, unsigned reg)> make;
  // Whether an operation does nothing but load a spill slot into a register.
  function_ref<bool(const Operation &)> is_reload;
};

// After allocation, move the instructions of each block that a conditional
// branch alone enters and that ends in a jump in front of that branch, where
// they read and write registers only, write none that the branch or the other
// successor needs, and the block runs at least a third as often as the other
// successor. Moves that cannot precede the producer of the flags stay out of
// its pair with the branch, if policy wants them adjacent. A block stays where
// another one has the same moves, or where they would widen what
// shrink-wrapping saves of callee_saved.
//
// Then, where the copies that a back edge makes stay in a block with a jump,
// have the loop take the values in the registers they are copied from and copy
// them at its top, if the other edges into the loop run less often.
void hoistEdgeMoves(MIFunction &f, const CFGInfo &cfg, ShouldScheduleAdjacent policy, const RegUnits &callee_saved,
                    const RegisterCopies &copying);

// Check the invariants of MIR that hold at every stage. Returns the first
// violation, or an empty string.
std::string verifyFunction(const MIFunction &f);

// Whether op stays whoever reads its results: a terminator, a kept, unscheduled
// or clobbering operation, one without results, and whatever takes part in the
// state chain.
bool hasEffect(const Operation &op);

// Remove the operations and block arguments that nothing with an effect
// needs, on scheduled or unscheduled MIR, before or after allocation; whether
// any went.
bool removeDeadCode(MIFunction &f);

// The block arguments that hold what another value holds wherever they are
// read, each with that value, its leader. The arguments of a block that skip
// names keep to themselves. An edge that passes a value that get_moved, as
// CSEPolicy::getMoved(), traces to another counts as passing that one. With
// any_bits, those of different subregisters may be equal as well, in the bits
// that all of the equal ones and the values passed to them have.
std::vector<std::pair<Value *, Value *>> equalArguments(MIFunction &f, function_ref<Value *(const Value &)> get_moved,
                                                        function_ref<bool(const Block &)> skip = nullptr,
                                                        bool any_bits = false);

// A copy of v in front of before for a register of Class, or of the class of
// v with NoClass.
using MakeCopy = function_ref<Value &(Operation &before, Value &v, unsigned reg_class)>;
// The class whose registers a copy of v may be in; NoClass if it has none.
using CopyRegisterClass = function_ref<unsigned(const Value &v)>;

// Before allocation, give each value that an operand reads in a smaller class
// than its own that class, or the operand a copy in it: the allocator keeps a
// value in its own class and has no copy for an operand. Only classes within
// the one a value is copied in count. Narrowing needs min_registers allocatable
// registers in the class; an entry argument, a value that lives beyond its
// block and one during whose life the narrowed values of the block fill the
// class take the copy.
void constrainOperandClasses(MIFunction &f, MakeCopy copy, CopyRegisterClass copy_class, const RegUnits &unallocatable,
                             unsigned min_registers);
} // namespace lamvil::mir
