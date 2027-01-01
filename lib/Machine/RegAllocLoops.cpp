//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Register allocation: the choices at a loop entry and at a join. Which
// values a loop takes in registers, which register each arrives in, and the
// register of a block argument by where its incoming values are and where
// the loop header behind it wants them.
//
//===----------------------------------------------------------------------===//

#include "Machine/RegAllocImpl.h"

using namespace lamvil;
using namespace lamvil::mir;

// The registers v arrives in on the allocated edges into b, with how often
// those edges run; for an argument, those of the values the edges pass it.
SmallScanMap<unsigned, double> Allocator::incomingRegisters(Block &b, Value *v) {
  SmallScanMap<unsigned, double> weights;
  for (BlockEdge *edge : b.ins) {
    const AllocState *exit = exitState(*edge->source);
    if (!exit)
      continue;
    Value *incoming = v->owner == &b ? edge->operands[v->number]->get() : v;
    if (unsigned reg = exit->getRegister(incoming))
      weights[reg] += edgeWeight(*edge);
  }
  return weights;
}

RegUnits Allocator::incomingUnits(Block &b, Value *v) {
  RegUnits result;
  for (auto &[reg, weight] : incomingRegisters(b, v))
    result |= units(reg);
  return result;
}

// The register of incoming that the most frequent edges bring, 0 without one.
static unsigned getHome(const SmallScanMap<unsigned, double> &incoming) {
  auto it = max_element(incoming, [](auto &a, auto &b) { return a.second < b.second; });
  return it == incoming.end() ? 0 : it->first;
}

unsigned Allocator::incomingHome(Block &b, Value *v) { return getHome(incomingRegisters(b, v)); }

// For each value, the share of the outgoing edges of b, by frequency, from
// which a path reads it before coming back to b. A successor counts by how
// often its round reads the value: the frequencies of the reading blocks
// relative to its own, and at most one.
const DenseMap<Value *, double> &Allocator::dispatchReads(Block &b) {
  auto cached = dispatch_reads.find(&b);
  if (cached != dispatch_reads.end())
    return cached->second;
  double total = 0;
  for (BlockEdge *edge : b.outs)
    total += edgeWeight(*edge);
  // The values each block reads, once each, by block number.
  std::vector<std::optional<OwnedVec<Value *>>> read_by(f.getNumBlockNumbers());
  IdSet known;
  auto get_reads = [&](Block &reader) -> ArrayRef<Value *> {
    auto &values = read_by[reader.number];
    if (values)
      return *values;
    values.emplace();
    known.clear();
    auto add = [&](ArrayRef<Operand *> operands) {
      for (Operand *o : operands)
        if (Value *v = origin(o->get()); v && known.insert(v))
          values->push(v);
    };
    for (Operation *op : reader.operations)
      add(op->operands);
    for (BlockEdge *out : reader.outs)
      add(out->operands);
    return *values;
  };
  DenseMap<Value *, double> shares;
  // What the rounds behind one successor read, and the values with a sum.
  IdMap<double> read(f.getNumValueIds());
  Vec<Value *> summed;
  IdSet seen;
  SmallVector<Block *, 16> pending;
  for (BlockEdge *edge : b.outs) {
    double entry = weight(*edge->dest);
    seen.clear();
    seen.insert(&b);
    pending.push_back(edge->dest);
    while (!pending.empty()) {
      Block *current = pending.pop_back_val();
      if (!seen.insert(current))
        continue;
      for (BlockEdge *out : current->outs)
        pending.push_back(out->dest);
      double reads = 1.0;
      if (entry > 0)
        reads = std::min(weight(*current) / entry, 1.0);
      for (Value *v : get_reads(*current)) {
        double &sum = read[v];
        if (sum == 0)
          summed.push(f.alloc.temp, v);
        sum = std::min(sum + reads, 1.0);
      }
    }
    double share = total ? edgeWeight(*edge) / total : 0.0;
    for (Value *v : summed)
      if (double reads = std::exchange(read[v], 0.0))
        shares[v] += share * reads;
    summed.clear();
  }
  return dispatch_reads[&b] = std::move(shares);
}

// Whether the loop entry b, a dispatch to many successors, does better
// without v in a register: it costs nothing to leave there, having a stack
// copy or a recipe, b does not read it, and fewer than a quarter of the
// successors do before the dispatch runs again.
bool Allocator::rarelyReadAfterDispatch(Block &b, EntryLocations &state, Value *v) {
  if (b.outs.size() < dispatch_successors)
    return false;
  bool recipe = isRematerializable(v);
  if (!state.in_memory.contains(v) && !recipe)
    return false;
  for (Operation *op : b.operations)
    for (Operand *o : op->operands)
      if (origin(o->get()) == v)
        return false;
  // Made again where it is read, a recipe costs one instruction in the
  // rounds that read it; held here, it costs the register every round.
  if (recipe)
    return true;
  return 4 * dispatchReads(b).lookup(v) < 1.0;
}

// Place one value that lives through in the order of the loop entry. It
// keeps the register it arrives in when that one is free, survives the
// clobbers of the loop and no other loop value claims it; otherwise it
// chooses like an argument among the unclaimed registers, leaving those that
// other resident values arrive in alone.
void Allocator::placeLoopLiveIn(Block &b, EntryLocations &state, Value *v, const FlowCursor &next_uses,
                                LoopEntryBudget &budgets, const RegUnits &reserved_units,
                                const RegUnits &reserved_homes) {
  if (rarelyReadAfterDispatch(b, state, v))
    return;
  // Spare registers can carry a value through a loop, but filling them for
  // a value only needed behind it makes work on the entry and back edges.
  int64_t distance = nextUseDistance(next_uses, v);
  SmallScanMap<unsigned, double> incoming = incomingRegisters(b, v);
  if (distance >= FlowInfo::loop_exit_penalty && incoming.empty())
    return;
  const Loop *l = getLoop(b);
  RegUnits assigned = assignedUnits(state) | unallocatable_units;
  if (isRematerializable(v) && reads_before.isReadIn(*v, *l) && !loops.contains(*l, *v->getBlock())) {
    // Fixed, tied and edge uses need a copy anyway: recreating a cheap
    // constant there costs no more, without a register through the loop.
    auto remat = loop_rematerialization.find(v);
    if (remat == loop_rematerialization.end() || !remat->second.contains(l))
      return;
  }
  // A dormant value that arrives in a register keeps one if any is free,
  // whatever the peak demand of the loop: where pressure does arise,
  // eviction prefers dormant values and places their store where it is
  // cheapest.
  SmallVector<unsigned, 2> banks;
  for (unsigned bank = 0, e = target.pressure_banks.size(); bank != e; ++bank)
    if (target.pressure_banks[bank].domain(v->type))
      banks.push_back(bank);
  const Constraint &type = v->type;
  unsigned reg_class = type.kind == Constraint::RegClass ? type.reg_class : target.getCopyClass(*v);
  SmallVector<unsigned, 16> candidates;
  if (reg_class == no_class) {
    assert(type.kind == Constraint::FixedReg);
    if (available(assigned, type.reg))
      candidates.push_back(type.reg);
  } else {
    for (PhysReg reg : getMembers(reg_class))
      if (available(assigned, reg))
        candidates.push_back(reg);
  }
  FlowSummary ahead = next_uses.lookahead(*v);
  DenseMap<unsigned, double> votes;
  for (const FlowHint &hint : ahead.hints)
    votes[hint.reg] = hint.weight;
  RegUnits avoid_units = loopEntryClobbers(b, ahead.may_clobber);
  unsigned home = getHome(incoming);
  unsigned reg = 0;
  if (home && is_contained(candidates, home) && !clobbered(avoid_units, home)) {
    reg = home;
  } else {
    SmallVector<unsigned, 16> unclaimed;
    for (unsigned candidate : candidates)
      if (!clobbered(reserved_homes, candidate))
        unclaimed.push_back(candidate);
    if (unclaimed.empty() && !reserved_homes.any())
      unclaimed = candidates;
    if (!unclaimed.empty())
      reg = loopEntryRegister(unclaimed, avoid_units, votes, incoming, reserved_units);
    // The loop clobbers the register before the next read on every round
    // that runs the clobber, where the slot serves the reads as they are.
    if (reg && clobbered(avoid_units, reg) && slotServesLoop(state.in_memory.contains(v), v, v, l, reg))
      reg = 0;
  }
  if (!reg) {
    if (!state.in_memory.contains(v))
      yieldRegister(state, v);
    return;
  }
  state.reg_of[v] = reg;
  budgets.consume(banks);
}

// Whether every read of v in l has a memory form, with no edge of the loop
// passing it on, and the slot is filled at the entry of l or filling it is
// cheaper than the reloads behind the clobbers of reg in the loop: in memory v
// costs the loop nothing. A read in a nested loop does not count as folded. v
// is what lives in or an argument of the header that stands in for `source`,
// whose slot is valid at the entry if `is_stored`.
bool Allocator::slotServesLoop(bool is_stored, Value *v, Value *source, const Loop *l, unsigned reg) {
  if (!is_stored) {
    double reloads = 0.0;
    for (Block *b : loops.getBlocks(*l))
      if (clobbered(block_clobbers[b->number], reg))
        reloads = std::max(reloads, weight(*b));
    if (reloads <= weight(*source->getBlock()))
      return false;
  }
  for (Operand &use : v->uses()) {
    if (BlockEdge *edge = use.getEdge()) {
      if (loops.contains(*l, *edge->source) && edge->dest->arguments[use.number] != v)
        return false;
      continue;
    }
    Operation *reader = use.getOperation();
    Block *b = reader->parent;
    if (loops.contains(*l, *b) && (getLoop(*b) != l || !target.foldsReload(*reader, use.number)))
      return false;
  }
  return true;
}

// Survival comes first, then the uses in the body, then where the value
// arrives.
unsigned Allocator::loopEntryRegister(ArrayRef<unsigned> candidates, const RegUnits &avoid_units,
                                      const DenseMap<unsigned, double> &uses,
                                      const SmallScanMap<unsigned, double> &incoming, const RegUnits &reserved_units) {
  if (candidates.empty())
    return 0;
  SmallVector<unsigned, 16> pool;
  for (unsigned reg : candidates)
    if (!clobbered(avoid_units, reg))
      pool.push_back(reg);
  if (pool.empty())
    pool.assign(candidates.begin(), candidates.end());
  SmallVector<unsigned, 16> preferred;
  for (unsigned reg : pool)
    if (uses.lookup(reg) > 0)
      preferred.push_back(reg);
  if (!preferred.empty()) {
    double best_weight = 0;
    for (unsigned reg : preferred)
      best_weight = std::max(best_weight, uses.lookup(reg));
    pool.clear();
    for (unsigned reg : preferred)
      if (uses.lookup(reg) == best_weight)
        pool.push_back(reg);
  } else {
    // Without a preference of its own, the value leaves the registers that
    // other loop values want every round, even the one it arrives in.
    SmallVector<unsigned, 16> unwanted;
    for (unsigned reg : pool)
      if (!clobbered(reserved_units, reg))
        unwanted.push_back(reg);
    if (!unwanted.empty())
      pool = unwanted;
  }
  auto key = [&](unsigned reg) {
    auto it = incoming.find(reg);
    return std::make_pair(it == incoming.end() ? 0.0 : it->second, !clobbered(reserved_units, reg));
  };
  unsigned best = pool.front();
  for (unsigned reg : pool)
    if (key(reg) > key(best))
      best = reg;
  return best;
}

// A value that lives in and is worth turning out for something needed
// distance from here: the value used furthest away yields, and only when it
// is used further away than the one that asks for its register. Among
// values not needed before the loop is left, one in a register the asker
// arrives in yields first. An unsaved register counts as one whose value is
// used furthest away.
std::optional<std::pair<Value *, unsigned>> Allocator::displacedLiveIn(EntryLocations &state,
                                                                       const FlowCursor &next_uses, unsigned reg_class,
                                                                       const RegUnits &assigned_units,
                                                                       const RegUnits &avoid_units, int64_t distance,
                                                                       const RegUnits &preferred_units) {
  DenseMap<unsigned, Value *> occupants;
  for (auto &[v, reg] : state.reg_of)
    occupants[reg] = v;
  std::optional<std::pair<Value *, unsigned>> victim;
  std::tuple<bool, int64_t, unsigned> best;
  for (PhysReg reg : getMembers(reg_class)) {
    if (clobbered(avoid_units, reg))
      continue;
    Value *v = occupants.lookup(reg);
    if (!v || v->getBlock() == &next_uses.getBlock())
      continue;
    // An aliasing register still holds something else.
    if (!available(assigned_units & ~units(reg), reg))
      continue;
    int64_t value_distance = nextUseDistance(next_uses, v);
    if (value_distance <= distance)
      continue;
    std::tuple<bool, int64_t, unsigned> key(value_distance >= FlowInfo::loop_exit_penalty &&
                                                clobbered(preferred_units, reg),
                                            value_distance, value_order.lookup(v));
    if (!victim || key > best) {
      best = key;
      victim = {v, reg};
    }
  }
  if (!victim || !std::get<0>(best))
    if (const Unsaved u = cheapestUnsaved(const_cast<Block &>(next_uses.getBlock()), reg_class, avoid_units); u.reg)
      return std::pair<Value *, unsigned>(nullptr, u.reg);
  return victim;
}

// The stores into the slot of a loop header argument and the reloads at its
// next uses, in weighted instructions, were it kept in memory. Passing the
// argument itself stores nothing, nor does a value that arrives in the slot it
// shares.
double Allocator::argumentMemoryCost(Block &b, Value *argument, const FlowCursor &next_uses) {
  auto carried_it = carried.find(argument);
  double writes = 0.0;
  for (BlockEdge *edge : b.ins) {
    Value *passed = edge->operands[argument->number]->get();
    if (isArbitrary(passed) || passed == argument || (carried_it != carried.end() && passed == carried_it->second.v))
      continue;
    const AllocState *exit = exitState(*edge->source);
    if (exit && exit->isInMemory(passed) && !exit->current.contains(passed) && leaderOf(passed) == leaderOf(argument))
      continue;
    writes += edgeWeight(*edge);
  }
  return 2.0 * (writes + next_uses.lookahead(*argument).use_weight);
}

// What turning a dormant value out of its register at a loop entry costs:
// its store, unless it has a stack copy, and its restores behind the loop,
// or the recreation of a constant.
double Allocator::dormantEvictionCost(Block &b, EntryLocations &state, const FlowCursor &next_uses, Value *v) {
  FlowSummary ahead = next_uses.lookahead(*v);
  if (isRematerializable(v))
    return ahead.use_weight;
  double store = state.in_memory.contains(v) ? 0.0 : std::min(weight(*v->getBlock()), weight(b));
  return 2.0 * (store + ahead.use_weight);
}

// Give a loop header argument the register of a dormant value that lives in
// where that costs less than keeping the argument in memory. The budget of
// the loop entry leaves no room for another value that is only needed behind
// the loop, but such a value holds a register already: exchanging the two
// does not add to the pressure of the loop. An unsaved register may cost less.
// Returns the register, or 0.
unsigned Allocator::exchangeDormantLiveIn(Block &b, EntryLocations &state, const FlowCursor &next_uses, Value *argument,
                                          unsigned reg_class, const RegUnits &assigned_units) {
  double cost = argumentMemoryCost(b, argument, next_uses);
  // Living through all of the loop, the argument would lose any register
  // the loop overwrites.
  const RegUnits &avoid_units = loopClobbers(*getLoop(b));
  DenseMap<unsigned, Value *> occupants;
  for (auto &[v, reg] : state.reg_of)
    occupants[reg] = v;
  std::pair<double, unsigned> best;
  Value *victim = nullptr;
  unsigned victim_reg = 0;
  for (PhysReg reg : getMembers(reg_class)) {
    if (clobbered(avoid_units, reg))
      continue;
    Value *v = occupants.lookup(reg);
    if (!v || v->owner == &b || v->getBlock() == &b || nextUseDistance(next_uses, v) < FlowInfo::loop_exit_penalty)
      continue;
    // An aliasing register still holds something else.
    if (!available(assigned_units & ~units(reg), reg))
      continue;
    std::pair<double, unsigned> key(dormantEvictionCost(b, state, next_uses, v), value_order.lookup(v));
    if (key.first < cost && (!victim || key < best)) {
      best = key;
      victim = v;
      victim_reg = reg;
    }
  }
  if (const Unsaved u = cheapestUnsaved(b, reg_class, avoid_units);
      u.reg && u.cost < cost && (!victim || u.cost <= best.first)) {
    save(b, u.reg);
    return u.reg;
  }
  if (!victim)
    return 0;
  state.reg_of.erase(victim);
  yieldRegister(state, victim);
  return victim_reg;
}

// The values of a loop entry are placed one by one, and a value whose register
// is taken takes that of another, which may be free again by the time the
// taker is turned out. Now that all have a place, let values exchange their
// registers, or move to a free one, as long as that saves copies on the
// allocated edges and in front of the uses in fixed registers. No value moves
// to a register that the loop overwrites.
void Allocator::exchangeLoopEntryRegisters(Block &b, EntryLocations &state, const FlowCursor &next_uses) {
  struct Resident {
    Value *v;
    unsigned reg;
    unsigned reg_class;
    RegUnits avoid_units;
    SmallScanMap<unsigned, double> savings;

    double saved(unsigned r) const { return savings.lookup(r); }
  };
  SmallVector<Resident, 16> residents;
  DenseMap<unsigned, unsigned> occupants;
  bool displaced = false;
  for (auto &[v, reg] : state.reg_of) {
    if (v->type.kind != Constraint::RegClass)
      continue;
    Resident r{v, reg, unsigned(v->type.reg_class), {}, incomingRegisters(b, v)};
    displaced |= !r.savings.empty() && !r.savings.contains(reg);
    occupants[reg] = residents.size();
    residents.push_back(std::move(r));
  }
  if (!displaced)
    return;
  for (Resident &r : residents) {
    FlowSummary ahead = next_uses.lookahead(*r.v);
    SmallVector<FlowHint, 8> hints(ahead.hints.begin(), ahead.hints.end());
    if (r.v->owner == &b) {
      auto [units, carried] = carriedPreferences(b, r.v);
      append_range(hints, carried);
      r.avoid_units = loopEntryClobbers(b, ahead.affinity_clobbers | units);
    } else {
      r.avoid_units = loopEntryClobbers(b, ahead.may_clobber);
    }
    // A use in a register that the loop overwrites is served on the first
    // round only.
    for (const FlowHint &hint : hints)
      if (!clobbered(r.avoid_units, hint.reg))
        r.savings[hint.reg] += hint.weight;
  }
  // Whether r may be in reg, as far as the loop overwrites it.
  auto survives = [this](const Resident &r, unsigned reg) {
    return !clobbered(r.avoid_units, reg) || clobbered(r.avoid_units, r.reg);
  };
  double least = 1e-6 * weight(b);
  // Each exchange saves something, so this ends; the bound is for rounding.
  for (unsigned round = 0; round != residents.size(); ++round) {
    Resident *best_mover = nullptr, *best_other = nullptr;
    unsigned best_reg = 0;
    double best = least;
    RegUnits assigned = assignedUnits(state) | unallocatable_units;
    for (Resident &r : residents)
      for (auto &[reg, weight] : r.savings) {
        if (reg == r.reg || !contains(r.reg_class, reg) || !survives(r, reg))
          continue;
        double gain = weight - r.saved(r.reg);
        Resident *other = nullptr;
        if (auto it = occupants.find(reg); it != occupants.end()) {
          other = &residents[it->second];
          if (!contains(other->reg_class, r.reg) || !survives(*other, r.reg))
            continue;
          gain += other->saved(r.reg) - other->saved(reg);
        } else if (!available(assigned & ~units(r.reg), reg)) {
          continue;
        }
        if (gain > best) {
          best = gain;
          best_mover = &r;
          best_other = other;
          best_reg = reg;
        }
      }
    if (!best_mover)
      break;
    occupants.erase(best_mover->reg);
    if (best_other) {
      best_other->reg = best_mover->reg;
      state.reg_of[best_other->v] = best_other->reg;
      occupants[best_other->reg] = best_other - residents.data();
    }
    best_mover->reg = best_reg;
    state.reg_of[best_mover->v] = best_reg;
    occupants[best_reg] = best_mover - residents.data();
  }
}

// Turn v out of its register, with its slot filled from the definition:
// that dominates every edge and runs once, where an edge into a loop header
// runs every round. Nothing is emitted here. A rematerializable value needs
// no slot.
void Allocator::yieldRegister(EntryLocations &state, Value *v) {
  if (isRematerializable(v))
    return;
  state.in_memory.insert(v);
  displaced.insert(v);
  stackObject(v);
}

// What the values that the edges not allocated yet will carry into argument
// have to survive, and where they are wanted. Those are the back edges of a
// loop, typically, and the value one carries is best in the register of the
// argument.
std::pair<RegUnits, SmallVector<FlowHint, 4>> Allocator::carriedPreferences(Block &b, Value *argument) {
  RegUnits units;
  SmallVector<FlowHint, 4> hints;
  for (BlockEdge *edge : b.ins) {
    if (exitState(*edge->source))
      continue;
    Value *v = edge->operands[argument->number]->get();
    Operation *definition = v->getDefiningOperation();
    if (!definition)
      continue;
    FlowCursor carried_cursor = cursor(*definition->parent);
    carried_cursor.move(*definition);
    FlowSummary carried_ahead = carried_cursor.lookahead(*v);
    units |= carried_ahead.may_clobber;
    // A tied result is defined in the register of the operand it overwrites,
    // so where that operand dies, the register has to survive its life too.
    // Across a clobber the operand is copied anyway.
    ArrayRef<Operation *> operations = definition->parent->operations;
    unsigned index = indexOf(*definition);
    for (Value *result = v; result->type.tied_to >= 0;) {
      Operation &op = *operations[index];
      Value *source = op.operands[result->type.tied_to]->get();
      Operation *source_definition = source->getDefiningOperation();
      int64_t at = flow->getPosition(op);
      if (!source_definition || source_definition->parent != op.parent || at < 0 ||
          any_of(
              source->uses(),
              [&](Operand &use) {
                Operation *reader = use.getOperation();
                if (!reader || reader->parent != op.parent)
                  return true;
                int64_t read_at = flow->getPosition(*reader);
                return read_at < 0 || read_at > at;
              }))
        break;
      while (operations[--index] != source_definition && !operations[index]->hasTrait(Trait::Clobbers))
        ;
      if (operations[index] != source_definition)
        break;
      FlowCursor source_cursor = cursor(*op.parent);
      source_cursor.move(*source_definition);
      units |= source_cursor.lookahead(*source).may_clobber;
      result = source;
    }
    // A register the carried value cannot keep until the back edge is no
    // preference for the argument: the copy happens either way.
    for (const FlowHint &hint : carried_ahead.hints)
      if (!clobbered(carried_ahead.may_clobber, hint.reg))
        hints.push_back(hint);
  }
  return {units, hints};
}

// How often Edge runs, by block frequency and branch probability.
double Allocator::edgeWeight(BlockEdge &edge) {
  Block &source = *edge.source;
  unsigned slot = find(source.outs, &edge) - source.outs.begin();
  return weight(source) * probabilities.get(source)[slot];
}

// Whether Edge enters a loop header from inside its loop.
bool Allocator::isBackEdge(BlockEdge &edge) {
  const Loop *l = getLoop(*edge.dest);
  return l->depth > 0 && l->getHeader() == edge.dest && loops.contains(*l, *edge.source);
}

// The registers of the allocated loop headers that argument feeds on back
// edges, each with the frequency of its edge.
SmallVector<std::pair<unsigned, double>, 2> Allocator::headerRegisters(Value *argument) {
  SmallVector<std::pair<unsigned, double>, 2> found;
  for (Operand &use : argument->uses()) {
    BlockEdge *edge = use.getEdge();
    if (!edge)
      continue;
    const AllocState *boundary = entryState(*edge->dest);
    if (!boundary || !isBackEdge(*edge))
      continue;
    if (unsigned reg = boundary->getRegister(edge->dest->arguments[use.number]))
      found.push_back({reg, edgeWeight(*edge)});
  }
  return found;
}

// The known registers that the value of a join feeds on back edges: the
// header has chosen a location, and the join should keep the value there.
// With onward, also those of the arguments it is passed to in blocks not
// allocated yet.
SmallVector<FlowHint, 2> Allocator::allocatedHeaderPreferences(Value *argument, bool onward) {
  unsigned stamp = entry_states.size() + 1;
  auto *cached = onward ? &onward_preferences[argument] : nullptr;
  if (cached && cached->first == stamp)
    return cached->second;
  SmallVector<FlowHint, 2> hints;
  Block &b = *cast<Block>(argument->owner);
  const Loop *l = getLoop(b);
  // The carried value of a header is no preference for the definition in
  // front of the loop; one that the loop passes round unchanged is.
  if (l->depth && l->getHeader() == &b && any_of(b.ins, [&](BlockEdge *edge) {
        return isBackEdge(*edge) && edge->operands[argument->number]->get() != argument;
      }))
    return hints;
  for (auto &[reg, weight] : headerRegisters(argument))
    hints.push_back({reg, 0, weight});
  if (!onward)
    return hints;
  for (Operand &use : argument->uses()) {
    BlockEdge *edge = use.getEdge();
    if (!edge || edge->dest == &b || entryState(*edge->dest))
      continue;
    for (const FlowHint &hint : allocatedHeaderPreferences(edge->dest->arguments[use.number]))
      hints.push_back({hint.reg, 0, std::min(edgeWeight(*edge), hint.weight)});
  }
  *cached = {stamp, hints};
  return hints;
}

// The register a block argument gets, or 0 to put it in memory. An ordinary
// join chooses among the incoming locations, by edge frequency and by the
// known destinations in loop headers. With an unknown back edge the
// preferences of the body decide first.
unsigned Allocator::argumentRegister(Block &b, Value *argument, const RegUnits &assigned_units,
                                     const RegUnits &reserved_units) {
  unsigned reg_class = argument->type.reg_class;
  SmallScanMap<unsigned, double> incoming = incomingRegisters(b, argument);
  if (any_of(b.ins, [&](BlockEdge *edge) { return !exitState(*edge->source); })) {
    FlowSummary ahead = cursor(b).lookahead(*argument);
    auto [carried_units, carried_hints] = carriedPreferences(b, argument);
    RegUnits avoid_units = ahead.affinity_clobbers | carried_units;
    DenseMap<unsigned, double> votes;
    for (const FlowHint &hint : carried_hints)
      votes[hint.reg] += hint.weight;
    for (const FlowHint &hint : ahead.hints)
      votes[hint.reg] += hint.weight;
    SmallVector<unsigned, 16> candidates;
    for (PhysReg reg : getMembers(reg_class))
      if (available(assigned_units, reg))
        candidates.push_back(reg);
    return loopEntryRegister(candidates, loopEntryClobbers(b, avoid_units), votes, incoming, reserved_units);
  }
  // An ordinary boundary reconciles where values are; it does not reload a
  // value because a later use would like it in a register.
  if (incoming.empty())
    return 0;
  // Each register saves the copies on the edges the argument arrives in it on
  // and those in front of what reads or carries it there, where it stays that
  // long. A header location that is lost before the back edge saves no copy.
  FlowSummary ahead = cursor(b).lookahead(*argument);
  SmallScanMap<unsigned, double> saved = incoming;
  for (const FlowHint &hint : allocatedHeaderPreferences(argument))
    if (incoming.contains(hint.reg) && !clobbered(ahead.may_clobber, hint.reg))
      saved[hint.reg] += hint.weight;
  for (const FlowHint &hint : ahead.hints)
    if (hint.distance < FlowInfo::loop_exit_penalty && !clobbered(ahead.may_clobber, hint.reg))
      saved[hint.reg] += hint.weight;
  // On a tie a register it arrives in wins.
  auto key = [&](unsigned reg) { return std::make_pair(saved.lookup(reg), incoming.contains(reg)); };
  unsigned best = 0;
  for (PhysReg reg : getMembers(reg_class))
    if (saved.contains(reg) && available(assigned_units, reg) && (!best || key(reg) > key(best)))
      best = reg;
  if (best)
    return best;
  // Two arguments may share one incoming value, or different predecessors
  // use one register for different values: a copy keeps the value in a
  // register if a compatible one is free.
  return availableFromClass(assigned_units, reg_class);
}

// Whether an allocated edge into b has the value it passes to argument
// outside memory, and so would store it into the slot of the argument if
// that went to memory.
bool Allocator::storedOnSomeEdge(Block &b, Value *argument) {
  return any_of(b.ins, [&](BlockEdge *edge) {
    const AllocState *exit = exitState(*edge->source);
    Value *v = edge->operands[argument->number]->get();
    return exit && !isArbitrary(v) && !exit->isInMemory(v);
  });
}
