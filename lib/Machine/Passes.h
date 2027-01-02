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
struct RegisterMoves;

// The SSA values that are live into and out of each block. Physical registers
// and frame slots are not tracked. An edge operand is read after the terminator
// of the source block. An arbitrary value is never live.
class Liveness {
  // The live-ins of the block numbered N are values[begin[2N]..begin[2N+1]],
  // and the live-outs follow up to begin[2N+2].
  OwnedVec<Value *> values;
  OwnedVec<unsigned> begin;
  // For each value, the lists above that contain it, as 2N (live-in of block N)
  // or 2N+1 (live-out), unordered.
  OwnedVec<unsigned> blocks_of;
  OwnedVec<unsigned> blocks_begin;

  ArrayRef<Value *> get(unsigned index) const {
    return ArrayRef<Value *>(values).slice(begin[index], begin[index + 1] - begin[index]);
  }
  ArrayRef<unsigned> getBoundaries(const Value &v) const {
    return ArrayRef<unsigned>(blocks_of).slice(blocks_begin[v.id], blocks_begin[v.id + 1] - blocks_begin[v.id]);
  }
  bool isLive(const Block &b, const Value &v, bool out) const;

public:
  // Stop when the lists have more than `max_size` elements. isComplete() is then
  // false and the lists must not be read.
  explicit Liveness(const MIFunction &f, size_t max_size = SIZE_MAX);
  bool isComplete() const { return blocks_begin[blocks_begin.size() - 1] == blocks_of.size(); }
  ArrayRef<Value *> getLiveIn(const Block &b) const { return get(2 * b.number); }
  ArrayRef<Value *> getLiveOut(const Block &b) const { return get(2 * b.number + 1); }
  bool isLiveIn(const Block &b, const Value &v) const { return isLive(b, v, /*out=*/false); }
  bool isLiveOut(const Block &b, const Value &v) const { return isLive(b, v, /*out=*/true); }
  // Call `visit` with the number of each block that `v` is live into, in no
  // particular order.
  template <typename Fn> void forEachLiveIn(const Value &v, Fn visit) const {
    if (v.id + 1 < blocks_begin.size())
      for (unsigned at : getBoundaries(v))
        if (at % 2 == 0)
          visit(at / 2);
  }
};

// The key of an operation for common subexpression elimination. Operations with
// equal keys are candidates for merging.
class CSEKey {
  SmallVector<uint64_t, 32> words;

public:
  void add(uint64_t v) { words.push_back(v); }
  void addPointer(const void *p) { add(uint64_t(uintptr_t(p))); }
  void addProperties(const Operation &op);
  // Add the opcode, the properties and the constraints of the operands.
  void addOpcodeAndProperties(const Operation &op);
  void clear() { words.clear(); }
  ArrayRef<uint64_t> get() const { return words; }
  bool operator==(const CSEKey &other) const { return words == other.words; }
};

class CSEPolicy {
public:
  virtual ~CSEPolicy();
  // Set `key` to the key of `op`. Return false if `op` must not be merged.
  virtual bool getKey(const Operation &op, CSEKey &key) const = 0;
  // Merge two operations with equal keys: redirect the uses of one to the other
  // and remove it. Return the survivor, or null to decline. The block of
  // `existing` dominates that of `fresh` or is the same; `fresh` may survive
  // only if it is the same.
  virtual Operation *merge(Operation &existing, Operation &fresh) = 0;
  // If a move defines `v`, return the source of the move, which has the same
  // bits within the types of both. Otherwise return null.
  virtual Value *getMoved(const Value &) const { return nullptr; }
};

// Merge operations with equal opcodes, operand values and properties into the
// first one. Terminators, kept and distinct operations are not merged.
class StructuralCSE : public CSEPolicy {
public:
  bool getKey(const Operation &op, CSEKey &key) const override;
  Operation *merge(Operation &existing, Operation &fresh) override;
};

// A policy for targets with an instruction `move32` that moves 32 bits and
// clears the upper bits.
class MoveCSE : public StructuralCSE {
  const MOpcode move32;

protected:
  static void addResultClasses(const Operation &op, CSEKey &key);

public:
  explicit MoveCSE(MOpcode move32) : move32(move32) {}
  bool getKey(const Operation &op, CSEKey &key) const override;
  Value *getMoved(const Value &v) const override;
};

// Remove each move32 whose operand is known to have a clear upper half. The
// import adds a move32 for any value that may have upper bits set, such as a
// block argument, before it is known which instruction defines the value.
void removeUpperHalfClears(MIFunction &f, MOpcode move32);

// Redirect the uses of each result of `op` to the corresponding result of
// `replacement`, and remove `op`.
void replaceOperation(Operation &op, Operation &replacement);

// Merge the operations that `policy` finds equal. `preorder` is a preorder of
// the dominator tree. An operation is merged only with an earlier one whose
// block dominates its own.
void eliminateCommonSubexpressions(const DomTree &dt, ArrayRef<Block *> preorder, CSEPolicy &policy);

// Move each operation that is free to move to the best block:
//   1. Hoist it to the block of the deepest definition among its operands.
//   2. Merge common subexpressions with `policy`, and block arguments that are then equal.
//   3. Sink it to the least frequent block that still dominates its uses, but
//      not away from operands whose last use it is, such as those of c = or a, b.
// A constant gets several definitions if a single one above all uses would run
// more often than they do, or on paths without a use. Operations whose results
// are unused are removed.
//
// A value in a register of `unspillable` never crosses a block boundary.
void placeOperations(MIFunction &f, const CFGInfo &cfg, const RegUnits &unspillable, CSEPolicy &policy);

// A set of registers that the same values compete for. Banks are disjoint and
// contain whole registers.
struct PressureBank {
  RegUnits registers;

  unsigned getCapacity() const { return std::popcount(registers.bits); }
  // Return the registers of the bank that a value or operand with the
  // constraint `c` may be in.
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
  // Registers that the allocator cannot save, such as a flags register. A value
  // in one must not be live across a write of the register. It may be live into
  // a block only if the only predecessor of the block defines it.
  ArrayRef<PhysReg> unspillable;
  // Registers that the allocator does not assign, such as the stack pointer. A
  // value in one may be live into any block, but must be read before the next
  // definition of the register.
  ArrayRef<PhysReg> single_registers;
  // Insert a cheaper computation of the unspillable result of `original`
  // directly before `before`. It must be repeatable, and an unspillable
  // register that it reads must be computed directly before it. Return null,
  // with nothing changed, if there is none.
  function_ref<Operation *(Operation &original, Operation &before)> recompute;
  // Replace the producer of `result` with an operation that can be repeated,
  // and redirect the uses of the old results. Return the value that replaces
  // `result`, or null with nothing changed.
  function_ref<Value *(Value &result)> prepare;
};

// Schedule each block of `f`, after placeOperations(), for low register
// pressure. Unscheduled operations go first and the terminator last. If a value
// in an unspillable register would be live across a write of the register,
// compute it again. Return an empty string, or an error message if the target
// cannot compute the value again; `f` is then invalid.
[[nodiscard]] std::string scheduleFunction(MIFunction &f, const DomTree &dt, const ScheduleOptions &options);

// Whether `second`, which reads a result of `first` in the same block, should
// directly follow `first`, e.g. a comparison and a branch that the processor
// fuses.
using ShouldScheduleAdjacent = function_ref<bool(const Operation &first, const Operation &second)>;
// Add the pairs of operands of `op` that register allocation may swap to
// `swaps`.
using CanCommute = function_ref<void(const Operation &op, SmallVectorImpl<std::pair<unsigned, unsigned>> &swaps)>;
// Whether the target has a form of `op`, which has a tied operand, with a
// separate result, so that the operand needs no copy.
using HasSeparateResult = function_ref<bool(const Operation &op)>;

// Reorder the operations in each block of `f`, after scheduling and before
// register allocation, if a bounded search finds an order with fewer spills,
// copies or saved registers. The new order does not raise the peak demand of a
// bank above both the previous peak and the capacity of the bank.
void schedulePressure(MIFunction &f, const Liveness &live, ArrayRef<PressureBank> banks, ArrayRef<PhysReg> unspillable,
                      ShouldScheduleAdjacent policy, CanCommute commute, HasSeparateResult is_separate);

// Hoist an operation above a call if fewer values are then live across the
// call:
//   x = ...; call; y = op x  =>  x = ...; y = op x; call
// Also hoist it if the number stays the same but x is the result of an earlier
// call, which would need a copy to survive the call. Values are counted
// separately for each bank.
void hoistCallReaders(MIFunction &f, const Liveness &live, ArrayRef<PressureBank> banks);

// Hoist an operation that defines a flags register above the operations that
// its first reader in the block depends on:
//   chain; cmp; cmov  =>  cmp; chain; cmov
// Otherwise the cmp issues after a chain that it does not depend on. Operations
// directly before the producer that only feed it move along. A producer stays
// if another of its results is used, if it accesses memory or reads the flags,
// or if `policy` wants it adjacent to the reader. `registers`: the flags
// registers.
void hoistFlagProducers(MIFunction &f, ArrayRef<PhysReg> registers, ShouldScheduleAdjacent policy);

// After register allocation, move the contents of spill slots to registers of
// `callee_saved` that the function saves anyway:
//   mov [rsp], rdi; call; mov rdi, [rsp]  =>  mov rbx, rdi; call; mov rdi, rbx
// Then let spill slots that are not live at the same time share memory.
// `live_registers`: those live into each block, by block number.
void assignSpillSlots(MIFunction &f, const RegisterMoves &moves, ArrayRef<RegUnits> live_registers,
                      RegUnits callee_saved);

// Target hooks to recognize and create register copies, and to recognize
// reloads.
struct RegisterCopies {
  // Whether an operation does nothing but copy its operand to its result.
  function_ref<bool(const Operation &)> is;
  // Insert a copy of `v` into `reg` directly before `before`.
  function_ref<Value &(Operation &before, Value &v, unsigned reg)> make;
  // Whether an operation does nothing but load a spill slot into a register.
  function_ref<bool(const Operation &)> is_reload;
};

// After register allocation, remove jumps from blocks that only have the moves
// of an edge.
//
// If the only predecessor of block B ends in a conditional branch, hoist the
// instructions of B above the branch:
//   jcc B; ...; B: mov; jmp C  =>  mov; jcc C; ...
// The instructions must only access registers (EdgeMoves.cpp has an exception
// for reloads) and must not write a register that the branch or the other
// successor needs. B must run at least a third as often as the other successor.
// If `policy` wants the producer of the flags adjacent to the branch, no move
// is placed between them. B is left alone if another block has the same moves,
// which the emitter merges, or if shrink-wrapping would then have to save more
// of `callee_saved`.
//
// If a back edge still needs a block with copies and a jump, let the loop take
// the values in the source registers of the copies, and copy them at the top of
// the loop. This is done if the other edges into the loop run less often than
// the back edge.
//
// Return the registers that are live into each block, by block number.
OwnedVec<RegUnits> hoistEdgeMoves(MIFunction &f, const CFGInfo &cfg, ShouldScheduleAdjacent policy,
                                  const RegUnits &callee_saved, const RegisterCopies &copying);

// Check the invariants of MIR that hold at every stage. Return a message for
// the first violation, or an empty string.
std::string verifyFunction(const MIFunction &f);

// Whether `op` must stay even if its results are unused: a terminator, a kept,
// unscheduled or clobbering operation, an operation without results, or one in
// the state chain.
bool hasEffect(const Operation &op);

// Remove the operations and block arguments that no operation with an effect
// (see hasEffect()) depends on. Return whether any was removed. Works on
// scheduled and unscheduled MIR, before and after register allocation.
bool removeDeadCode(MIFunction &f);

// Return pairs (block argument, leader): the argument always holds the same
// value as its leader, because every edge passes the leader or because both are
// arguments of one block and receive equal values. Moves are looked through
// with `get_moved`, see CSEPolicy::getMoved(). Arguments of a block for which
// `skip` returns true are ignored. If `any_bits` is set, values of different
// subregisters may be equal, too. They then agree only in the bits that all of
// them, and the values passed to them, have.
struct EqualArgument {
  Value *argument, *leader;
};
OwnedVec<EqualArgument> equalArguments(MIFunction &f, function_ref<Value *(const Value &)> get_moved,
                                       function_ref<bool(const Block &)> skip = nullptr, bool any_bits = false);

// Insert a copy of `v` directly before `before`. The copy has register class
// `reg_class`, or that of `v` if it is no_class.
using MakeCopy = function_ref<Value &(Operation &before, Value &v, unsigned reg_class)>;
// Return the register class that a copy of `v` may be in, or no_class if `v`
// cannot be copied.
using CopyRegisterClass = function_ref<unsigned(const Value &v)>;

// Before register allocation, satisfy each operand whose register class is
// smaller than that of its value, as the allocator does not do so. Either
// narrow the value to the class of the operand, or insert a copy:
//   use v:small  =>  c:small = copy v; use c
// The value is copied if it is an entry argument or live in more than one
// block, if the class has fewer than `min_registers` allocatable registers, or
// if values narrowed before already occupy all of them. Operand classes that
// are not within `copy_class(v)` are ignored.
void constrainOperandClasses(MIFunction &f, MakeCopy copy, CopyRegisterClass copy_class, const RegUnits &unallocatable,
                             unsigned min_registers);
} // namespace lamvil::mir
