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
using RegMap = SmallScanMap<Value *, unsigned, 32>;

constexpr double infinity = std::numeric_limits<double>::infinity();
// Successors from which a block counts as a dispatch.
constexpr unsigned dispatch_successors = 8;

// Where the values are that live into a block, while that is decided: the register of each, and whether its stack slot
// is valid.
struct EntryLocations {
  RegMap reg_of;
  SortedValueSet in_memory;
};

// Where values are at a block boundary: for each in a register, the value that holds its bits there, whose type has the
// register; and those with a valid stack slot.
struct AllocState {
  ScanMapView<Value *, Value *> current;
  ArrayRef<Value *> in_memory;

  bool isInMemory(const Value *v) const { return SortedValueSet::contains(in_memory, v); }
  Value *representative(Value *v) const {
    Value *holder = current.lookup(v);
    return holder ? holder : v;
  }
  unsigned getRegister(Value *v) const {
    Value *holder = current.lookup(v);
    return holder ? holder->type.reg : 0;
  }
};

// The locations of one AllocState by value, for many lookups.
class LocationTable {
  struct Location {
    unsigned stamp = 0;
    unsigned reg = 0;
    bool in_memory = false;
  };
  IdMap<Location> locations;
  unsigned current = 0;

  Location &get(const Value *v) {
    Location &l = locations[v];
    if (l.stamp != current)
      l = {current, 0, false};
    return l;
  }

public:
  void load(const AllocState &state) {
    ++current;
    for (auto &[v, holder] : state.current)
      get(v).reg = holder->type.reg;
    for (const Value *v : state.in_memory)
      get(v).in_memory = true;
  }
  unsigned getRegister(const Value *v) const {
    const Location &l = locations.lookup(v);
    return l.stamp == current ? l.reg : 0;
  }
  bool isInMemory(const Value *v) const {
    const Location &l = locations.lookup(v);
    return l.stamp == current && l.in_memory;
  }
};

// The states of the blocks, by number.
class BlockStates {
  OwnedVec<const AllocState *> states;
  unsigned count = 0;

public:
  void reset(unsigned num_blocks) { states.assign(num_blocks, nullptr); }
  // Null for a block that has none yet.
  const AllocState *get(const Block &b) const { return states[b.number]; }
  void set(const Block &b, const AllocState *state) {
    assert(!states[b.number]);
    states[b.number] = state;
    ++count;
  }
  unsigned size() const { return count; }
};

// Which blocks read each value, by the position of the block in a LoopTree.
class BlockReads {
  OwnedVec<unsigned> begin, positions;

public:
  // Reads holds the values with the positions that read them, ascending.
  BlockReads() = default;
  struct Read {
    const Value *v;
    unsigned position;
  };
  BlockReads(unsigned num_values, ArrayRef<Read> reads);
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
  SmallVector<int, 2> remaining;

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
  // For each value in a register, the one that holds its bits there now. The
  // register is that of its type.
  SmallScanMap<Value *, Value *, 32> current;
  SortedValueSet in_memory;
  bool instructions_inserted = false;
  DenseMap<Value *, std::pair<unsigned, double>> tied_preferences;
  // Source and position in front of the first local preservation move of a
  // value, for the store if it later needs one.
  DenseMap<Value *, SpillPoint> preservation_points;

  RegAllocState(Allocator &ctx, Block &b, const RegUnits &assigned_units, const FlowCursor &next_uses)
      : ctx(ctx), b(b), assigned_units(assigned_units), next_uses(next_uses) {}
  // `v` has to be in a register.
  unsigned getRegister(Value *v) const { return current.find(v)->second->type.reg; }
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
  OwnedVec<RegUnits> loop_clobbers;
  // The same of each block.
  OwnedVec<RegUnits> block_clobbers;
  // Scratch space of markLastUses().
  IdSet seen_below;
  // One slot per value the function had before allocation.
  MapVector<Value *, StackObject *> spill_infos;
  // Values that an argument connects and that do not interfere share a slot.
  // Null for one that shares no slot.
  IdMap<Value *> spill_leader;
  DenseMap<Value *, OwnedVec<Value *>> spill_groups;
  // Where each value left its register, in allocation order.
  MapVector<Value *, OwnedVec<SpillPoint>> spill_points;
  MapVector<Value *, StackObject *> local_reloads;
  // The value that each value allocation made stands in for.
  IdMap<Value *> origins;
  BlockStates entry_states;
  BlockStates exit_states;
  // Scratch space for the states at the two ends of an edge.
  LocationTable source_locations, target_locations;
  // allocatedHeaderPreferences() with onward, per argument, and the number of
  // entry states it was computed from.
  DenseMap<Value *, std::pair<unsigned, SmallVector<FlowHint, 2>>> onward_preferences;
  // What feeds a block argument that went to memory, per edge.
  MapVector<BlockEdge *, OwnedVec<Transfer>> pending_transfers;
  OwnedVec<Value *> demoted_arguments;
  // Values a boundary turned out of their register: stored at the definition.
  IdSet displaced;
  MapVector<Value *, OwnedVec<SpillPoint>> displaced_edges;
  // The position of each value in the function, to break ties by.
  IdMap<unsigned> value_order;
  // Per block, the arguments that name the values living through it at its
  // entry.
  std::vector<SmallScanMap<Value *, Value *, 4>> boundary_parameters;
  // A value that lives through an edge into the register it was in, but under another name.
  struct RestoredValue {
    BlockEdge *edge;
    Value *v, *name;
  };
  OwnedVec<RestoredValue> restored;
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
  std::vector<OwnedVec<unsigned>> calls_of;
  struct Read {
    Block *b;
    unsigned position;
    // Of a reload for this read, in instructions.
    double reload_cost;
  };
  // Those in one block are next to each other, and the blocks are in postorder.
  IdMap<SmallVector<Read, 2>> reads;
  // The edges that pass each value to a block argument, as they were before the walk.
  struct PassedOn {
    const BlockEdge *edge;
    Value *argument;
  };
  IdMap<SmallVector<PassedOn, 1>> passed_on;
  // The position of each operation, -1 for one that allocation added.
  IdMap<int> positions;
  // What the reloads of a value from some place on cost, if it is only in
  // memory there or also in a register that the next call clobbers.
  struct FutureReloads {
    double in_memory = 0.0, in_register = 0.0;
    double at(bool is_in_register) const { return is_in_register ? in_register : in_memory; }
    FutureReloads &operator+=(const FutureReloads &o) {
      in_memory += o.in_memory, in_register += o.in_register;
      return *this;
    }
  };
  // Those from the entry of a block on.
  struct EntryReloads {
    unsigned postorder;
    FutureReloads reloads;
  };
  // Per value asked for, in postorder.
  DenseMap<Value *, OwnedVec<EntryReloads>> entry_reloads;
  // By block number: those of the value for which entryReloads() runs, and of the arguments that the block passes it
  // to.
  OwnedVec<FutureReloads> reloads_of_block, reloads_of_arguments;
  // How often an edge runs for each time that its destination runs.
  struct EdgeShare {
    const BlockEdge *edge;
    double share;
  };
  // Of the edges out of each block: shares[first_share[i]..first_share[i + 1]] for the block postorder[i].
  OwnedVec<EdgeShare> shares;
  OwnedVec<unsigned> first_share;
  // The blocks by postorder.
  OwnedVec<Block *> postorder;
  OwnedVec<unsigned> postorder_of;
  // Whether an edge from a block that is not later in postorder leads there, by block number.
  OwnedVec<bool> is_reentered;
  // The blocks with a call, or with one in a block reachable from them.
  IdSet calls_ahead;

  Allocator(MIFunction &f, const CFGInfo &cfg, RegAllocTarget &target);

  // Null for the operand of an edge that reconciliation has yet to fill.
  Value *origin(Value *v) const {
    Value *original = v ? origins.lookup(v) : nullptr;
    return original ? original : v;
  }
  void standIn(Value *v, Value *original) {
    origins[v] = original;
    f.addTwin(*v, *original);
  }
  bool isModeled(unsigned reg) const { return is_contained(unallocatable_modeled, reg); }
  RegUnits units(unsigned reg) const { return getUnits(reg); }
  bool clobbered(const RegUnits &units, unsigned reg) const { return units.intersects(getUnits(reg)); }
  bool available(const RegUnits &assigned, unsigned reg) const { return !assigned.intersects(getUnits(reg)); }
  // The innermost loop around b.
  const Loop *getLoop(Block &b) const { return loops.getLoopFor(b); }
  FlowCursor cursor(Block &b) const { return FlowCursor(*flow, b); }
  const AllocState *entryState(Block &b) { return entry_states.get(b); }
  // Null while b is not allocated.
  const AllocState *exitState(Block &b) { return exit_states.get(b); }
  const RegUnits &loopClobbers(const Loop &l) const { return loop_clobbers[l.number]; }

  void run(ArrayRef<PhysReg> callee_saved);

  // By the file that defines them, in the order of their definitions.
  // RegAlloc.cpp
  bool readLater(Value *original, Operation &op);
  void assignRegister(RegAllocState &s, Value *v, unsigned reg);
  unsigned reloadClass(Value *original, unsigned reg_class);
  std::pair<Value *, unsigned> copyIntoClass(RegAllocState &s, Operation &op, ArrayRef<Operand *> operands, Operand &o,
                                             Value *v, unsigned reg, unsigned reg_class, SortedValueSet &pinned,
                                             SmallVector<std::pair<Value *, unsigned>, 4> &dying,
                                             const RegUnits &avoid_units = RegUnits());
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
  double weight(unsigned number) { return std::min(frequencies.get(number), 1000000.0); }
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
  void findUnsaved(ArrayRef<PhysReg> callee_saved);
  uint64_t saveOf(unsigned reg) const { return uint64_t(1) << target.getSave(reg); }
  double saveCost(Block &b, unsigned reg);
  struct Unsaved {
    unsigned reg = 0;
    double cost = HUGE_VAL;
  };
  Unsaved cheapestUnsaved(Block &b, unsigned reg_class, const RegUnits &avoid_units);
  void save(Block &b, unsigned reg);
  unsigned saveHere(RegAllocState &s, unsigned reg);
  bool paysForSave(Block &b, unsigned reg, double cost);
  void noteFrameUse(Block &b);
  Block &aboveLoops(Block &b);
  // The callee-saved registers that the function does not save so far. Their units are also in unallocatable_units: to
  // take one costs its store and its reload, once, and then it is free everywhere.
  RegUnits unsaved;
  // The registers that were unsaved at first, in the order of preference.
  SmallVector<PhysReg, 18> callee_saved;
  // What the function has spent on turning out values since it last took an unsaved register.
  double spent_beside_saves = 0.0;
  // The factor of saveCost(), set by findUnsaved().
  double save_price = 1.0;
  // The instructions that save registers, a bit for each, and the block that dominates each place where one was taken
  // or the frame is used. Null without callee-saved registers.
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
  unsigned takeUnsaved(RegAllocState &s, unsigned reg_class, const RegUnits &forbidden,
                       function_ref<double()> get_benefit);
  double laterReloads(RegAllocState &s, Value *v, Operation &op);
  static ArrayRef<Read> readsIn(const Block &b, const Read *first, const Read *end);
  template <class Entry>
  double reloadsBehindCalls(Block &b, ArrayRef<Read> reads_in_b, unsigned position, FutureReloads of_arguments,
                            Entry entry);
  template <class Entry> FutureReloads successorReloads(const Block &b, Entry entry);
  ArrayRef<EdgeShare> sharesOf(const Block &b) const;
  FutureReloads argumentReloads(const PassedOn &p);
  FutureReloads lookupReloads(ArrayRef<EntryReloads> entries, const Block &b) const;
  ArrayRef<EntryReloads> entryReloads(Value *v, unsigned depth = 0);
  void findCalls();
  void displaceRegister(RegAllocState &s, unsigned reg, Operation &before);
  void maybeFreeUnusedValue(RegAllocState &s, Value *v);
  void spillAcrossCall(RegAllocState &s, Operation &op);
  std::pair<Value *, unsigned> remapOperand(RegAllocState &s, Operand &o);
  // RegAllocOperation.cpp
  void pinFixedAndTied(RegAllocState &s, Operation &op, unsigned num_constraints, SortedValueSet &pinned);
  void placeArbitraryTie(RegAllocState &s, Operation &op, Value *result, SortedValueSet &pinned);
  SmallVector<std::pair<Value *, unsigned>, 4> resolveOperands(RegAllocState &s, Operation &op,
                                                               unsigned num_constraints, SortedValueSet &pinned);
  bool carriedBack(RegAllocState &s, Value *result, Value *dying);
  bool isReadBehind(RegAllocState &s, Value *v, Operation &op);
  bool moveHome(RegAllocState &s, Operation &op, Value *carried, BlockEdge &edge, const AllocState &boundary,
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
  void nameRestoredValues();
  bool tracked(const Value *v);
  SmallVector<Value *, 8> blockArguments(Block &b);
  SmallVector<Transfer, 32> edgeTransfers(BlockEdge &edge);
  void reconcileFrom(BlockEdge &edge);
  void demoteArgument(Block &b, Value *argument);
  BlockEdge &joinModelEdge(Block &b, ArrayRef<Value *> live_ins);
  // RegAllocEntry.cpp
  RegUnits assignedUnits(const EntryLocations &state);
  Value *leaderOf(Value *v);
  EntryLocations computeEntryState(Block &b, const FlowCursor &next_uses);
  bool lostBeforeUse(Block &b, Value *v, unsigned reg, const FlowCursor &next_uses);
  bool recreatesBehindJoin(Block &b, Value *v, unsigned reg, const FlowCursor &next_uses);
  RegUnits loopEntryClobbers(Block &b, const RegUnits &clobbers);
  std::pair<bool, unsigned> loopEntryPriority(const FlowCursor &next_uses, const RegUnits &assigned, Value *v);
  MapVector<Value *, RegUnits> loopEntryLocations(Block &b, ArrayRef<Value *> entries, const FlowCursor &next_uses);
  LoopEntryBudget loopEntryBudgets(Block &b, ArrayRef<Value *> entries);
  // RegAllocLoops.cpp
  SmallScanMap<unsigned, double> incomingRegisters(Block &b, Value *v);
  RegUnits incomingUnits(Block &b, Value *v);
  unsigned incomingHome(Block &b, Value *v);
  const DenseMap<Value *, double> &dispatchReads(Block &b);
  bool rarelyReadAfterDispatch(Block &b, EntryLocations &state, Value *v);
  void placeLoopLiveIn(Block &b, EntryLocations &state, Value *v, const FlowCursor &next_uses, LoopEntryBudget &budgets,
                       const RegUnits &reserved_units, const RegUnits &reserved_homes);
  bool slotServesLoop(bool is_stored, Value *v, Value *source, const Loop *l, unsigned reg);
  unsigned loopEntryRegister(ArrayRef<unsigned> candidates, const RegUnits &avoid_units,
                             const DenseMap<unsigned, double> &uses, const SmallScanMap<unsigned, double> &incoming,
                             const RegUnits &reserved_units);
  // The value is null for an unsaved register.
  std::optional<std::pair<Value *, unsigned>> displacedLiveIn(EntryLocations &state, const FlowCursor &next_uses,
                                                              unsigned reg_class, const RegUnits &assigned_units,
                                                              const RegUnits &avoid_units, int64_t distance,
                                                              const RegUnits &preferred_units = RegUnits());
  double argumentMemoryCost(Block &b, Value *argument, const FlowCursor &next_uses);
  double dormantEvictionCost(Block &b, EntryLocations &state, const FlowCursor &next_uses, Value *v);
  void exchangeLoopEntryRegisters(Block &b, EntryLocations &state, const FlowCursor &next_uses);
  unsigned exchangeDormantLiveIn(Block &b, EntryLocations &state, const FlowCursor &next_uses, Value *argument,
                                 unsigned reg_class, const RegUnits &assigned_units);
  void yieldRegister(EntryLocations &state, Value *v);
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
  Value &addBoundaryParameter(Block &b, Value *v);
  void seedState(RegAllocState &s, const EntryLocations &entry);
  Operation &afterDefinition(Value *v);
  struct StorePlace {
    Operation *at;
    double weight;
    Value *v;
  };
  std::optional<StorePlace> dominatingTop(Value *v, ArrayRef<SpillPoint> needs);
  SmallVector<SpillPoint, 8> firstNeeds(ArrayRef<SpillPoint> needs);
  void emitDeferredSpills();
  bool pointAvailable(Value *v, const SpillPoint &point);
  const AllocState *snapshot(const RegAllocState &s);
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
