//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// What register allocation of a scheduled function looks ahead with: for each
// value at each point, how far its next use is, which registers its later
// uses want and which are overwritten on the way. The lookahead is built
// before allocation changes the function and is asked by the original
// operations, so that what allocation inserts does not move its positions.
//
//===----------------------------------------------------------------------===//

#pragma once

#include "Machine/Analysis.h"
#include "Machine/IdMap.h"
#include "Machine/Passes.h"
#include <deque>
#include <memory>

namespace lamvil::mir {
// A register a later use wants a value in, how far that use is and how often
// it runs.
struct FlowHint {
  unsigned reg;
  int64_t distance;
  double weight;
  bool operator==(const FlowHint &rhs) const {
    return reg == rhs.reg && distance == rhs.distance && weight == rhs.weight;
  }
};

// Hints at positions of a block, read as distances from a place in it: at most
// one per register, in the order of the registers.
class FlowHints {
  const FlowHint *data = nullptr;
  unsigned num_hints = 0;
  // Read instead of the register of the hint, unless it is 0.
  unsigned reg = 0;
  int64_t shift = 0;

public:
  class iterator {
    const FlowHint *h;
    int64_t shift;
    unsigned reg;

  public:
    using iterator_category = std::input_iterator_tag;
    using value_type = FlowHint;
    using difference_type = ptrdiff_t;
    using pointer = const FlowHint *;
    using reference = FlowHint;
    iterator(const FlowHint *h, int64_t shift, unsigned reg) : h(h), shift(shift), reg(reg) {}
    inline FlowHint operator*() const;
    iterator &operator++() {
      ++h;
      return *this;
    }
    iterator operator++(int) { return iterator(h++, shift, reg); }
    bool operator==(const iterator &rhs) const { return h == rhs.h; }
    bool operator!=(const iterator &rhs) const { return h != rhs.h; }
  };
  FlowHints() = default;
  FlowHints(const FlowHint *data, unsigned num_hints, int64_t shift) : data(data), num_hints(num_hints), shift(shift) {}
  iterator begin() const { return iterator(data, shift, reg); }
  iterator end() const { return iterator(data + num_hints, shift, reg); }
  bool empty() const { return num_hints == 0; }
  unsigned size() const { return num_hints; }
  // The same hints from a place n positions further up.
  FlowHints shifted(int64_t n) const { return FlowHints(data, num_hints, shift + n); }
  // At most one hint, for r.
  FlowHints forRegister(unsigned r) const {
    assert(num_hints <= 1);
    FlowHints result = *this;
    result.reg = r;
    return result;
  }
  bool operator==(const FlowHints &rhs) const {
    return num_hints == rhs.num_hints &&
           ((data == rhs.data && shift == rhs.shift) || std::equal(begin(), end(), rhs.begin()));
  }
};

// What lies ahead of a value. Distances count four positions an instruction:
// the conflicts of its fixed inputs, its reads, its writes, its definitions.
// The sets belong to the FlowInfo.
struct FlowSummary {
  static constexpr int64_t never = int64_t(4) << 30;
  // To the next read by an instruction, and to the next edge that passes the
  // value to a block argument.
  int64_t next_use;
  int64_t transfer;
  // How often the hottest next use runs.
  double use_weight;
  // The units written during this life in a register, on some path.
  const RegUnits &may_clobber;
  // The same, continued through block arguments: a preference only.
  const RegUnits &affinity_clobbers;
  // The units written in this block before the next use.
  const RegUnits &local_before_use;
  FlowHints hints;

  // The distance in instructions.
  int64_t getDistance() const { return next_use / 4; }
};

inline FlowHint FlowHints::iterator::operator*() const {
  return {reg ? reg : h->reg, std::min(h->distance + shift, FlowSummary::never), h->weight};
}

// The lookahead of a whole function. Within a block it is kept by position
// instead of distance, so that what lies ahead of a value changes at the
// events of that value only: where it is read or defined, or where units it
// could be in are written. Sets of units are shared by number.
class FlowInfo {
public:
  // What leaving a loop adds to a distance, in instructions.
  static constexpr int64_t loop_exit_penalty = int64_t(1) << 20;

private:
  // Sets of register units, each once, numbered from 0, the empty one.
  class UnitSets {
    std::deque<RegUnits> sets;
    DenseMap<uint64_t, unsigned> numbers;
    DenseMap<std::pair<unsigned, unsigned>, unsigned> unions;
    unsigned findUnion(unsigned a, unsigned b);

  public:
    UnitSets() : sets(1) { numbers[0] = 0; }
    const RegUnits &operator[](unsigned number) const { return sets[number]; }
    unsigned get(const RegUnits &units);
    unsigned unite(unsigned a, unsigned b) { return a == b || !b ? a : !a ? b : findUnion(a, b); }
  };

  // What lies ahead of a value from some place in a block, by the positions of
  // that block and the numbers of the sets.
  struct Ahead {
    int64_t next_use = FlowSummary::never;
    int64_t transfer = FlowSummary::never;
    double use_weight = 0;
    FlowHints hints;
    unsigned may_clobber = 0;
    unsigned affinity = 0;
    unsigned local = 0;
  };
  struct Event {
    enum KindTy : uint8_t { Define, Use, Clobber };
    unsigned slot;
    int32_t position;
    KindTy kind;
    // The set that a clobber writes.
    unsigned units;
    // The register a read needs the value in, 0 for none.
    unsigned fixed;
    // The slot of the result a read is tied to, or -1.
    int tied;
  };
  // A value in a block that it lives in.
  static constexpr int not_pending = -2;
  struct Slot {
    const Value *v;
    // At the end of the block. Reached says whether an edge leads on.
    Ahead exit;
    bool reached = false;
    bool defined = false;
    // What the block does to the value: its first read, the union of what is
    // written during its life, and whether the hints change on the way.
    bool changes_hints = false;
    int32_t first_use = -1;
    unsigned clobbered = 0;
    // The value whose operand is tied to this one, or -1.
    int tied_source = -1;
    // The next slot to look at in the block, while this one is to be.
    int next_pending = not_pending;
    // Its place in slot_refs.
    unsigned ref = 0;
    // The hints at the definition.
    FlowHints at_definition;
    // Its events, last first, in event_lists.
    unsigned events_begin = 0, events_end = 0;
    // What is ahead in front of each event, in ascending order, in records.
    unsigned records_begin = 0, records_end = 0;
  };
  struct Record {
    int64_t position;
    Ahead a;
  };
  struct BlockInfo {
    const Block *b = nullptr;
    // Its place among the blocks collected.
    unsigned order = 0;
    int64_t end = 0;
    unsigned slots_begin = 0, slots_end = 0;
    unsigned events_begin = 0, events_end = 0;
  };

  const LoopTree &loops;
  const BlockFrequencies &frequencies;
  UnitSets sets;
  Arena hint_alloc;
  // The registers each value may be in.
  IdMap<RegUnits> domains;
  IdMap<int32_t> positions;
  // By block number.
  std::vector<BlockInfo> blocks;
  std::vector<Slot> slots;
  std::vector<Event> events;
  // Per block, the events of each of its slots together.
  std::vector<unsigned> event_lists;
  std::vector<Record> records;
  // The slots of each value, in the order in which the blocks were collected.
  struct SlotRef {
    unsigned block;
    unsigned slot;
  };
  std::vector<SlotRef> slot_refs;
  std::vector<Slice> refs_of;

  class Collector;
  // An edge into the block that the solver looks at.
  struct EdgeIn;
  FlowHints mergeHints(FlowHints a, FlowHints b);
  FlowHints mergeHint(FlowHints hints, FlowHint fresh);
  FlowHints dropHints(FlowHints hints, unsigned units);
  void solve(ArrayRef<Block *> reverse_post_order);
  Ahead front(Slot &s, double weight, int &source);
  bool mergeExit(Slot &s, const Ahead &a);
  template <class Fn>
  void propagate(const Block &b, ArrayRef<EdgeIn> edges, const Slot &s, const Ahead &front, Fn changed);
  void record(const BlockInfo &info);
  int findSlot(const Block &b, const Value &v) const;
  int findSlotNear(const Slot &s, const EdgeIn &in) const;
  int64_t getPenalty(const Block &source, const Block &target) const;
  FlowSummary summarize(const Ahead &a, int64_t position) const;

public:
  // copy_class says which registers a copy of a value in a fixed register may
  // use: the value has to see the clobbers of all of them.
  FlowInfo(const MIFunction &f, const Liveness &live, const CFGInfo &cfg,
           function_ref<unsigned(const Value &)> copy_class);
  // The frequency of a block, bounded, as the weight of what runs in it.
  double getWeight(const Block &b) const;
  double getFrequency(const Block &b) const { return frequencies.get(b); }
  // Where the operation was when the lookahead was built; -1 for a later one.
  int64_t getPosition(const Operation &op) const { return positions.lookup(&op); }
  int64_t getEnd(const Block &b) const { return blocks[b.number].end; }
  // From position in b on.
  FlowSummary lookahead(const Block &b, int64_t position, const Value &v) const;
};

// A place in a block to look ahead from. It moves by the operations the
// function had when the lookahead was built.
class FlowCursor {
  const FlowInfo *flow;
  const Block *b;
  int64_t position = 0;

public:
  FlowCursor(const FlowInfo &flow, const Block &b) : flow(&flow), b(&b) {}
  void move(const Operation &op) {
    if (int64_t fresh = flow->getPosition(op); fresh >= 0)
      position = fresh;
  }
  // Go from the operation moved to past its reads, to its clobbers.
  void passReads() { position += 2; }
  FlowSummary lookahead(const Value &v) const { return flow->lookahead(*b, position, v); }
  // Positions from here to the end of the block.
  int64_t getDistanceToEnd() const { return flow->getEnd(*b) - position; }
  const Block &getBlock() const { return *b; }
};

// One swap of two operands that an operation allows.
struct Commutation {
  unsigned index0, index1;
  // Swapping the operands is all it takes: doing it twice restores the
  // operation.
  bool plain = true;
  bool operator==(const Commutation &rhs) const { return index0 == rhs.index0 && index1 == rhs.index1; }
};

// What an operation that allocation inserted does with values: moves between
// registers, a store into a slot or a load from one.
struct ValueTransfer {
  enum KindTy : uint8_t { Move, SlotStore, SlotConstant, SlotLoad };
  KindTy kind = Move;
  // The low bits moved, 0 for all.
  unsigned bits = 0;
  StackObject *slot = nullptr;
  // Operand and result of each move; for a store only the operand, for a load
  // only the result, in the first entry.
  SmallVector<std::pair<unsigned, unsigned>, 2> moves;
  uint64_t constant = 0;
};

// What register allocation asks of a target. The operations a hook makes go
// in front of the one it is given.
// What a load from constant memory reads: a symbol or the incoming slot of an
// argument, the offset and the bytes, 0 for a slot.
struct ConstantKey {
  ConstantAddress::SymbolKindTy kind = ConstantAddress::NoSymbol;
  uint32_t symbol = 0;
  const StackObject *slot = nullptr;
  int64_t offset = 0;
  unsigned size = 0;
  bool operator<(const ConstantKey &rhs) const {
    return std::tie(kind, symbol, slot, offset, size) < std::tie(rhs.kind, rhs.symbol, rhs.slot, rhs.offset, rhs.size);
  }
};

// Where an operation that replaced another reads an operand of that one: its
// own operand index, the low bits bits (0 for all) of a spill slot, constant
// memory, or nowhere.
struct OperandSource {
  enum KindTy : uint8_t { None, Operand, SlotRead, ConstantRead };
  KindTy kind = None;
  unsigned index = 0;
  unsigned bits = 0;
  StackObject *slot = nullptr;
  ConstantKey key;
};

class RegAllocTarget {
public:
  virtual ~RegAllocTarget();

  // The units of the registers that are never allocated, and those among
  // them that the function still has values in, such as the stack pointer.
  RegUnits unallocatable;
  SmallVector<unsigned, 2> unallocatable_modeled;
  // Banks to measure the demand of a loop in.
  std::vector<PressureBank> pressure_banks;
  // A copy of v for a register of Class, or of the class of v with NoClass.
  virtual Value &makeCopy(Operation &before, Value &v, unsigned reg_class) = 0;
  // Recreate the rematerializable v without writing the other results of its
  // definition.
  virtual Value &rematerialize(Operation &before, Value &v) = 0;
  // The swaps op allows, the most natural first.
  virtual void getCommutations(const Operation &op, SmallVectorImpl<Commutation> &swaps) = 0;
  // Swap the two operands, with what the instruction needs changed for it.
  virtual void commute(Operation &op, const Commutation &swap);
  virtual StackObject &makeSpillSlot(const Value &v) = 0;
  // Store v into Slot; the state the store defines.
  virtual Value &spill(Operation &before, Value &v, StackObject &slot) = 0;
  virtual Value &reload(Operation &before, StackObject &slot) = 0;
  // Store the rematerializable v without a register, as an immediate; false
  // and no change where there is no such store.
  virtual bool spillConstant(Operation &before, Value &v, StackObject &slot) = 0;
  // Exchange the registers of two values: First comes out in the register of
  // second and the other way round, as new values in that order. False where
  // there is no swap for them.
  virtual bool swap(Operation &before, Value &first, Value &second, std::pair<Value *, Value *> &swapped) = 0;
  // Read operand index of op from Slot instead of a register: the memory
  // form, which has replaced op, with the new index of each other operand in
  // moved; null and no change where there is none. Dying are the operands
  // whose values op reads last, living_on the registers that hold a value
  // beyond it, which a memory form must not overwrite.
  virtual Operation *foldReload(Operation &op, unsigned index, StackObject &slot, ArrayRef<unsigned> dying,
                                ArrayRef<unsigned> living_on, DenseMap<unsigned, unsigned> &moved) = 0;
  // Whether foldReload() has a memory form, without building it.
  virtual bool foldsReload(const Operation &op, unsigned index) = 0;
  // As foldReload(), reading from where the definition of the
  // rematerializable constant reads it, such as the constant pool.
  virtual Operation *foldConstant(Operation &op, unsigned index, Value &constant,
                                  DenseMap<unsigned, unsigned> &moved) = 0;
  virtual bool isConstantPoolLoad(const Operation &op) = 0;
  // What an operation that the hooks above inserted does with values; false
  // for any other.
  virtual bool classify(const Operation &op, ValueTransfer &transfer) = 0;
  // What recreating the rematerializable v costs; a copy that the processor
  // executes costs 1.
  virtual double getRecreationCost(const Value &v) = 0;
  // The number, below 64, of the instruction that saves the register, which calls preserve.
  virtual unsigned getSave(unsigned reg) { return reg; }
  // The registers a copy of v may use; NoClass if it cannot be copied. A
  // value in a fixed register is not bound to it.
  virtual unsigned getCopyClass(const Value &v) = 0;
  // The class that the opcode defining v declares for it.
  virtual unsigned getWrittenClass(const Value &v) = 0;
  // The type of a value that allocation adds to hold v in Class: of the same
  // bits, if v is only a subregister.
  virtual Constraint getStandInType(const Value &v, unsigned reg_class);

  // What ValueFlowCheck asks beyond classify() and getCommutations().
  // Where op, which took the results of an operation named original, such as
  // a memory form reading a spill slot, may read each operand of that one:
  // one list per possibility.
  virtual void getReplacementOperands(const OperationName &original, const Operation &op,
                                      std::vector<std::vector<OperandSource>> &mappings) = 0;
  // The other opcodes whose register results an inserted op recreates.
  virtual void getRecreated(const Operation &op, SmallVectorImpl<const OperationName *> &names) = 0;
  // How many low bits of its register v is, and how many operand index of
  // op reads; 0 for all of them.
  virtual unsigned getValueBits(const Value &v) = 0;
  // How many of them a move, spill or reload has to carry for the register of v
  // to be as it was, whether they are bits of v or not; where v is no
  // subregister, for the bits of v to be. 0 for all.
  virtual unsigned getMovedBits(const Value &v) { return getValueBits(v); }
  virtual unsigned getOperandBits(const Operation &op, unsigned index) = 0;
  // What op, without register operands, loads whole from constant memory.
  virtual bool getConstantRead(const Operation &op, ConstantKey &key) = 0;
  // The whole register that op, without register operands, sets to an
  // integer, as an unsigned number.
  virtual bool getRegisterConstant(const Operation &op, uint64_t &constant) = 0;
};

// Proves that allocation kept the value flow of a function: that every
// register operand and every argument of a block still receives the value it
// referred to, however it travelled through copies, exchanges, spill slots,
// rematerializations and added or removed block arguments. It reads only the
// function, so it checks any allocator that keeps the identity of the
// operations, blocks and edges it found. Register assignments and lifetimes
// are the verifier's.
class ValueFlowCheck {
public:
  struct Snapshot;

private:
  MIFunction &f;
  RegAllocTarget &target;
  std::unique_ptr<Snapshot> before;

public:
  // Record the value flow of f; call before allocation.
  ValueFlowCheck(MIFunction &f, RegAllocTarget &target);
  ~ValueFlowCheck();
  // One message per read that finds another value; call after allocation.
  // Values are named as f printed before allocation, added ones as it prints
  // now, with a prime.
  std::vector<std::string> check();
};

// Have the entry of f take, and its exit take back, the caller's value of each
// of registers that is not an argument or a result, so that allocation knows
// what it costs to use one.
void addCallerValues(MIFunction &f, ArrayRef<PhysReg> registers);
// Copy v, allocated, into reg in front of before.
using CopyIntoRegister = function_ref<Value &(Operation &before, Value &v, unsigned reg)>;
// Take out of the allocated f the caller's values, which are the arguments of
// the entry from num_arguments on, with the code that keeps them. False if
// something else reads one, which is not to happen.
bool removeCallerValues(MIFunction &f, unsigned num_arguments, RegAllocTarget &target, CopyIntoRegister copy);

// Give every register value of the scheduled f a register, with the copies,
// spills and reloads that takes. Critical edges have to be split and the
// lives of unspillable values repaired.
void allocateRegisters(MIFunction &f, const CFGInfo &cfg, RegAllocTarget &target);
} // namespace lamvil::mir
