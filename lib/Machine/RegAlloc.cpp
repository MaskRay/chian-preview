//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Register allocation of scheduled MIR in one walk over the blocks, with a
// lookahead that never changes and local decisions about what to spill. This
// file holds the bookkeeping of registers and the preferences of a
// definition: the register its uses vote for and the registers it should
// keep clear of.
//
//===----------------------------------------------------------------------===//

#include "Machine/RegAllocImpl.h"

namespace lamvil::mir {
RegAllocTarget::~RegAllocTarget() = default;

// The parts of their values that two swapped operands read go with the
// values; a tie stays with its position.
static void swapViews(Operation &op, unsigned index0, unsigned index1) {
  Constraint &first = op.operands[index0]->c;
  Constraint &second = op.operands[index1]->c;
  if (first.kind != Constraint::RegClass || second.kind != Constraint::RegClass)
    return;
  if (first.sub_reg == second.sub_reg)
    return;
  std::swap(first.reg_class, second.reg_class);
  std::swap(first.sub_reg, second.sub_reg);
}

void RegAllocTarget::commute(Operation &op, const Commutation &swap) {
  Operand &operand0 = *op.operands[swap.index0];
  Operand &operand1 = *op.operands[swap.index1];
  Value *value0 = operand0.get();
  Value *value1 = operand1.get();
  operand0.set(value1);
  operand1.set(value0);
  swapViews(op, swap.index0, swap.index1);
}

Constraint RegAllocTarget::getStandInType(const Value &v, unsigned reg_class) {
  Constraint result = Constraint::regClass(reg_class);
  if (v.type.isRegister())
    result.sub_reg = v.type.sub_reg;
  return result;
}

Operation &topOf(Block &b) {
  for (Operation *op : b.operations)
    if (!op->hasTrait(Trait::Unscheduled))
      return *op;
  unreachable("block holds no instruction");
}

Operation &SpillPoint::getInsertionPoint() const {
  // Frame setup may have been inserted since this point was saved.
  if (!after || after->hasTrait(Trait::Unscheduled))
    return topOf(*b);
  return *b->operations[indexOf(*after) + 1];
}

unsigned indexOf(const Operation &op) {
  auto &operations = op.parent->operations;
  return find(operations, &op) - operations.begin();
}

// Whether an operation behind op in its block reads original or a value that
// stands in for it.
bool Allocator::readLater(Value *original, Operation &op) {
  Block *b = op.parent;
  DenseSet<Operation *> readers;
  auto add = [&](Value *v) {
    if (origin(v) != original)
      return;
    for (Operand &use : v->uses())
      if (Operation *reader = use.getOperation())
        if (reader != &op && reader->parent == b)
          readers.insert(reader);
  };
  add(original);
  auto it = stand_ins.find(original);
  if (it != stand_ins.end())
    for (Value *v : it->second)
      add(v);
  if (readers.empty())
    return false;
  for (Operation *later : ArrayRef<Operation *>(b->operations).drop_front(indexOf(op) + 1))
    if (readers.contains(later))
      return true;
  return false;
}

// Whether op reads a slot that values are spilled to: by the time op would be
// repeated another value may be there. Taking the address of a slot is no read.
static bool readsSpillSlot(const Operation &op) {
  if (!op.name->findSpec(OperandSpec::ReadState))
    return false;
  return any_of(ArrayRef(op.props, op.name->fields.size()), [](const Property &p) {
    const ConstantAddress &address = p.address.address;
    return p.address.has_address && address.object && !address.object->has_incoming_offset;
  });
}

// Whether recreating v is cheaper and safer than storing it: one register
// result, no other result that is read, and no operand but a state that
// orders nothing.
bool isRematerializable(const Value *v) {
  const Operation *op = v->getDefiningOperation();
  if (!op || v->type.kind != Constraint::RegClass ||
      op->hasTrait(Trait::Clobbers | Trait::Distinct | Trait::SlowerThanReload))
    return false;
  for (Value *result : op->results) {
    if (result == v)
      continue;
    if (result->hasUses() || !(result->type.isState() || op->hasTrait(Trait::Rematerializable)))
      return false;
  }
  for (Operand *o : op->operands) {
    Value *read = o->get();
    if (!read || !read->type.isState() || !(isArbitrary(read) || isFrameReady(read)))
      return false;
  }
  return op->operands.empty() || !readsSpillSlot(*op);
}

void Allocator::assignRegister(RegAllocState &s, Value *v, unsigned reg) {
  const RegUnits &reg_units = units(reg);
  assert(!s.assigned_units.intersects(reg_units));
  Value *original = origin(v);
  forEachUnit(reg_units, [&](unsigned unit) {
    assert(!s.reg_unit2_value[unit]);
    s.reg_unit2_value[unit] = original;
  });
  s.assigned_units |= reg_units;
  s.reg_of[original] = reg;
  s.current[original] = v;
  Constraint &type = v->type;
  if (type.kind == Constraint::RegClass) {
    // A value keeps one register for its whole life.
    assert(type.reg == 0 || type.reg == reg);
    if (original != v)
      setRegister(v, reg);
    else
      type.reg = reg;
  } else {
    assert(type.kind == Constraint::FixedReg && type.reg == reg);
  }
}

// Where an operand of Class reloads Original: in the value's own class where
// that is smaller.
unsigned Allocator::reloadClass(Value *original, unsigned reg_class) {
  unsigned home = target.getCopyClass(*original);
  if (home != no_class && home != reg_class && isSubClass(home, reg_class))
    return home;
  return reg_class;
}

// Copy v from reg, outside the class an operand asks for, into a register
// inside it, in front of the operation. The copy lives for this operand only.
std::pair<Value *, unsigned> Allocator::copyIntoClass(RegAllocState &s, Operation &op, ArrayRef<Operand *> operands,
                                                      Operand &o, Value *v, unsigned reg, unsigned reg_class,
                                                      SortedValueSet &pinned,
                                                      std::vector<std::pair<Value *, unsigned>> &dying) {
  unsigned target_reg = takeRegister(s, reg_class, op, pinned);
  Value *copy = copyValue(s, v, op, reg_class);
  if (o.last_use) {
    // By origin: an operand in no register yet may name the value as it was
    // before a reload.
    Operand *remaining = nullptr;
    for (Operand *other : operands)
      if (other != &o && other->get()->type.isRegister() && origin(other->get()) == origin(v))
        remaining = other;
    // The value dies at a later operand that reads it instead. The earlier
    // ones are in place: with them only, it dies once every operand is.
    if (!remaining)
      freeRegister(s, v, reg);
    else if (remaining->number > o.number)
      remaining->last_use = true;
    else
      dying.push_back({v, reg});
  }
  o.set(copy);
  assignRegister(s, copy, target_reg);
  pinned.insert(copy);
  o.last_use = true;
  return {copy, target_reg};
}

void Allocator::freeRegister(RegAllocState &s, Value *v, unsigned reg) {
  const RegUnits &reg_units = units(reg);
  assert(contains(s.assigned_units, reg_units));
  Value *original = origin(v);
  forEachUnit(reg_units, [&](unsigned unit) {
    assert(s.reg_unit2_value[unit] == original);
    s.reg_unit2_value[unit] = nullptr;
  });
  s.assigned_units &= ~reg_units;
  if (s.getRegister(original) == reg) {
    s.reg_of.erase(original);
    s.current.erase(original);
  }
}

// Move the mark of each last use to a tied operand that reads the value too.
static void preferTiedLastUses(Operation &op) {
  for (Operand *o : op.operands) {
    const Constraint &c = o->c;
    if (c.kind != Constraint::RegClass || c.tied_to < 0 || o->last_use)
      continue;
    const Constraint &tied = op.results[c.tied_to]->type;
    if (tied.kind != Constraint::RegClass)
      continue;
    for (Operand *other : op.operands)
      if (other->last_use && other->get() == o->get()) {
        other->last_use = false;
        o->last_use = true;
        break;
      }
  }
}

// Mark the operands that read their value for the last time in b. Of several
// operands of one operation that read the same value the rightmost is marked,
// unless one of them is tied to a result that is not early clobber: then that
// one is, so that the result may take the register over.
void Allocator::markLastUses(Block &b) {
  seen_below.clear();
  for (Value *v : live->getLiveOut(b))
    seen_below.insert(v);
  for (Operation *op : reverse(b.operations)) {
    bool repeated = false;
    for (Operand *o : reverse(op->operands)) {
      Value *v = o->get();
      o->last_use = v && seen_below.insert(v);
      repeated |= v && !o->last_use;
    }
    if (repeated && op->operands.size() > 1)
      preferTiedLastUses(*op);
  }
}

unsigned Allocator::desiredRegister(RegAllocState &s, Value *result) { return desire(s, result).first; }

// The register result would best be in and how strongly its uses vote for
// it, in weighted uses: infinite for a fixed result.
std::pair<unsigned, double> Allocator::desire(RegAllocState &s, Value *result) {
  const Constraint &c = result->type;
  if (c.kind == Constraint::FixedReg)
    return {c.reg, infinity};
  if (c.kind != Constraint::RegClass)
    return {0, 0.0};
  FlowSummary ahead = s.next_uses.lookahead(*result);
  SmallScanMap<unsigned, double> edge_votes;
  bool through_header = false;
  for (Operand &use : result->uses()) {
    BlockEdge *edge = use.getEdge();
    if (!edge)
      continue;
    AllocState *boundary = entryState(*edge->dest);
    Value *target_value = edge->dest->arguments[use.number];
    unsigned target_reg = boundary ? boundary->getRegister(target_value) : 0;
    if (target_reg && contains(c.reg_class, target_reg)) {
      edge_votes[target_reg] += weight(*edge->source);
      through_header |= boundary && edge->source == &s.b && isBackEdge(*edge);
    } else if (!boundary && edge->dest->ins.size() > 1 && target_value->type.kind == Constraint::RegClass) {
      // The home of a join is not known until its first arm is allocated; the
      // loop header behind it, or behind the block it passes the value on
      // to, guides the definitions before that.
      FlowSummary target_ahead = cursor(*edge->dest).lookahead(*target_value);
      for (const FlowHint &hint : allocatedHeaderPreferences(target_value, true)) {
        if (contains(c.reg_class, hint.reg) && !clobbered(target_ahead.may_clobber, hint.reg)) {
          edge_votes[hint.reg] += std::min(edgeWeight(*edge), hint.weight);
          through_header |= edge->source == &s.b;
        }
      }
    }
  }
  // The uses past the block are the header argument's, which the header has
  // weighed when it chose its register.
  int64_t to_end = s.next_uses.getDistanceToEnd();
  SmallScanMap<unsigned, double> votes;
  DenseMap<unsigned, int64_t> distances;
  for (const FlowHint &hint : ahead.hints) {
    if (through_header && hint.distance >= to_end)
      continue;
    if (contains(c.reg_class, hint.reg))
      votes[hint.reg] = hint.weight;
    distances[hint.reg] = hint.distance;
  }
  for (auto &[reg, weight] : edge_votes)
    votes[reg] += weight;
  unsigned best = 0;
  double best_votes = 0.0;
  for (auto &[reg, weight] : votes) {
    if (best) {
      int64_t distance = distances.lookup(reg);
      int64_t best_distance = distances.lookup(best);
      auto name = [&](unsigned reg) { return std::string_view(f.register_names[reg]); };
      if (std::make_tuple(-weight, distance, name(reg)) >= std::make_tuple(-best_votes, best_distance, name(best)))
        continue;
    }
    best = reg;
    best_votes = weight;
  }
  auto inherited = s.tied_preferences.find(result);
  if (inherited != s.tied_preferences.end() && inherited->second.second >= best_votes)
    return inherited->second;
  if (best && contains(c.reg_class, best))
    return {best, best_votes};
  return {0, 0.0};
}

// Pass known edge destinations backwards through dying tied operands, and
// through the dying operands that the tied one commutes with.
void Allocator::inheritTiedPreferences(RegAllocState &s) {
  double block_weight = weight(s.b);
  for (Operation *op : reverse(s.b.operations)) {
    for (unsigned index = 0, e = op->operands.size(); index != e; ++index) {
      const Constraint &c = op->operands[index]->c;
      if (c.kind != Constraint::RegClass || c.tied_to < 0)
        continue;
      SmallVector<Operand *, 3> candidates = {op->operands[index]};
      SmallVector<Commutation, 4> swaps;
      target.getCommutations(*op, swaps);
      for (const Commutation &swap : swaps) {
        if (swap.index0 == index)
          candidates.push_back(op->operands[swap.index1]);
        else if (swap.index1 == index)
          candidates.push_back(op->operands[swap.index0]);
      }
      unsigned reg = 0;
      double strength = 0.0;
      for (Operand *o : candidates) {
        if (!o->last_use)
          continue;
        Value *v = o->get();
        if (v->type.kind != Constraint::RegClass)
          continue;
        if (!reg) {
          std::tie(reg, strength) = desire(s, op->results[c.tied_to]);
          if (!reg)
            break;
        }
        if (contains(v->type.reg_class, reg))
          s.tied_preferences[v] = {reg, std::min(strength, block_weight)};
      }
    }
  }
}

// Whether a tied result can just take over the register of its operand, which
// dies here. A copy is only worth making when it lands the result somewhere
// better: in a register the operand may not stay in, or in the one a later
// fixed use wants and can still have.
bool Allocator::tieCoalesces(RegAllocState &s, const Constraint &tied, const RegUnits &tied_avoid_units,
                             unsigned current_reg, unsigned desired_reg, double desired_weight) {
  if (!current_reg)
    return false;
  if (clobbered(tied_avoid_units, current_reg) && survivorExists(tied_avoid_units, tied.reg_class))
    return false;
  if (!contains(tied.reg_class, current_reg))
    return false;
  if (!desired_reg || desired_reg == current_reg)
    return true;
  // The copy runs as often as the operation: a use that wants the result
  // elsewhere has to run as often to pay for it.
  if (desired_weight < weight(s.b))
    return true;
  return !available(s.assigned_units, desired_reg);
}

bool Allocator::survivorExists(const RegUnits &avoid_units, unsigned reg_class) {
  for (PhysReg reg : getMembers(reg_class))
    if (!clobbered(avoid_units, reg))
      return true;
  return false;
}

// Whether recreating v, which s.B defines and which costs more than a copy,
// behind the calls costs more than saving a register that they preserve.
bool Allocator::outlastsCalls(RegAllocState &s, Value *v) {
  constexpr double save_and_restore = 2.0;
  return target.getRecreationCost(*v) > 1.0 && v->getBlock() == &s.b && calls_ahead.contains(&s.b) &&
         laterReloads(s, v, *v->getDefiningOperation()) >= save_and_restore * weight(f.getEntry());
}

// The units a definition of v should keep clear of. Most constants are cheap
// to recreate; one that a loop entry or many reads behind calls would recreate
// is not.
RegUnits Allocator::avoidUnits(RegAllocState &s, Value *v) {
  Value *original = origin(v);
  bool rematerializable = isRematerializable(original);
  if (rematerializable &&
      (!loop_rematerialization.contains(original) ||
       rematerializationCost(s, original) <= 4.0 * weight(*original->getBlock())) &&
      !outlastsCalls(s, original))
    return RegUnits();
  FlowSummary ahead = s.next_uses.lookahead(*original);
  return rematerializable ? ahead.may_clobber : ahead.affinity_clobbers;
}

// What the results that v hands its register to must avoid: a value read
// once, by a tied operand of an operation of this block, passes its register
// to that result, and that one perhaps on to the next.
RegUnits Allocator::tiedChainAvoidUnits(RegAllocState &s, Value *v) {
  constexpr unsigned tied_chain_depth = 4;
  RegUnits units;
  Value *current = v;
  auto position_of = [&](Operation *op) { return std::max<int64_t>(flow->getPosition(*op), 0); };
  for (unsigned i = 0; i != tied_chain_depth; ++i) {
    Operand *last = nullptr;
    for (Operand &use : current->uses()) {
      Operation *reader = use.getOperation();
      if (!reader || reader->parent != &s.b) {
        last = nullptr;
        break;
      }
      if (!last || position_of(reader) > position_of(last->getOperation()))
        last = &use;
    }
    if (!last)
      break;
    Operation *op = last->getOperation();
    const Constraint &c = last->c;
    if (c.kind != Constraint::RegClass || c.tied_to < 0)
      break;
    if (any_of(current->uses(), [&](Operand &use) { return &use != last && use.getOperation() == op; }))
      break;
    current = op->results[c.tied_to];
    if (current->type.kind != Constraint::RegClass)
      break;
    units |= s.next_uses.lookahead(*current).affinity_clobbers;
  }
  return units;
}

// Keep survival across block arguments from evicting a loop invariant: if no
// preferred survivor is free, use a free register that is safe for this
// value's own life.
RegUnits Allocator::fallbackClobbers(RegAllocState &s, Value *v, unsigned reg_class, const RegUnits &avoid_units) {
  if (!avoid_units.any() || getLoop(s.b)->depth == 0)
    return avoid_units;
  unsigned free = availableFromClass(s.assigned_units, reg_class, avoid_units);
  if (!free || !clobbered(avoid_units, free))
    return avoid_units;
  RegUnits actual = s.next_uses.lookahead(*v).may_clobber;
  unsigned fallback = availableFromClass(s.assigned_units, reg_class, actual);
  if (fallback && !clobbered(actual, fallback))
    return actual;
  return avoid_units;
}

// Of clobbers, those inside the loop being allocated: a value defined in a
// loop may take a register that is only clobbered after the loop is left.
RegUnits Allocator::loopLocalClobbers(RegAllocState &s, const RegUnits &clobbers) {
  const Loop *l = getLoop(s.b);
  if (!l)
    return clobbers;
  return clobbers & loopClobbers(*l);
}

// The registers op takes from a value living across it: those it clobbers and
// those it reads or writes as fixed operands.
RegUnits Allocator::operationClobbers(Operation &op) {
  RegUnits clobbers = getClobberedUnits(op);
  for (Operand *o : op.operands)
    if (o->c.kind == Constraint::FixedReg)
      clobbers |= units(o->c.reg);
  return clobbers;
}

// A free register of Class, one outside avoid_units if there is one.
unsigned Allocator::availableFromClass(const RegUnits &assigned_units, unsigned reg_class,
                                       const RegUnits &avoid_units) {
  unsigned fallback = 0;
  auto attempt = [&](unsigned reg) {
    if (!available(assigned_units, reg))
      return false;
    if (!clobbered(avoid_units, reg))
      return true;
    if (!fallback)
      fallback = reg;
    return false;
  };
  for (PhysReg reg : getMembers(reg_class))
    if (attempt(reg))
      return reg;
  return fallback;
}

// The value that names the register of v right now, which may be a reload or
// a recreation; null if v is in its slot or has to be recreated.
Value *Allocator::currentValue(RegAllocState &s, Value *v) { return s.current.lookup(origin(v)); }

// A new value with the contents of v in front of before, for a register of
// Class: a copy, or the definition executed again where that is no dearer
// than a move. A class of smaller registers takes a copy of the part they
// hold.
Value *Allocator::duplicateValue(Operation &before, Value *v, unsigned reg_class) {
  Value *original = origin(v);
  Operation *owner = original->getDefiningOperation();
  if (owner && owner->hasTrait(Trait::AsCheapAsMove) && isRematerializable(original))
    return &target.rematerialize(before, *original);
  return &target.makeCopy(before, *v, reg_class);
}
} // namespace lamvil::mir
