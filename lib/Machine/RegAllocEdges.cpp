//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Register allocation: the moves, stores and loads on an edge that turn the
// state its source block ends in into the state its destination starts
// from, and which edges need a block of their own for them.
//
//===----------------------------------------------------------------------===//

#include "Machine/RegAllocImpl.h"

using namespace lamvil;
using namespace lamvil::mir;

// Store the register of v into the slot of target_value. Unlike the store of
// an eviction this one cannot move: it belongs to one edge.
void Allocator::emitStore(Operation &at, Value *v, Value *target_value) {
  target.spill(at, *v, *stackObject(target_value));
}

// Restore Source into reg from its slot or by its definition.
Value *Allocator::emitRestore(Operation &at, Value *source, unsigned reg) {
  Value *reloaded = isRematerializable(source) ? &target.rematerialize(at, *source)
                                               : &target.reload(at, *spill_infos.find(source)->second);
  standIn(reloaded, origin(source));
  setRegister(reloaded, reg);
  return reloaded;
}

// Give a value that edge code or a restore made the register it is in. It
// starts in the class of the value it stands for, which the readers of that
// one may have narrowed; they do not read the new value, so it may be in any
// register its instruction writes.
void Allocator::setRegister(Value *v, unsigned reg) {
  Constraint &type = v->type;
  assert(type.kind == Constraint::RegClass);
  if (!contains(type.reg_class, reg))
    type.reg_class = target.getWrittenClass(*v);
  assert(contains(type.reg_class, reg));
  type.reg = reg;
}

// Copy v into reg as a new value.
Value *Allocator::emitMove(Operation &at, Value *v, unsigned reg) {
  Value *copy = duplicateValue(at, v);
  standIn(copy, origin(v));
  setRegister(copy, reg);
  return copy;
}

namespace {
// Pending transfers by the register they end in, in the order they were
// first entered.
class RegTransfers {
  SmallVector<std::pair<unsigned, Transfer>, 24> entries;

public:
  auto begin() const { return entries.begin(); }
  auto end() const { return entries.end(); }
  bool empty() const { return entries.empty(); }
  const Transfer *find(unsigned reg) const {
    for (auto &entry : entries)
      if (entry.first == reg)
        return &entry.second;
    return nullptr;
  }
  void add(unsigned reg, const Transfer &t) {
    assert(!find(reg) && "two values into one register");
    entries.push_back({reg, t});
  }
  void set(unsigned reg, const Transfer &t) {
    for (auto &entry : entries)
      if (entry.first == reg) {
        entry.second = t;
        return;
      }
    entries.push_back({reg, t});
  }
  bool take(unsigned reg, Transfer &t) {
    for (auto &entry : entries)
      if (entry.first == reg) {
        t = entry.second;
        entries.erase(&entry);
        return true;
      }
    return false;
  }
};

// The parallel copy of one edge. Registers and slots both take part: stack
// writes come behind all pending reads of the old contents of their slot,
// a cycle of slots is broken with a temporary slot or an early load, stack
// copies finish before the permutation of the registers, and the final loads
// read the preserved sources.
struct EdgeReconciler {
  Allocator &a;
  BlockEdge &edge;
  const AllocState &source;
  const AllocState &target;
  Operation &at;
  RegUnits reserved_units;

  SmallVector<Transfer, 4> stores, memory_moves;
  SmallVector<std::pair<Transfer, unsigned>, 4> loads;
  RegTransfers moves;
  // Values that are in the register the target wants them in already.
  RegTransfers in_place;
  // Copies made to break a cycle, and the registers they are in.
  DenseMap<Value *, unsigned> copied;
  // The registers that moves have filled, which no scratch use may touch.
  RegUnits arrived_units;
  // Physical slots: distinct values can share one, and a loop argument
  // overwrites its old instance.
  DenseSet<StackObject *> written_slots;
  DenseMap<StackObject *, StackObject *> saved_slots;
  DenseMap<Value *, StackObject *> parked;

  EdgeReconciler(Allocator &a, BlockEdge &edge, Operation &at, const RegUnits &reserved_units)
      : a(a), edge(edge), source(*a.exitState(*edge.source)), target(*a.entryState(*edge.dest)), at(at),
        reserved_units(reserved_units) {}

  Value *leader(Value *v) const { return a.leaderOf(v); }
  SpillPoint pointInFront() const {
    unsigned index = indexOf(at);
    return {at.parent, index ? at.parent->operations[index - 1] : nullptr, nullptr};
  }
  unsigned holder(Value *v) const {
    if (unsigned reg = copied.lookup(v))
      return reg;
    return source.getRegister(v);
  }

  // Satisfy the stack copy of the destination independently of its register:
  // a join can inherit both copies from one predecessor where another has
  // only the register.
  void transferMemory(const Transfer &t, unsigned source_reg) {
    const bool in_memory = a.source_locations.isInMemory(t.source);
    if (t.source == t.target && in_memory) {
      assert(isRematerializable(t.source) || a.spill_infos.contains(t.source));
      return;
    }
    bool same_slot = leader(t.source) == leader(t.target);
    if (in_memory && same_slot) {
      a.stackObject(t.target);
      return;
    }
    bool rematerializable = isRematerializable(t.source);
    if (t.source == t.target && (a.displaced.contains(t.source) || rematerializable)) {
      // The slot is filled, by this point or from the definition for a value
      // some boundary displaced, or the successor can recreate the value.
      if (a.displaced.contains(t.source) && source_reg && !rematerializable) {
        // The edge needs a valid stack copy here, whether or not it keeps
        // the register.
        SpillPoint point = pointInFront();
        point.v = source.representative(t.source);
        a.displaced_edges[t.source].push(point);
      }
      return;
    }
    if (source_reg && !a.filled_on_entry.contains(t.source) && !rematerializable && same_slot) {
      // The value's own slot, which it may share with the argument it is
      // passed to and which another path may fill. A store that dominates
      // this edge serves it as well, so the edge is one more place the slot
      // is needed by, not the place of a store of its own.
      a.stackObject(t.target);
      a.stackObject(t.source);
      a.displaced.insert(t.source);
      SpillPoint point = pointInFront();
      point.v = source.representative(t.source);
      a.displaced_edges[t.source].push(point);
      return;
    }
    if (source_reg)
      stores.push_back(t);
    else
      memory_moves.push_back(t);
  }

  StackObject *readSlot(Value *v) const {
    if (isRematerializable(v))
      return nullptr;
    StackObject *slot = parked.lookup(v);
    if (!slot)
      slot = a.spill_infos.find(v)->second;
    auto saved = saved_slots.find(slot);
    return saved == saved_slots.end() ? slot : saved->second;
  }

  Value *restore(Value *v, unsigned reg) {
    StackObject *slot = readSlot(v);
    if (!slot)
      return a.emitRestore(at, v, reg);
    Value *loaded = &a.target.reload(at, *slot);
    a.setRegister(loaded, reg);
    return loaded;
  }

  void finishLoad(const Transfer &t, unsigned reg) {
    Value *loaded = restore(t.source, reg);
    if (t.edge_operand)
      t.edge_operand->set(loaded);
    else
      a.restored.push({&edge, t.source, loaded});
  }

  // Preserve a register source without overwriting another value of the
  // edge.
  void park(Value *v) {
    if (parked.contains(v) || isRematerializable(v))
      return;
    if (source.isInMemory(v)) {
      StackObject *slot = a.spill_infos.find(v)->second;
      if (!written_slots.contains(slot)) {
        parked[v] = slot;
        return;
      }
    }
    // A private slot also keeps a completed stack destination intact when a
    // later cycle of registers parks a source.
    StackObject &slot = a.target.makeSpillSlot(*v);
    a.target.spill(at, *source.representative(v), slot);
    parked[v] = &slot;
  }

  // The registers that may not be overwritten right now: what another
  // successor still needs, what is where the target wants it, and what a
  // pending move has yet to read.
  RegUnits blockedRegisters() const {
    RegUnits blocked = reserved_units | arrived_units;
    for (const Transfer &t : stores)
      blocked |= a.units(holder(t.source));
    for (auto &[reg, t] : in_place)
      blocked |= a.units(reg);
    for (auto &[reg, t] : moves)
      if (unsigned held = holder(t.source))
        blocked |= a.units(held);
    return blocked;
  }

  // Swap the value bound for target_reg with the one in it, which another
  // pending move reads, if the target can swap the two.
  bool swapInto(unsigned target_reg) {
    Transfer t = *moves.find(target_reg);
    unsigned source_reg = holder(t.source);
    unsigned other_reg = 0;
    Transfer other;
    for (auto &[reg, candidate] : moves)
      if (holder(candidate.source) == target_reg) {
        other_reg = reg;
        other = candidate;
        break;
      }
    if (!source_reg || !other_reg)
      return false;
    std::pair<Value *, Value *> swapped;
    if (!a.target.swap(at, *source.representative(t.source), *source.representative(other.source), swapped))
      return false;
    auto [arrived, displaced_value] = swapped;
    a.setRegister(arrived, target_reg);
    a.setRegister(displaced_value, source_reg);
    Transfer taken;
    moves.take(target_reg, taken);
    arrived_units |= a.units(target_reg);
    if (t.edge_operand)
      t.edge_operand->set(arrived);
    if (other_reg == source_reg) {
      // A cycle of two: the occupant has arrived as well.
      moves.take(other_reg, taken);
      arrived_units |= a.units(other_reg);
      if (other.edge_operand)
        other.edge_operand->set(displaced_value);
      return true;
    }
    // The occupant now waits in the register this one left.
    copied[displaced_value] = source_reg;
    moves.set(other_reg, {displaced_value, other.target, other.edge_operand});
    return true;
  }

  // A register to take one value of a cycle out of the way: one that no
  // pending register move writes either. Final loads run behind the
  // permutation, so their destinations can be borrowed until then.
  unsigned cycleRegister(const Transfer &t) const {
    const Constraint &target_type = t.target->type;
    const unsigned reg_class = target_type.kind == Constraint::RegClass ? target_type.reg_class : scratchClass(t);
    RegUnits busy = blockedRegisters() | arrived_units | a.unallocatable_units;
    for (auto &[reg, move] : moves)
      busy |= a.units(reg);
    for (PhysReg reg : getMembers(reg_class))
      if (!a.clobbered(busy, reg))
        return reg;
    return 0;
  }

  // Free a register source, then restore its transfer behind the moves.
  void viaMemory(unsigned target_reg) {
    Transfer t;
    if (!moves.take(target_reg, t))
      in_place.take(target_reg, t);
    park(t.source);
    loads.push_back({t, target_reg});
  }

  // A fixed argument can pass through any register a copy may use.
  unsigned scratchClass(const Transfer &t) const {
    const Constraint &type = t.source->type;
    unsigned reg_class = type.kind == Constraint::RegClass ? type.reg_class : a.target.getCopyClass(*t.source);
    assert(reg_class != no_class);
    return reg_class;
  }

  // Do not occupy the last scratch register of a bank while stack copies or
  // other endangered loads may still need it.
  bool canLoadEarly(const Transfer *t, unsigned reg) const {
    RegUnits busy = a.unallocatable_units | reserved_units | arrived_units | a.units(reg);
    auto has_scratch = [&](const Transfer &remaining) {
      return any_of(getMembers(scratchClass(remaining)), [&](PhysReg r) { return !a.clobbered(busy, r); });
    };
    for (const Transfer &remaining : memory_moves)
      if (!has_scratch(remaining))
        return false;
    for (auto &[load, load_reg] : loads)
      if (&load != t && written_slots.contains(readSlot(load.source)) && !has_scratch(load))
        return false;
    return true;
  }

  // A register free to clobber, for a value that has to pass through one.
  unsigned scratchRegister(const Transfer &t) {
    unsigned reg_class = scratchClass(t);
    ArrayRef<PhysReg> members = getMembers(reg_class);
    while (true) {
      RegUnits blocked = blockedRegisters();
      for (PhysReg reg : members)
        if (!a.clobbered(a.unallocatable_units, reg) && !a.clobbered(blocked, reg))
          return reg;
      // Save a source in this bank. Stores are still pending, so they too
      // can keep a register busy and may need a memory source.
      RegUnits usable_units;
      for (PhysReg reg : members)
        if (!a.clobbered(a.unallocatable_units | reserved_units, reg))
          usable_units |= a.units(reg);
      auto occupies = [&](const Transfer &candidate) {
        unsigned occupied = holder(candidate.source);
        return occupied && a.clobbered(usable_units, occupied);
      };
      unsigned victim = 0;
      for (auto &[reg, candidate] : moves)
        if (!victim && occupies(candidate))
          victim = reg;
      for (auto &[reg, candidate] : in_place)
        if (!victim && occupies(candidate))
          victim = reg;
      if (victim) {
        viaMemory(victim);
        continue;
      }
      auto store = find_if(stores, occupies);
      if (store == stores.end())
        unreachable("no register to move memory through");
      Transfer candidate = *store;
      stores.erase(store);
      park(candidate.source);
      memory_moves.push_back(candidate);
    }
  }

  void run(ArrayRef<Transfer> transfers) {
    a.source_locations.load(source);
    a.target_locations.load(target);
    for (const Transfer &t : transfers) {
      unsigned source_reg = a.source_locations.getRegister(t.source);
      unsigned target_reg = a.target_locations.getRegister(t.target);
      if (t.source->owner == &at) {
        // Defined by the terminator itself, behind all edge moves: the
        // registers must agree already.
        assert(source_reg == target_reg && target_reg);
        if (t.edge_operand)
          t.edge_operand->set(source.representative(t.source));
        continue;
      }
      if (!target_reg || a.target_locations.isInMemory(t.target))
        transferMemory(t, source_reg);
      if (!target_reg)
        continue;
      if (source_reg == target_reg) {
        // Matching registers still need the incoming definition.
        if (t.edge_operand)
          t.edge_operand->set(source.representative(t.source));
        in_place.add(target_reg, t);
        continue;
      }
      assert(!a.clobbered(reserved_units, target_reg) && "register is reserved at the terminator");
      if (!source_reg)
        loads.push_back({t, target_reg});
      else
        moves.add(target_reg, t);
    }

    for (const Transfer &t : stores)
      written_slots.insert(a.stackObject(t.target));
    for (const Transfer &t : memory_moves)
      written_slots.insert(a.stackObject(t.target));

    while (!stores.empty() || !memory_moves.empty()) {
      DenseSet<StackObject *> reads;
      for (const Transfer &t : memory_moves)
        if (StackObject *slot = readSlot(t.source))
          reads.insert(slot);
      for (auto &[t, reg] : loads)
        if (StackObject *slot = readSlot(t.source))
          reads.insert(slot);
      auto ready_store = find_if(stores, [&](const Transfer &t) { return !reads.contains(a.stackObject(t.target)); });
      if (ready_store != stores.end()) {
        Transfer t = *ready_store;
        stores.erase(ready_store);
        a.emitStore(at, source.representative(t.source), t.target);
        continue;
      }
      auto ready_memory = find_if(memory_moves, [&](const Transfer &t) {
        StackObject *slot = a.stackObject(t.target);
        return !reads.contains(slot) || slot == readSlot(t.source);
      });
      if (ready_memory != memory_moves.end()) {
        Transfer t = *ready_memory;
        memory_moves.erase(ready_memory);
        StackObject *slot = a.stackObject(t.target);
        if (slot == readSlot(t.source))
          continue;
        if (isRematerializable(t.source) && a.target.spillConstant(at, *t.source, *slot))
          continue;
        unsigned scratch = scratchRegister(t);
        Value *loaded = restore(t.source, scratch);
        a.emitStore(at, loaded, t.target);
        continue;
      }
      // A final load may be the last reader that blocks a stack write.
      // Loading early costs nothing if its register is no longer a source.
      RegUnits blocked = blockedRegisters();
      auto early = find_if(loads, [&](const auto &load) {
        return written_slots.contains(readSlot(load.first.source)) && !a.clobbered(blocked, load.second) &&
               canLoadEarly(&load.first, load.second);
      });
      if (early != loads.end()) {
        auto [t, reg] = *early;
        loads.erase(early);
        finishLoad(t, reg);
        arrived_units |= a.units(reg);
        continue;
      }
      // A cycle of slots, or a load whose register still feeds a pending
      // store: preserve one old slot and redirect every remaining read of it.
      DenseSet<StackObject *> destinations;
      for (const Transfer &t : stores)
        destinations.insert(a.stackObject(t.target));
      for (const Transfer &t : memory_moves)
        destinations.insert(a.stackObject(t.target));
      const Transfer *reader = nullptr;
      for (const Transfer &t : memory_moves)
        if (!reader && destinations.contains(readSlot(t.source)))
          reader = &t;
      for (auto &[t, reg] : loads)
        if (!reader && destinations.contains(readSlot(t.source)))
          reader = &t;
      assert(reader);
      Transfer t = *reader;
      StackObject *slot = readSlot(t.source);
      unsigned scratch = scratchRegister(t);
      Value *loaded = &a.target.reload(at, *slot);
      a.setRegister(loaded, scratch);
      StackObject &temporary = a.target.makeSpillSlot(*t.source);
      a.target.spill(at, *loaded, temporary);
      saved_slots[slot] = &temporary;
    }

    while (!moves.empty()) {
      RegUnits blocked = blockedRegisters();
      SmallVector<unsigned, 8> ready;
      for (auto &[reg, t] : moves)
        if (!a.clobbered(blocked, reg))
          ready.push_back(reg);
      if (ready.empty()) {
        // Ordinary copies through a free register come before a swap, which
        // can decode to several dependent micro-operations.
        unsigned target_reg = moves.begin()->first;
        Transfer t = moves.begin()->second;
        if (unsigned scratch = cycleRegister(t)) {
          Value *copy = a.emitMove(at, source.representative(t.source), scratch);
          copied[copy] = scratch;
          moves.set(target_reg, {copy, t.target, t.edge_operand});
          continue;
        }
        if (swapInto(target_reg))
          continue;
        viaMemory(target_reg);
        continue;
      }
      for (unsigned target_reg : ready) {
        Transfer t;
        moves.take(target_reg, t);
        Value *moved = a.emitMove(at, source.representative(t.source), target_reg);
        arrived_units |= a.units(target_reg);
        if (t.edge_operand)
          t.edge_operand->set(moved);
      }
    }

    for (auto &[t, target_reg] : loads)
      finishLoad(t, target_reg);
  }
};
} // namespace

// Whether allocation places v at all: not a state, and not a value in a
// register that is modeled but never handed out.
bool Allocator::tracked(const Value *v) {
  const Constraint &type = v->type;
  if (type.kind == Constraint::RegClass)
    return true;
  return type.kind == Constraint::FixedReg && !isModeled(type.reg);
}

// The arguments of b that need a place.
SmallVector<Value *, 8> Allocator::blockArguments(Block &b) {
  SmallVector<Value *, 8> arguments;
  for (Value *argument : b.arguments)
    if (tracked(argument) && !origins.lookup(argument))
      arguments.push_back(argument);
  return arguments;
}

// Everything that has to arrive at the destination of Edge through it. A
// value that lives straight through transfers to itself; a block argument is
// a rename from the operand that feeds it. An argument that went to memory
// kept its transfer when its operand was removed.
SmallVector<Transfer, 32> Allocator::edgeTransfers(BlockEdge &edge) {
  Block &b = *edge.dest;
  SmallVector<Transfer, 32> transfers;
  auto pending = pending_transfers.find(&edge);
  if (pending != pending_transfers.end())
    append_range(transfers, pending->second);
  auto &parameters = boundary_parameters[b.number];
  unsigned next = 0;
  for (Value *v : live->getLiveIn(b)) {
    if (!tracked(v))
      continue;
    Operand *o = nullptr;
    if (Value *parameter = parameters.lookupInOrder(v, next))
      o = edge.operands[parameter->number];
    transfers.push_back({v, v, o});
  }
  for (Value *argument : blockArguments(b)) {
    Operand *o = edge.operands[argument->number];
    // Any bits will do: the argument keeps what its register holds.
    if (isArbitrary(o->get()))
      continue;
    transfers.push_back({o->get(), argument, o});
  }
  return transfers;
}

// Emit the code for Edge in front of the terminator of its source. An edge out
// of a branch needs none: its destination has no other predecessor and starts
// with the locations the branch leaves.
void Allocator::reconcileFrom(BlockEdge &edge) {
  Block &predecessor = *edge.source;
  // A block with one way in starts with what its predecessor leaves. Only
  // arguments can differ.
  if (edge.dest->ins.size() == 1 && edge.dest->arguments.empty() && !pending_transfers.contains(&edge)) {
    assert(all_of(edgeTransfers(edge), [&](const Transfer &t) {
      const AllocState &source = *exitState(predecessor), &target_state = *entryState(*edge.dest);
      return source.getRegister(t.source) == target_state.getRegister(t.source) &&
             source.isInMemory(t.source) == target_state.isInMemory(t.source);
    }));
    return;
  }
  Operation &terminator = *predecessor.getTerminator();
  // Edge moves run in front of the terminator and may not touch its inputs.
  RegUnits reserved;
  for (Operand *o : terminator.operands)
    if (o->get()->type.isRegister() && !isArbitrary(o->get()))
      reserved |= units(o->get()->type.reg);
  [[maybe_unused]] unsigned num_operations = predecessor.operations.size();
  EdgeReconciler(*this, edge, terminator, reserved).run(edgeTransfers(edge));
  assert((predecessor.outs.size() == 1 || predecessor.operations.size() == num_operations) &&
         "critical edge was not split");
}

// The moves of an edge may borrow the register of a value that lives through it, which then arrives under a new name.
// Where the block has no argument for it, give it one at each join that it enters under the old name. A reader gets the
// closest name above it.
void Allocator::nameRestoredValues() {
  while (!restored.empty()) {
    Value *v = restored.back().v;
    Value *old = entryState(*restored.back().edge->dest)->representative(v);
    auto is_same = [&](const RestoredValue &r) {
      return r.v == v && entryState(*r.edge->dest)->representative(v) == old;
    };
    DenseMap<Block *, Value *> names;
    SmallVector<Value *, 8> added;
    for (Block *b : reverse_post_order)
      if (b != old->getBlock() && entryState(*b)->current.lookup(v) == old &&
          (b->ins.size() > 1 ||
           any_of(restored, [&](const RestoredValue &r) { return is_same(r) && r.edge->dest == b; }))) {
        Value &parameter = addBoundaryParameter(*b, v);
        setRegister(&parameter, old->type.reg);
        names[b] = &parameter;
        added.push_back(&parameter);
      }
    names[old->getBlock()] = old;
    auto name_in = [&](Block *b) {
      while (!names.contains(b))
        b = dominators.getNode(b)->getIDom()->getBlock();
      return names.lookup(b);
    };
    SmallVector<Operand *, 8> reads;
    for (Operand &o : old->uses())
      reads.push_back(&o);
    for (Operand *o : reads)
      o->set(name_in(o->getReaderBlock()));
    for (Value *parameter : added)
      for (BlockEdge *edge : cast<Block>(parameter->owner)->ins)
        edge->operands[parameter->number]->set(name_in(edge->source));
    auto set_name = [&](const RestoredValue &r) {
      if (!is_same(r))
        return false;
      r.edge->operands[names.lookup(r.edge->dest)->number]->set(r.name);
      return true;
    };
    restored.shrink(std::remove_if(restored.begin(), restored.end(), set_name) - restored.begin());
  }
}

// Decide that a block argument lives in memory. A value in memory needs no
// block argument: the slot is the same on every path into the block. What
// each predecessor has to store is recorded before the argument goes, since
// that takes the operands that name the values with it.
void Allocator::demoteArgument(Block &b, Value *argument) {
  stackObject(argument);
  unsigned index = argument->number;
  for (BlockEdge *edge : b.ins) {
    Value *passed = edge->operands[index]->get();
    if (isArbitrary(passed))
      continue;
    pending_transfers[edge].push({passed, argument});
  }
  removeBlockArgument(*argument);
  demoted_arguments.push(argument);
  // Incoming transfers define this value in memory.
  filled_on_entry.insert(argument);
}

// Choose the locations a join starts from as a whole, those of one incoming
// edge: registers and stack copies stay together, since a vote per value can
// make a permutation of registers that no predecessor has. The bundle of the
// most frequent edges wins; of equals, that of the hottest single edge.
BlockEdge &Allocator::joinModelEdge(Block &b, ArrayRef<Value *> live_ins) {
  SmallVector<BlockEdge *, 4> edges;
  for (BlockEdge *edge : b.ins)
    if (exitState(*edge->source))
      edges.push_back(edge);
  BlockEdge *hottest = edges.front();
  for (BlockEdge *edge : edges)
    if (edgeWeight(*edge) > edgeWeight(*hottest))
      hottest = edge;
  // With at most two edges the sum cannot change the bundle. The memory
  // promises of a loop entry stay until every edge is known.
  if (edges.size() < 3 || edges.size() != b.ins.size() || live_ins.empty())
    return *hottest;
  stable_sort(edges, [&](BlockEdge *a, BlockEdge *b) { return edgeWeight(*a) > edgeWeight(*b); });
  struct Bundle {
    SmallVector<std::pair<unsigned, bool>, 16> locations;
    double weight;
    BlockEdge *representative;
  };
  SmallVector<Bundle, 4> bundles;
  for (BlockEdge *edge : edges) {
    const AllocState &incoming = *exitState(*edge->source);
    SmallVector<std::pair<unsigned, bool>, 16> locations;
    source_locations.load(incoming);
    for (Value *v : live_ins)
      locations.push_back({source_locations.getRegister(v), source_locations.isInMemory(v)});
    auto it = find_if(bundles, [&](const Bundle &candidate) { return candidate.locations == locations; });
    if (it == bundles.end()) {
      bundles.push_back({std::move(locations), 0.0, edge});
      it = std::prev(bundles.end());
    }
    it->weight += edgeWeight(*edge);
  }
  const Bundle *best = &bundles.front();
  for (const Bundle &candidate : bundles)
    if (candidate.weight > best->weight)
      best = &candidate;
  return *best->representative;
}
