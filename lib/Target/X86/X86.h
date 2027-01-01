//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The passes on MIR for x86-64.
//
//===----------------------------------------------------------------------===//

#pragma once

#include "Machine/Generate.h"
#include "Target/X86/Registers.h"

namespace lamvil::mir {
// Condition codes: the low four bits are the condition an instruction
// encodes. Float marks one on the flags of a floating-point comparison, and
// with FloatParity it also tests the parity flag.
namespace X86Cond {
enum : unsigned {
  Overflow = 0x0,
  NotOverflow = 0x1,
  Below = 0x2,
  AboveEqual = 0x3,
  Equal = 0x4,
  NotEqual = 0x5,
  BelowEqual = 0x6,
  Above = 0x7,
  Sign = 0x8,
  NotSign = 0x9,
  Parity = 0xA,
  NotParity = 0xB,
  Less = 0xC,
  GreaterEqual = 0xD,
  LessEqual = 0xE,
  Greater = 0xF,
  Negated = 0x1,
  Float = 0x10,
  FloatParity = 0x20,
};
} // namespace X86Cond

// The pairs of operands of op that register allocation may swap, by changing
// what the instruction needs changed with them, the most natural first.
void getX86Commutations(const Operation &op, SmallVectorImpl<std::pair<unsigned, unsigned>> &swaps);

// Whether an instruction with a tied source computes the same with its two
// register sources swapped and nothing else changed.
bool isX86TiedCommutative(const OperationName &name);
// Have every reader of flags test the condition for swapped operands, or with
// apply false only tell whether all of them can.
bool swapX86ConditionsOfReaders(Value &flags, bool apply = true);

// Whether swapping two operands of op is all that commuting them takes.
bool isPlainX86Commutation(const Operation &op);
// Change what swapping the operands of getX86Commutations() needs changed with them: the condition of a
// conditional move, or those that the readers of a comparison test.
void adjustX86Commutation(Operation &op);

// Split a commutative instruction that reads memory, where the register source
// it overwrites is read again, into a load and the instruction on registers
// with its sources swapped. The load takes the place of a copy of the source.
void unfoldX86TiedReads(MIFunction &f, const Liveness &live);

// Let the readers of the flags of `test r, r` read those of the instruction in
// the same block that computes r, if they tell the same about it.
void reuseX86Flags(MIFunction &f);

// Insert in front of before an instruction that sets the flags op sets, as far
// as their readers look at them, and is cheaper than op or can be repeated
// where op cannot; null if there is none.
Operation *recomputeX86Flags(Operation &op, Operation &before);
// Turn the producer of flags, which cannot be repeated as it is, into
// instructions in its place of which the one that sets the flags can; the new
// flags, which all readers then read, or null with nothing changed.
Value *prepareX86FlagRematerialization(Value &flags);

// Make each block argument of at most 32 bits whose register is known to
// hold its sign beyond bit 31 a value of the whole register: its readers take
// all of it, and a 32-bit copy, store or reload would clear the upper half.
void widenSignExtendedX86Arguments(MIFunction &f);

// Read operand index of op at address, in State, instead of from a register:
// put the memory form in the place of op and return it, or null with nothing
// changed if there is none that reads the value alone and whole. A register
// tested against itself becomes a comparison of memory with zero. The
// register results keep their identity. Moved gets the new index of each
// other register operand.
Operation *foldX86Operand(Operation &op, unsigned index, const ConstantAddress &address, Value &state,
                          DenseMap<unsigned, unsigned> *moved = nullptr);
// Whether foldX86Operand() has a form that reads operand index of op from a
// stack slot, also an integer comparison with its operands swapped.
bool foldsX86Reload(const Operation &op, unsigned index);
// Whether a memory form of name reads 64 bits in place of a register.
bool foldsX86WholeRegister(const OperationName &name);
// As foldX86Operand(), reading what the definition of constant loads: an
// entry of the constant pool, where the form reads exactly it, or an argument
// in its incoming stack slot, where the form reads no more.
Operation *foldX86Constant(Operation &op, unsigned index, const Value &constant, DenseMap<unsigned, unsigned> &moved);
// Whether op is a whole load of an entry of the constant pool.
bool isX86ConstantPoolLoad(const Operation &op);
// Make the address computation op, the sum of two registers of which operand
// index is read at address instead, an addition of memory to the other
// register, which dying has to name; null with nothing changed where it is
// none, or the flags live on across it.
Operation *foldX86Lea(Operation &op, unsigned index, const ConstantAddress &address, Value &state,
                      ArrayRef<unsigned> dying, bool flags_live_on, DenseMap<unsigned, unsigned> &moved);
// A comparison of two integer registers.
bool isX86IntegerComparison(MOpcode opcode);
// For ValueFlowCheck: what op, a whole load from the constant pool or of an
// argument from its incoming slot, reads.
// The value of the register that op, an instruction without register
// operands, sets to an integer, as an unsigned number; false for any other.
bool getX86RegisterConstant(const Operation &op, uint64_t &constant);
bool getX86ConstantRead(const Operation &op, ConstantKey &key);
// For ValueFlowCheck: where op, which a fold made of an operation named
// original, reads each operand of that one, one list per possibility.
void getX86ReplacementOperands(const OperationName &original, const Operation &op,
                               std::vector<std::vector<OperandSource>> &mappings);

// Read a constant from the pool in the instruction that uses it where that is
// its only use and in its block, and a scalar one in all its readers in loops
// that clobber every XMM register.
void foldConstantLoads(MIFunction &f, const LoopTree &lt);

class X86Generator final : public MachineGenerator {
public:
  X86Generator();
  std::string emit(const MFunction &in, MIFunction &f, const CFGInfo &cfg, const FunctionInfo &info,
                   FunctionCode &out) const override;

private:
  std::string build(const MFunction &in, MIFunction &f) const override;
  void place(MIFunction &f, const CFGInfo &cfg) const override;
  std::unique_ptr<TargetRegAlloc> makeRegAlloc(MIFunction &f) const override;
  bool fuses(const Operation &first, const Operation &second) const override;
  Operation *recomputeFlags(Operation &op, Operation &before) const override { return recomputeX86Flags(op, before); }
  Value *prepareFlags(Value &flags) const override { return prepareX86FlagRematerialization(flags); }
  void getCommutations(const Operation &op, SmallVectorImpl<std::pair<unsigned, unsigned>> &swaps) const override {
    getX86Commutations(op, swaps);
  }
  // A copy of the operand that op overwrites and op become one lea.
  bool hasSeparateResult(const Operation &op) const override;
  void finishSchedule(MIFunction &f, const Liveness &live) const override { unfoldX86TiedReads(f, live); }
};
} // namespace lamvil::mir
