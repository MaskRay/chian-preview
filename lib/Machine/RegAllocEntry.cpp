//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Register allocation: where every live value is when a block starts. A
// block all of whose predecessors are allocated inherits the locations of
// one incoming edge and places its arguments; a loop entry ranks arguments
// and the values that live through together by their next use.
//
//===----------------------------------------------------------------------===//

#include "Machine/RegAllocImpl.h"

using namespace lamvil;
using namespace lamvil::mir;

RegUnits Allocator::assignedUnits(const EntryLocations &state) {
  RegUnits result;
  for (auto &[v, reg] : state.reg_of)
    result |= units(reg);
  return result;
}

Value *Allocator::leaderOf(Value *v) {
  Value *leader = spill_leader.lookup(v);
  return leader ? leader : v;
}

namespace {
// The values of a loop entry in the order they are placed: by next use, and
// among equally urgent ones those first that can still have a register a
// use of theirs prefers, which depends on what was placed before.
struct LoopEntryOrder {
  Allocator &a;
  const EntryLocations &state;
  const FlowCursor &next_uses;
  struct Entry {
    unsigned group;
    Value *v;
  };
  // Those from `first` on are still to be placed.
  SmallVector<Entry, 32> entries;
  unsigned first = 0;
  unsigned num_groups = 0;

  LoopEntryOrder(Allocator &a, const EntryLocations &state, const FlowCursor &next_uses)
      : a(a), state(state), next_uses(next_uses) {}

  void add(ArrayRef<Value *> values) {
    SmallVector<std::pair<int64_t, Value *>, 32> by_distance;
    for (Value *v : values)
      by_distance.push_back({a.nextUseDistance(next_uses, v), v});
    stable_sort(by_distance, [](const auto &l, const auto &r) { return l.first < r.first; });
    for (unsigned i = 0, e = by_distance.size(); i != e; ++i) {
      if (i == 0 || by_distance[i].first != by_distance[i - 1].first)
        ++num_groups;
      entries.push_back({num_groups, by_distance[i].second});
    }
  }

  Value *next() {
    if (first == entries.size())
      return nullptr;
    if (first + 1 == entries.size() || entries[first + 1].group != entries[first].group)
      return entries[first++].v;
    RegUnits assigned = a.assignedUnits(state) | a.unallocatable_units;
    unsigned best = first;
    auto best_key = a.loopEntryPriority(next_uses, assigned, entries[first].v);
    for (unsigned i = first + 1, e = entries.size(); i != e && entries[i].group == entries[first].group; ++i) {
      auto key = a.loopEntryPriority(next_uses, assigned, entries[i].v);
      if (key < best_key) {
        best = i;
        best_key = key;
      }
    }
    std::rotate(entries.begin() + first, entries.begin() + best, entries.begin() + best + 1);
    return entries[first++].v;
  }
};
} // namespace

// Where every live value is when b starts. Values that live in inherit the
// bundle of locations of one incoming edge. Block arguments inherit incoming
// registers where they can, without evicting what lives in. at a join and a
// loop header, a register is not kept for a rare use that would need another
// spill or reload. With an unallocated predecessor, arguments and values
// living through are ranked together by next use.
EntryLocations Allocator::computeEntryState(Block &b, const FlowCursor &next_uses) {
  EntryLocations state;
  auto place_fixed = [&] {
    for (Value *argument : blockArguments(b)) {
      assert(argument->type.kind == Constraint::FixedReg);
      state.reg_of[argument] = argument->type.reg;
    }
  };
  if (b.ins.empty()) {
    place_fixed();
    return state;
  }

  SmallVector<Value *, 32> live_ins;
  for (Value *v : live->getLiveIn(b))
    if (tracked(v))
      live_ins.push_back(v);
  BlockEdge &model_edge = joinModelEdge(b, live_ins);
  const AllocState &model = *exitState(*model_edge.source);
  bool loop_entry = any_of(b.ins, [&](BlockEdge *edge) { return !exitState(*edge->source); });
  source_locations.load(model);
  for (Value *v : live_ins) {
    unsigned inherited = source_locations.getRegister(v);
    const bool in_memory = source_locations.isInMemory(v);
    assert(inherited || in_memory || isRematerializable(v));
    if (in_memory)
      state.in_memory.insert(v);
    if (loop_entry)
      continue;
    // Reserved before any argument is placed, so that an argument takes a
    // register that is free, or takes one deliberately below.
    if (!inherited)
      continue;
    if (b.ins.size() > 1 &&
        (lostBeforeUse(b, v, inherited, next_uses) || recreatesBehindJoin(b, v, inherited, next_uses))) {
      if (!in_memory)
        yieldRegister(state, v);
    } else {
      state.reg_of.add(v, inherited);
    }
  }

  SmallVector<Value *, 8> arguments = blockArguments(b);
  RegUnits assigned_units = assignedUnits(state) | unallocatable_units;
  SmallVector<Value *, 32> entries(arguments.begin(), arguments.end());
  if (loop_entry)
    entries.append(live_ins.begin(), live_ins.end());
  LoopEntryBudget budgets;
  MapVector<Value *, RegUnits> pending_locations;
  MapVector<Value *, unsigned> homes;
  LoopEntryOrder order(*this, state, next_uses);
  unsigned next_entry = 0;
  if (loop_entry) {
    budgets = loopEntryBudgets(b, entries);
    pending_locations = loopEntryLocations(b, entries, next_uses);
    // Values that arrive in a register are placed before the arguments and
    // what is restored from memory: restoring a loop value into the register
    // of an outer one costs a store and a restore of the outer value around
    // the loop as well. A resident value keeps its register where it can.
    SmallVector<Value *, 32> resident, others;
    for (Value *v : entries) {
      unsigned home = v->owner == &b ? 0 : incomingHome(b, v);
      if (home)
        homes[v] = home;
      (home ? resident : others).push_back(v);
    }
    order.add(resident);
    order.add(others);
  } else {
    stable_sort(entries, [&](Value *l, Value *r) {
      return std::make_pair(nextUseDistance(next_uses, l), value_order.lookup(l)) <
             std::make_pair(nextUseDistance(next_uses, r), value_order.lookup(r));
    });
  }
  auto next = [&]() -> Value * {
    if (loop_entry)
      return order.next();
    return next_entry == entries.size() ? nullptr : entries[next_entry++];
  };
  auto displace = [&](const std::pair<Value *, unsigned> &displaced) {
    if (displaced.first) {
      state.reg_of.erase(displaced.first);
      yieldRegister(state, displaced.first);
    } else {
      save(b, displaced.second);
    }
    assigned_units &= ~units(displaced.second);
  };
  auto keep_slot = [&](Value *argument) {
    stackObject(argument);
    state.in_memory.insert(argument);
    filled_on_entry.insert(argument);
  };
  while (Value *argument = next()) {
    pending_locations.erase(argument);
    RegUnits reserved_units;
    for (auto &[other, units] : pending_locations)
      reserved_units |= units;
    bool own = argument->owner == &b;
    if (loop_entry && !own) {
      // A resident value that cannot keep its own register does not take
      // that of another: that would only move the cost.
      RegUnits reserved_homes;
      for (auto &[other, home] : homes)
        if (other != argument)
          reserved_homes |= units(home);
      placeLoopLiveIn(b, state, argument, next_uses, budgets, reserved_units, reserved_homes);
      assigned_units = assignedUnits(state) | unallocatable_units;
      continue;
    }
    auto carried_it = carried.find(argument);
    const CarriedValue *carried_argument = carried_it == carried.end() ? nullptr : &carried_it->second;
    bool class_argument = argument->type.kind == Constraint::RegClass;
    // The slot it shares holds its bits already: losing the register inside
    // the loop needs no store.
    if (carried_argument && model.isInMemory(carried_argument->v) &&
        spill_leader.lookup(argument) == leaderOf(carried_argument->v))
      keep_slot(argument);
    if (!carried_argument && class_argument) {
      Value *incoming = origin(model_edge.operands[argument->number]->get());
      FlowSummary ahead = next_uses.lookahead(*argument);
      // Keep the stack copy where no register avoids a later clobber.
      if (model.isInMemory(incoming) && leaderOf(argument) == leaderOf(incoming) &&
          all_of(getMembers(argument->type.reg_class),
                 [&](PhysReg reg) { return clobbered(ahead.affinity_clobbers, reg); }))
        keep_slot(argument);
    }
    if (argument->type.kind == Constraint::FixedReg) {
      // Pinned by the calling convention.
      unsigned reg = argument->type.reg;
      assert(available(assigned_units, reg));
      state.reg_of[argument] = reg;
      assigned_units |= units(reg);
      continue;
    }
    assert(class_argument);
    unsigned reg_class = argument->type.reg_class;
    SmallVector<unsigned, 2> banks;
    for (unsigned bank = 0, e = target.pressure_banks.size(); bank != e; ++bank)
      if (target.pressure_banks[bank].domain(argument->type))
        banks.push_back(bank);
    if (loop_entry && !budgets.fits(*this, banks, next_uses, argument)) {
      // The register of a dormant resident leaves the pressure of the loop
      // as it is: trade it where turning that value out costs less.
      unsigned exchanged = exchangeDormantLiveIn(b, state, next_uses, argument, reg_class, assigned_units);
      if (!exchanged) {
        demoteArgument(b, argument);
        state.in_memory.insert(argument);
        continue;
      }
      state.reg_of[argument] = exchanged;
      assigned_units = assignedUnits(state) | unallocatable_units;
      continue;
    }
    unsigned reg = argumentRegister(b, argument, assigned_units, reserved_units);
    RegUnits avoid_units;
    if (loop_entry)
      avoid_units = loopEntryClobbers(b, next_uses.lookahead(*argument).affinity_clobbers |
                                             carriedPreferences(b, argument).first);
    if (loop_entry && (!reg || clobbered(avoid_units, reg))) {
      if (auto displaced = displacedLiveIn(state, next_uses, reg_class, assigned_units, avoid_units,
                                           nextUseDistance(next_uses, argument), incomingUnits(b, argument))) {
        displace(*displaced);
        reg = argumentRegister(b, argument, assigned_units, reserved_units);
      }
    }
    if (!reg && !loop_entry && !carried_argument &&
        nextUseDistance(next_uses, argument) < FlowInfo::loop_exit_penalty && storedOnSomeEdge(b, argument)) {
      // No edge brings the argument in a register, but it is read before the
      // loop is left: in memory, an edge stores it and the read reloads it.
      // A free register costs at most the reload on the edge. Failing one, a
      // value living through that is read later gives up its register.
      reg = availableFromClass(assigned_units | reserved_units, reg_class);
      if (!reg)
        if (auto displaced = displacedLiveIn(state, next_uses, reg_class, assigned_units, reserved_units,
                                             nextUseDistance(next_uses, argument), incomingUnits(b, argument))) {
          displace(*displaced);
          reg = displaced->second;
        }
    }
    // An invariant that only fixed or tied operands read, or whose reads fold,
    // gains nothing from a header register that the loop clobbers.
    if (!reg ||
        (loop_entry && carried_argument && clobbered(avoid_units, reg) &&
         (!readsInPlace(argument, carried_argument->l) ||
          slotServesLoop(model.isInMemory(carried_argument->v), argument, carried_argument->v, carried_argument->l,
                         reg))) ||
        (b.ins.size() > 1 && !carried_argument && lostBeforeUse(b, argument, reg, next_uses))) {
      // Every predecessor stores into the slot on its way here.
      demoteArgument(b, argument);
      state.in_memory.insert(argument);
      continue;
    }
    state.reg_of[argument] = reg;
    assigned_units |= units(reg);
    if (loop_entry)
      budgets.consume(banks);
  }
  if (loop_entry)
    exchangeLoopEntryRegisters(b, state, next_uses);
  return state;
}

// Whether the register a value comes into a join of a loop in cannot reach
// a use profitably. A clobber in this block before the first read makes it
// useless. Otherwise a register is rejected only when the next reads run
// less than a quarter as often as the join and it may be clobbered.
bool Allocator::lostBeforeUse(Block &b, Value *v, unsigned reg, const FlowCursor &next_uses) {
  const Loop *l = getLoop(b);
  if (l->depth == 0 || v->type.kind != Constraint::RegClass)
    return false;
  const FlowSummary ahead = next_uses.lookahead(*v);
  if (clobbered(ahead.local_before_use, reg))
    return true;
  double use_weight = ahead.use_weight;
  if (b.outs.size() >= dispatch_successors) {
    // The nearest reader is one successor of many: the share of the rounds
    // that read the value counts.
    double share = dispatchReads(b).lookup(v);
    use_weight = std::max(use_weight, share * weight(b));
  }
  return 4 * use_weight < weight(b) && clobbered(ahead.may_clobber, reg);
}

// Whether it is cheaper to recreate v where it is read behind the join b than
// on the edges that do not bring it in a register. The calls ahead overwrite
// reg, which it would have.
bool Allocator::recreatesBehindJoin(Block &b, Value *v, unsigned reg, const FlowCursor &next_uses) {
  if (!isRematerializable(v) || !calls_ahead.contains(&b) || !clobbered(next_uses.lookahead(*v).may_clobber, reg))
    return false;
  double on_edges = 0.0;
  for (BlockEdge *edge : b.ins)
    if (!exitState(*edge->source)->getRegister(v))
      on_edges += edgeWeight(*edge);
  if (on_edges == 0.0)
    return false;
  FutureReloads behind = lookupReloads(entryReloads(v), b);
  return behind.in_memory - behind.in_register < on_edges;
}

// Of clobbers, those in the loop of B: survival counts across the hazards
// in the loop, not behind its exits.
RegUnits Allocator::loopEntryClobbers(Block &b, const RegUnits &clobbers) {
  return clobbers & loopClobbers(*getLoop(b));
}

// Among equally urgent values, those whose preferences can still be met come
// first.
std::pair<bool, unsigned> Allocator::loopEntryPriority(const FlowCursor &next_uses, const RegUnits &assigned,
                                                       Value *v) {
  FlowSummary ahead = next_uses.lookahead(*v);
  RegUnits clobbers = loopEntryClobbers(const_cast<Block &>(next_uses.getBlock()), ahead.may_clobber);
  bool preferred = any_of(ahead.hints, [&](const FlowHint &hint) {
    return available(assigned, hint.reg) && !clobbered(clobbers, hint.reg);
  });
  return {!preferred, value_order.lookup(v)};
}

// Soft reservations of the registers that the loop values still to be placed
// arrive in.
MapVector<Value *, RegUnits> Allocator::loopEntryLocations(Block &b, ArrayRef<Value *> entries,
                                                           const FlowCursor &next_uses) {
  MapVector<Value *, RegUnits> locations;
  for (Value *v : entries) {
    // Dormant values may use spare registers, but do not redirect the
    // working values of the loop.
    if (nextUseDistance(next_uses, v) >= FlowInfo::loop_exit_penalty)
      continue;
    RegUnits arrival;
    for (BlockEdge *edge : b.ins) {
      const AllocState *state = exitState(*edge->source);
      if (!state)
        continue;
      Value *incoming = v->owner == &b ? edge->operands[v->number]->get() : v;
      if (unsigned reg = state->getRegister(incoming))
        arrival |= units(reg);
    }
    locations[v] = arrival;
  }
  return locations;
}

bool LoopEntryBudget::fits(Allocator &a, ArrayRef<unsigned> banks, const FlowCursor &next_uses, Value *v) const {
  return a.nextUseDistance(next_uses, v) < FlowInfo::loop_exit_penalty ||
         all_of(banks, [&](unsigned bank) { return remaining[bank] > 0; });
}

void LoopEntryBudget::consume(ArrayRef<unsigned> banks) {
  for (unsigned bank : banks)
    --remaining[bank];
}

// Reserve the demand of the loop before values that are only needed behind
// the loop are admitted.
LoopEntryBudget Allocator::loopEntryBudgets(Block &b, ArrayRef<Value *> entries) {
  const Loop *l = getLoop(b);
  ArrayRef<unsigned> peak = loop_pressure[l->number];
  LoopEntryBudget budgets;
  for (unsigned bank = 0, e = target.pressure_banks.size(); bank != e; ++bank) {
    const PressureBank &pb = target.pressure_banks[bank];
    int incoming = count_if(entries, [&](Value *v) {
      return pb.domain(v->type) && (v->owner == &b || !loops.contains(*l, *v->getBlock()));
    });
    int peak_count = peak.empty() ? 0 : int(peak[bank]);
    int internal = std::max(0, peak_count - incoming);
    const int num_unsaved = std::popcount((pb.registers & unsaved).bits);
    budgets.remaining.push_back(std::max(0, int(pb.getCapacity()) - num_unsaved - internal));
  }
  return budgets;
}
