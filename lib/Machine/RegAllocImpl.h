//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The state of register allocation, shared by the files that implement it.
//
// Locations are keyed by the value a function had before allocation: a copy,
// a reload or an argument that allocation adds stands in for one of those,
// its origin, and liveness and spill slots only know origins.
//
//===----------------------------------------------------------------------===//

#pragma once

#include "Machine/IdMap.h"
#include "Machine/RegAlloc.h"
#include "Machine/RegAllocParts.h"
#include <cmath>
#include <limits>
#include <optional>

namespace lamvil::mir {
using RegMap = SmallScanMap<Value *, unsigned>;

constexpr double infinity = std::numeric_limits<double>::infinity();
// Successors from which a block counts as a dispatch.
constexpr unsigned dispatch_successors = 8;

// Where values are at a block boundary: the register of each, the value that
// holds its bits there, and whether its stack slot is valid.
struct AllocState {
  RegMap reg_of;
  SortedValueSet in_memory;
  SmallScanMap<Value *, Value *> current;

  Value *representative(Value *v) const {
    auto it = current.find(v);
    return it == current.end() ? v : it->second;
  }
  unsigned getRegister(Value *v) const {
    auto it = reg_of.find(v);
    return it == reg_of.end() ? 0 : it->second;
  }
};

// The states of the blocks, by number.
class BlockStates {
  std::vector<std::unique_ptr<AllocState>> states;
  unsigned count = 0;

public:
  // Null for a block that has none yet.
  AllocState *get(const Block &b) const { return b.number < states.size() ? states[b.number].get() : nullptr; }
  AllocState &set(const Block &b, AllocState state) {
    if (b.number >= states.size())
      states.resize(b.getFunction().getNumBlockNumbers());
    count += !states[b.number];
    states[b.number] = std::make_unique<AllocState>(std::move(state));
    return *states[b.number];
  }
  unsigned size() const { return count; }
};

// Which blocks read each value, by the position of the block in a LoopTree.
class BlockReads {
  std::vector<unsigned> begin, positions;

public:
  // Reads holds the values with the positions that read them, ascending.
  BlockReads() = default;
  BlockReads(unsigned num_values, ArrayRef<std::pair<const Value *, unsigned>> reads);
  // Whether a block of l reads v.
  bool isReadIn(const Value &v, const Loop &l) const;
};

// Where a value left its register: the operation a store of it would follow,
// null for the top of the block, and the value that still names the register
// there.
struct SpillPoint {
  Block *b;
  Operation *after;
  Value *v;

  Operation &getInsertionPoint() const;
};

// The first operation of b with a scheduled position.
Operation &topOf(Block &b);
// The position of op in its block.
unsigned indexOf(const Operation &op);
bool isRematerializable(const Value *v);

// One value that has to arrive on the other side of an edge: Source in the
// source block, target in the destination, and the edge operand to repoint
// at what ends up in the target's register, if there is one.
struct Transfer {
  Value *source;
  Value *target;
  Operand *edge_operand = nullptr;
};

struct Allocator;

// What a loop entry may still admit, per pressure bank: the registers left
// beside the demand of the loop.
struct LoopEntryBudget {
  std::vector<int> remaining;

  bool fits(Allocator &a, ArrayRef<unsigned> banks, const FlowCursor &next_uses, Value *v) const;
  void consume(ArrayRef<unsigned> banks);
};

// The view while walking one block.
struct RegAllocState {
  Allocator &ctx;
  Block &b;
  RegUnits assigned_units;
  FlowCursor next_uses;
  Value *reg_unit2_value[max_registers] = {};
  RegMap reg_of;
  SmallScanMap<Value *, Value *> current;
  SortedValueSet in_memory;
  bool instructions_inserted = false;
  DenseMap<Value *, std::pair<unsigned, double>> tied_preferences;
  // Source and position in front of the first local preservation move of a
  // value, for the store if it later needs one.
  DenseMap<Value *, SpillPoint> preservation_points;

  RegAllocState(Allocator &ctx, Block &b, const RegUnits &assigned_units, const FlowCursor &next_uses)
      : ctx(ctx), b(b), assigned_units(assigned_units), next_uses(next_uses) {}
  unsigned getRegister(Value *v) const {
    auto it = reg_of.find(v);
    return it == reg_of.end() ? 0 : it->second;
  }
};

struct Allocator {
  MIFunction &f;
  const CFGInfo &cfg;
  RegAllocTarget &target;
  ArrayRef<Block *> reverse_post_order;
  const DomTree &dominators;
  const LoopTree &loops;
  const BranchProbabilities &probabilities;
  const BlockFrequencies &frequencies;
  std::unique_ptr<Liveness> live;
  std::unique_ptr<FlowInfo> flow;
  RegUnits unallocatable_units;
  SmallVector<unsigned, 2> unallocatable_modeled;

  DenseMap<Value *, MapVector<const Loop *, double>> loop_rematerialization;
  // The reads as they were before the walk; empty without loops.
  BlockReads reads_before;
  // The units some operation of each loop overwrites, by number.
  std::vector<RegUnits> loop_clobbers;
  // The same of each block.
  std::vector<RegUnits> block_clobbers;
  // Scratch space of markLastUses().
  IdSet seen_below;
  // One slot per value the function had before allocation.
  MapVector<Value *, StackObject *> spill_infos;
  // Values that an argument connects and that do not interfere share a slot.
  // Null for one that shares no slot.
  IdMap<Value *> spill_leader;
  DenseMap<Value *, std::vector<Value *>> spill_groups;
  // Where each value left its register, in allocation order.
  MapVector<Value *, std::vector<SpillPoint>> spill_points;
  MapVector<Value *, StackObject *> local_reloads;
  // The value that each value allocation made stands in for, and per value
  // those that stand in for it.
  IdMap<Value *> origins;
  DenseMap<Value *, SmallVector<Value *, 2>> stand_ins;
  BlockStates entry_states;
  BlockStates exit_states;
  // allocatedHeaderPreferences() with onward, per argument, and the number of
  // entry states it was computed from.
  DenseMap<Value *, std::pair<unsigned, SmallVector<FlowHint, 2>>> onward_preferences;
  // What feeds a block argument that went to memory, per edge.
  MapVector<BlockEdge *, std::vector<Transfer>> pending_transfers;
  std::vector<Value *> demoted_arguments;
  // Values a boundary turned out of their register: stored at the definition.
  IdSet displaced;
  MapVector<Value *, std::vector<SpillPoint>> displaced_edges;
  // The position of each value in the function, to break ties by.
  IdMap<unsigned> value_order;
  // Per block, the arguments that name the values living through it at its
  // entry.
  std::vector<SmallScanMap<Value *, Value *>> boundary_parameters;
  // The peak demand of each loop per pressure bank, nested loops included;
  // empty where it is not known.
  std::vector<SmallVector<unsigned, 2>> loop_pressure;
  // Header arguments that stand in for a value throughout a loop.
  MapVector<Value *, CarriedValue> carried;
  // Arguments whose slot is filled by what comes in.
  IdSet filled_on_entry;
  DenseMap<Block *, DenseMap<Value *, double>> dispatch_reads;
  // The calls of each block by position, as they were before the walk, and the
  // reads of each value.
  std::vector<std::vector<unsigned>> calls_of;
  struct Read {
    Block *b;
    unsigned position;
    // Of a reload for this read, in instructions.
    double reload_cost;
  };
  IdMap<SmallVector<Read, 2>> reads;
  // The position of each operation, -1 for one that allocation added.
  IdMap<int> positions;
  // What the reloads of a value from some place on cost, if it is only in
  // memory there or also in a register that the next call clobbers.
  struct FutureReloads {
    double in_memory = 0.0, in_register = 0.0;
  };
  // Per value asked for, those from the entry of each block on.
  DenseMap<Value *, DenseMap<unsigned, FutureReloads>> entry_reloads;
  // The blocks by postorder.
  std::vector<Block *> postorder;
  std::vector<unsigned> postorder_of;
  // The blocks with a call, or with one in a block reachable from them.
  DenseSet<Block *> calls_ahead;

  Allocator(MIFunction &f, const CFGInfo &cfg, RegAllocTarget &target);

  // Null for the operand of an edge that reconciliation has yet to fill.
  Value *origin(Value *v) const {
    Value *original = v ? origins.lookup(v) : nullptr;
    return original ? original : v;
  }
  void standIn(Value *v, Value *original) {
    origins[v] = original;
    stand_ins[original].push_back(v);
  }
  bool isModeled(unsigned reg) const { return is_contained(unallocatable_modeled, reg); }
  RegUnits units(unsigned reg) const { return getUnits(reg); }
  bool clobbered(const RegUnits &units, unsigned reg) const { return units.intersects(getUnits(reg)); }
  bool available(const RegUnits &assigned, unsigned reg) const { return !assigned.intersects(getUnits(reg)); }
  // The innermost loop around b.
  const Loop *getLoop(Block &b) const { return loops.getLoopFor(b); }
  FlowCursor cursor(Block &b) const { return FlowCursor(*flow, b); }
  AllocState *entryState(Block &b) { return entry_states.get(b); }
  // Null while b is not allocated.
  AllocState *exitState(Block &b) { return exit_states.get(b); }
  const RegUnits &loopClobbers(const Loop &l) const { return loop_clobbers[l.number]; }

  void run();

  // By the file that defines them, in the order of their definitions.
  // RegAlloc.cpp
  bool readLater(Value *original, Operation &op);
  void assignRegister(RegAllocState &s, Value *v, unsigned reg);
  unsigned reloadClass(Value *original, unsigned reg_class);
  std::pair<Value *, unsigned> copyIntoClass(RegAllocState &s, Operation &op, ArrayRef<Operand *> operands, Operand &o,
                                             Value *v, unsigned reg, unsigned reg_class, SortedValueSet &pinned,
                                             std::vector<std::pair<Value *, unsigned>> &dying);
  void freeRegister(RegAllocState &s, Value *v, unsigned reg);
  void markLastUses(Block &b);
  // The register of a loop header argument that the block being allocated
  // defines the next value of, and where in the block it does.
  struct CarriedHome {
    Value *next;
    int64_t position;
    RegUnits units;
  };
  SmallVector<CarriedHome, 4> carried_homes;
  void findCarriedHomes(Block &b);
  RegUnits homesTakenOver(RegAllocState &s, Operation &op, Value *result);
  unsigned desiredRegister(RegAllocState &s, Value *result);
  std::pair<unsigned, double> desire(RegAllocState &s, Value *result);
  void inheritTiedPreferences(RegAllocState &s);
  bool tieCoalesces(RegAllocState &s, const Constraint &tied, const RegUnits &tied_avoid_units, unsigned current_reg,
                    unsigned desired_reg, double desired_weight = infinity);
  bool survivorExists(const RegUnits &avoid_units, unsigned reg_class);
  bool outlastsCalls(RegAllocState &s, Value *v);
  RegUnits avoidUnits(RegAllocState &s, Value *v);
  RegUnits tiedChainAvoidUnits(RegAllocState &s, Value *v);
  RegUnits fallbackClobbers(RegAllocState &s, Value *v, unsigned reg_class, const RegUnits &avoid_units);
  RegUnits loopLocalClobbers(RegAllocState &s, const RegUnits &clobbers);
  RegUnits operationClobbers(Operation &op);
  unsigned availableFromClass(const RegUnits &assigned_units, unsigned reg_class,
                              const RegUnits &avoid_units = RegUnits());
  Value *currentValue(RegAllocState &s, Value *v);
  Value *duplicateValue(Operation &before, Value *v, unsigned reg_class = no_class);
  // RegAllocSpill.cpp
  Value *copyValue(RegAllocState &s, Value *v, Operation &before, unsigned reg_class = no_class);
  StackObject *stackObject(Value *v);
  void spillValue(RegAllocState &s, Value *original, Operation &before);
  Value *restoreValue(RegAllocState &s, Value *original, Operation &before, unsigned reg);
  Value *registerOccupant(RegAllocState &s, unsigned reg);
  SmallVector<Value *, 2> registerOccupants(RegAllocState &s, unsigned reg);
  int64_t nextUseDistance(const FlowCursor &next_uses, Value *v);
  bool doomed(RegAllocState &s, Value *v);
  double weight(unsigned number);
  double weight(const Block &b) { return weight(b.number); }
  void collectReads();
  void prepareLoopCosts(const RegisterPressure *pressure);
  bool tiesOtherOperand(const Operand &use, const Loop *l);
  bool readsInPlace(Value *v, const Loop *l);
  bool hasRoom(Value *v, const Loop *l);
  double rematerializationCost(RegAllocState &s, Value *v);
  double spillStoreCost(RegAllocState &s, Value *v);
  unsigned evictRegister(RegAllocState &s, unsigned reg_class, Operation &before, const SortedValueSet &keep,
                         const RegUnits &avoid_units = RegUnits(), int64_t farther_than = -1, const Loop *l = nullptr,
                         double max_cost = HUGE_VAL);
  double clobberWeight(RegAllocState &s, Value *v, unsigned reg);
  double twoPartCost(RegAllocState &s, Value *v, int64_t distance);
  void findCallerValues();
  // Whether v is a value of the caller that waits in its register for the
  // return.
  bool waitsForReturn(const Value *v) const { return caller_values.contains(v); }
  bool paysForCallerValue(RegAllocState &s, Value *waiting, double cost);
  uint64_t saveOf(const Value *v) const { return uint64_t(1) << target.getSave(v->type.reg); }
  // Whether v is a value of the caller that the function saves already, or
  // that it saves with the same instruction as another one.
  bool isSavedForFree(Value *v) const { return waitsForReturn(v) && saves & saveOf(v); }
  double callerValueCost(RegAllocState &s, Value *v);
  void noteCallerValueSpill(Block &b, Value *v);
  void noteFrameUse(Block &b);
  Block &aboveLoops(Block &b);
  // What the function has spent on turning out other values since a caller's
  // value was last turned out.
  double spent_beside_caller = 0.0;
  DenseSet<const Value *> caller_values;
  // The instructions that save the caller's values that were turned out, a bit for each, and the block that dominates
  // each place where one was.
  uint64_t saves = 0;
  Block *save_region = nullptr;
  // The block being allocated.
  Block *current_block = nullptr;
  unsigned takeRegister(RegAllocState &s, unsigned reg_class, Operation &before, const SortedValueSet &keep,
                        const RegUnits &avoid_units = RegUnits(), int64_t distance = 0, const Loop *l = nullptr,
                        Value *placed = nullptr);
  double spillRestoreCost(RegAllocState &s, Value *v);
  bool tryPreserve(RegAllocState &s, Value *original, Operation &before, unsigned preferred = 0,
                   unsigned reg_class = no_class);
  unsigned exchangeEntryValue(RegAllocState &s, Operation &before, unsigned reg_class, const RegUnits &forbidden,
                              double benefit);
  double laterReloads(RegAllocState &s, Value *v, Operation &op);
  double reloadsBehindCalls(Block &b, Value *v, unsigned position, const DenseMap<unsigned, FutureReloads> &entries);
  double successorReloads(Block &b, bool in_register, const DenseMap<unsigned, FutureReloads> &entries);
  const DenseMap<unsigned, FutureReloads> &entryReloads(Value *v);
  void findCalls();
  void displaceRegister(RegAllocState &s, unsigned reg, Operation &before);
  void maybeFreeUnusedValue(RegAllocState &s, Value *v);
  void spillAcrossCall(RegAllocState &s, Operation &op);
  std::pair<Value *, unsigned> remapOperand(RegAllocState &s, Operand &o);
  // RegAllocOperation.cpp
  void pinFixedAndTied(RegAllocState &s, Operation &op, unsigned num_constraints, SortedValueSet &pinned);
  void placeArbitraryTie(RegAllocState &s, Operation &op, Value *result, SortedValueSet &pinned);
  std::vector<std::pair<Value *, unsigned>> resolveOperands(RegAllocState &s, Operation &op, unsigned num_constraints,
                                                            SortedValueSet &pinned);
  bool carriedBack(RegAllocState &s, Value *result, Value *dying);
  bool isReadBehind(RegAllocState &s, Value *v, Operation &op);
  bool moveHome(RegAllocState &s, Operation &op, Value *carried, BlockEdge &edge, AllocState &boundary,
                unsigned max_depth);
  bool moveCarriedValue(RegAllocState &s, Operation &op, Value *result, unsigned reg);
  void claimDesired(RegAllocState &s, Operation &op, Value *result, unsigned reg, const SortedValueSet &pinned,
                    bool operands_read = false);
  void assignResults(RegAllocState &s, Operation &op, ArrayRef<Value *> results, SortedValueSet &pinned,
                     ArrayRef<std::pair<Value *, unsigned>> vacated);
  void allocateOperation(RegAllocState &s, Operation &op);
  // RegAllocEdges.cpp
  void emitStore(Operation &at, Value *v, Value *target_value);
  Value *emitRestore(Operation &at, Value *source, unsigned reg);
  void setRegister(Value *v, unsigned reg);
  Value *emitMove(Operation &at, Value *v, unsigned reg);
  void reconcileEdge(AllocState &source, AllocState &target_state, ArrayRef<Transfer> transfers, Operation &at,
                     const RegUnits &reserved = RegUnits());
  bool tracked(const Value *v);
  SmallVector<Value *, 8> blockArguments(Block &b);
  SmallVector<Transfer, 16> edgeTransfers(BlockEdge &edge);
  void reconcileFrom(BlockEdge &edge);
  void demoteArgument(Block &b, Value *argument);
  BlockEdge &joinModelEdge(Block &b, ArrayRef<Value *> live_ins);
  // RegAllocEntry.cpp
  RegUnits assignedUnits(const AllocState &state);
  Value *leaderOf(Value *v);
  AllocState computeEntryState(Block &b, const FlowCursor &next_uses);
  bool lostBeforeUse(Block &b, Value *v, unsigned reg, const FlowSummary &ahead);
  bool recreatesBehindJoin(Block &b, Value *v, unsigned reg, const FlowSummary &ahead);
  RegUnits loopEntryClobbers(Block &b, const RegUnits &clobbers);
  std::tuple<int64_t, bool, unsigned> loopEntryPriority(const FlowCursor &next_uses, const RegUnits &assigned,
                                                        Value *v);
  MapVector<Value *, RegUnits> loopEntryLocations(Block &b, ArrayRef<Value *> entries, const FlowCursor &next_uses);
  LoopEntryBudget loopEntryBudgets(Block &b, ArrayRef<Value *> entries);
  // RegAllocLoops.cpp
  SmallScanMap<unsigned, double> incomingRegisters(Block &b, Value *v);
  RegUnits incomingUnits(Block &b, Value *v);
  unsigned incomingHome(Block &b, Value *v);
  const DenseMap<Value *, double> &dispatchReads(Block &b);
  bool rarelyReadAfterDispatch(Block &b, AllocState &state, Value *v);
  void placeLoopLiveIn(Block &b, AllocState &state, Value *v, const FlowCursor &next_uses, LoopEntryBudget &budgets,
                       const RegUnits &reserved_units, const RegUnits &reserved_homes);
  bool slotServesLoop(AllocState &state, Value *v, Value *source, const Loop *l, unsigned reg);
  unsigned loopEntryRegister(ArrayRef<unsigned> candidates, const RegUnits &avoid_units,
                             const DenseMap<unsigned, double> &uses, const SmallScanMap<unsigned, double> &incoming,
                             const RegUnits &reserved_units);
  std::optional<std::pair<Value *, unsigned>> displacedLiveIn(AllocState &state, const FlowCursor &next_uses,
                                                              unsigned reg_class, const RegUnits &assigned_units,
                                                              const RegUnits &avoid_units, int64_t distance,
                                                              const RegUnits &preferred_units = RegUnits());
  double argumentMemoryCost(Block &b, Value *argument, const FlowCursor &next_uses);
  double dormantEvictionCost(Block &b, AllocState &state, const FlowCursor &next_uses, Value *v);
  void exchangeLoopEntryRegisters(Block &b, AllocState &state, const FlowCursor &next_uses);
  unsigned exchangeDormantLiveIn(Block &b, AllocState &state, const FlowCursor &next_uses, Value *argument,
                                 unsigned reg_class, const RegUnits &assigned_units);
  void yieldRegister(AllocState &state, Value *v);
  std::pair<RegUnits, SmallVector<FlowHint, 4>> carriedPreferences(Block &b, Value *argument);
  double edgeWeight(BlockEdge &edge);
  bool isBackEdge(BlockEdge &edge);
  SmallVector<std::pair<unsigned, double>, 2> headerRegisters(Value *argument);
  SmallVector<FlowHint, 2> allocatedHeaderPreferences(Value *argument, bool onward = false);
  unsigned argumentRegister(Block &b, Value *argument, const RegUnits &assigned_units,
                            const RegUnits &reserved_units = RegUnits());
  bool storedOnSomeEdge(Block &b, Value *argument);
  // RegAllocBlock.cpp
  Operation &foldReload(RegAllocState &s, Operation &op);
  void commuteReload(const Commutation &swap, Operation &op);
  Operation *foldOperandReload(RegAllocState &s, Operation &op, unsigned index);
  SmallVector<unsigned, 16> registersLivingOn(RegAllocState &s, Operation &op);
  void allocateBlock(RegAllocState &s, Block &b);
  void seedState(RegAllocState &s, AllocState &entry);
  Operation &afterDefinition(Value *v);
  struct StorePlace {
    Operation *at;
    double weight;
    Value *v;
  };
  std::optional<StorePlace> dominatingTop(Value *v, ArrayRef<SpillPoint> needs);
  std::vector<SpillPoint> firstNeeds(ArrayRef<SpillPoint> needs);
  void emitDeferredSpills();
  bool pointAvailable(Value *v, const SpillPoint &point);
  AllocState snapshot(const RegAllocState &s);
  void foldAllocatedReloads();
  bool foldAllocatedConstants();
  void coalesceSpillSlots();
  void computeValueOrder();
  void simplifyBoundaryParameters();
  void sinkRecreations();
  void sinkRecreations(const Loop &l, Value *v, Value *argument);
  // RegAllocFinish.cpp
  void coalesceHeaderRegisters(RegAllocState &s, Block &b);
};
} // namespace lamvil::mir
