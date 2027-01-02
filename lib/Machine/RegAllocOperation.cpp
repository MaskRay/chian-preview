//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Register allocation of one operation: its fixed and tied operands get
// their registers first, then the operands of a class, then the results.
//
//===----------------------------------------------------------------------===//

#include "Machine/RegAllocImpl.h"

using namespace lamvil;
using namespace lamvil::mir;

static bool isRegisterOperand(const Constraint &c) {
  return c.kind == Constraint::RegClass || c.kind == Constraint::FixedReg;
}

// Pin the operands in fixed registers and the tied operands.
void Allocator::pinFixedAndTied(RegAllocState &s, Operation &op, unsigned num_constraints, SortedValueSet &pinned) {
  ArrayRef<Operand *> operands = op.operands;
  RegUnits fixed_units;
  for (unsigned index = 0; index != num_constraints; ++index) {
    Operand &o = *operands[index];
    const Constraint &c = o.c;
    if (!isRegisterOperand(c))
      continue;
    Value *operand_value = o.get();
    // Left to the pass that places a tied result.
    if (isArbitrary(operand_value))
      continue;
    auto [current_value, current_reg] = remapOperand(s, o);

    if (c.kind == Constraint::FixedReg) {
      unsigned expected = c.reg;
      if (current_reg == expected) {
        fixed_units |= units(expected);
        continue;
      }
      if (!available(s.assigned_units, expected)) {
        if (isModeled(expected))
          continue;
        // Fixed inputs form a parallel assignment. Preserve a source that
        // occupies the destination of another input; its operand remaps or
        // reloads it when its turn comes.
        SmallVector<Value *, 2> occupants;
        for (Value *occupant : registerOccupants(s, expected))
          if (pinned.contains(occupant))
            occupants.push_back(occupant);
        sort(occupants, [&](Value *a, Value *b) { return value_order.lookup(a) < value_order.lookup(b); });
        for (Value *occupant : occupants)
          if (!tryPreserve(s, occupant, op))
            spillValue(s, occupant, op);
        displaceRegister(s, expected, op);
        assert(available(s.assigned_units, expected));
      }
      if (!current_reg) {
        Value *reloaded = restoreValue(s, origin(operand_value), op, expected);
        o.set(reloaded);
        fixed_units |= units(expected);
        continue;
      }
      Value *copy = copyValue(s, current_value, op);
      if (o.last_use) {
        // Operands in front that are neither fixed nor tied have no register yet. They name the value as it was before
        // a move out of a fixed register: call [t + 120], with t in rsi before and in rdx for the call
        auto is_placed = [&](const Operand &other) {
          return other.number < index && (other.c.kind != Constraint::RegClass || other.c.tied_to >= 0);
        };
        Operand *remaining = nullptr;
        for (Operand *other : operands)
          if (other != &o && (other->get() == current_value || (!is_placed(*other) && isRegisterOperand(other->c) &&
                                                                origin(other->get()) == origin(current_value))))
            remaining = other;
        // Another operand may read the original, in place or later: it dies
        // at the instruction, not at this copy.
        if (remaining)
          remaining->last_use = true;
        else
          freeRegister(s, current_value, current_reg);
      }
      o.set(copy);
      assignRegister(s, copy, expected);
      // A value of its own, which a later operand's reload must not turn out.
      pinned.insert(copy);
      o.last_use = true;
      fixed_units |= units(expected);
      continue;
    }

    if (c.tied_to < 0)
      continue;
    bool last_use = o.last_use;
    Value *tied_result = op.results[c.tied_to];
    const Constraint &tied = tied_result->type;
    assert(tied.kind == Constraint::RegClass);
    // The tied result inherits the register of this operand, so a result
    // living across a call constrains where the operand may be.
    RegUnits tied_avoid_units = avoidUnits(s, tied_result) | tiedChainAvoidUnits(s, tied_result);
    RegUnits local_avoid_units = loopLocalClobbers(s, tied_avoid_units);
    auto [desired_reg, desired_weight] = desire(s, tied_result);
    if (desired_reg && clobbered(local_avoid_units, desired_reg))
      desired_reg = 0;
    // Commute when the register of the other operand suits the tied result
    // better: it holds the desired register, or it dies here and can be
    // overwritten where this operand would need a copy. Also when this
    // operand lives on and the other is a constant in no register, or a
    // value that dies here and is only in its slot: restored into the
    // register of the result, it needs no copy.
    bool commuted = false, rebuilt = false;
    SmallVector<Commutation, 4> swaps;
    target.getCommutations(op, swaps);
    for (const Commutation &swap : swaps) {
      unsigned other;
      if (swap.index0 == index)
        other = swap.index1;
      else if (swap.index1 == index)
        other = swap.index0;
      else
        continue;
      Operand &other_operand = *operands[other];
      Value *other_value = other_operand.get();
      Value *other_current = currentValue(s, other_value);
      unsigned other_reg = other_current ? other_current->type.reg : 0;
      // Both operands the same value: there is nothing to swap.
      if (origin(other_value) == origin(operand_value))
        continue;
      bool other_last_use = other_operand.last_use;
      if (other_last_use &&
          (other_reg == desired_reg ||
           (!(last_use && tieCoalesces(s, tied, local_avoid_units, current_reg, desired_reg, desired_weight)) &&
            tieCoalesces(s, tied, local_avoid_units, other_reg, desired_reg, desired_weight)))) {
        target.commute(op, swap);
        if (!last_use) {
          other_operand.last_use = false;
          o.last_use = true;
        }
        commuted = true;
        break;
      }
      if (!last_use && current_reg && !other_current && !isArbitrary(other_value) &&
          (other_last_use || isRematerializable(origin(other_value)))) {
        target.commute(op, swap);
        // Last uses mark operands: that of the other value moves with it, and
        // the value now read in place keeps its register while that of the
        // result is chosen.
        if (other_last_use) {
          other_operand.last_use = false;
          o.last_use = true;
        }
        pinned.insert(current_value);
        rebuilt = true;
        break;
      }
    }
    if (commuted)
      continue;
    // Another operand that reads the same value.
    Operand *shared = nullptr;
    for (Operand *other : operands.take_front(num_constraints))
      if (other != &o && isRegisterOperand(other->c) && origin(other->get()) == origin(operand_value))
        shared = other;
    if (rebuilt) {
      operand_value = o.get();
      std::tie(current_value, current_reg) = remapOperand(s, o);
      assert(!current_reg);
    }

    // The result takes the register of the operand over as it is.
    if (last_use && tieCoalesces(s, tied, local_avoid_units, current_reg, desired_reg, desired_weight))
      continue;

    unsigned copy_to_reg = 0;
    // An operand placed already stays in its fixed register.
    if (desired_reg && !clobbered(fixed_units, desired_reg)) {
      SortedValueSet keep = pinned;
      for (Operand *other : operands)
        keep.insert(origin(other->get()));
      claimDesired(s, op, tied_result, desired_reg, keep);
    }
    // The result is the next round of a loop argument that the loop reads
    // behind Op: one of the two needs a copy. If it is the old value, none is
    // left for the back edge.
    if (desired_reg && desired_reg == current_reg && !last_use && !available(s.assigned_units, desired_reg) &&
        carriedBack(s, tied_result, operand_value) && isReadBehind(s, operand_value, op))
      tryPreserve(s, origin(operand_value), op);
    if (desired_reg && available(s.assigned_units, desired_reg))
      copy_to_reg = desired_reg;
    if (!copy_to_reg)
      copy_to_reg =
          takeRegister(s, tied.reg_class, op, pinned, tied_avoid_units, nextUseDistance(s.next_uses, tied_result),
                       /*l=*/nullptr, tied_result);

    if (!current_reg) {
      // Only in memory: the reload lands in the register the tied result
      // wants, and no copy is needed.
      Value *reloaded = restoreValue(s, origin(operand_value), op, copy_to_reg);
      o.set(reloaded);
      o.last_use = true;
      continue;
    }
    Value *copy = copyValue(s, current_value, op, tied.reg_class);
    if (last_use && shared) {
      // The value dies at the instruction, which still reads it through
      // another operand, not at this copy.
      o.last_use = false;
      shared->last_use = true;
    } else if (last_use) {
      freeRegister(s, current_value, current_reg);
    }
    o.set(copy);
    assignRegister(s, copy, copy_to_reg);
    o.last_use = true;
  }
}

// Place the result tied to an operand that reads an arbitrary value, which
// has no register: as if the operation made the result from nothing.
void Allocator::placeArbitraryTie(RegAllocState &s, Operation &op, Value *result, SortedValueSet &pinned) {
  RegUnits avoid_units = avoidUnits(s, result);
  unsigned reg = desiredRegister(s, result);
  if (!reg || clobbered(avoid_units, reg) || !available(s.assigned_units, reg))
    reg = takeRegister(s, result->type.reg_class, op, pinned, avoid_units, nextUseDistance(s.next_uses, result));
  assignRegister(s, result, reg);
  pinned.insert(result);
}

// Resolve the remaining operands. The operation reads all its operands at
// once, so a register that a last use gives up is not free until every
// operand is in place; a tied operand passes its register straight to the
// result. Returns the dying operands with the registers they gave up, in
// operand order, for the results to prefer.
SmallVector<std::pair<Value *, unsigned>, 4>
Allocator::resolveOperands(RegAllocState &s, Operation &op, unsigned num_constraints, SortedValueSet &pinned) {
  ArrayRef<Operand *> operands = op.operands;
  SmallVector<std::pair<Value *, unsigned>, 4> dying;
  // Values whose register a tied operand at its last use passed to the
  // result, by origin: another operand that reads the same value reads that
  // register before the operation writes it.
  DenseMap<Value *, Value *> handed_over;
  const RegUnits overwritten = op.hasTrait(Trait::ReadsAfterClobbers) ? getClobberMask(op) : RegUnits();
  for (unsigned index = 0; index != num_constraints; ++index) {
    Operand &o = *operands[index];
    const Constraint &c = o.c;
    Value *operand_value = o.get();
    if (!handed_over.empty() && c.kind == Constraint::RegClass) {
      Value *holder = handed_over.lookup(origin(operand_value));
      if (holder && c.tied_to < 0) {
        o.set(holder);
        unsigned reg = holder->type.reg;
        assert(reg);
        if (!contains(c.reg_class, reg))
          dying.push_back(copyIntoClass(s, op, operands, o, holder, reg, c.reg_class, pinned, dying));
        continue;
      }
    }
    if (isArbitrary(operand_value)) {
      if (c.kind == Constraint::RegClass && c.tied_to >= 0)
        placeArbitraryTie(s, op, op.results[c.tied_to], pinned);
      continue;
    }
    auto [current_value, current_reg] = remapOperand(s, o);

    if (c.kind == Constraint::FixedReg) {
      assert(current_reg == c.reg);
      if (o.last_use && !isModeled(current_reg))
        dying.push_back({current_value, current_reg});
      continue;
    }
    if (c.kind != Constraint::RegClass)
      continue;

    unsigned reg_class = c.reg_class;
    if (!current_reg) {
      Value *original = origin(operand_value);
      unsigned reload_reg = takeRegister(s, reloadClass(original, reg_class), op, pinned, overwritten);
      current_value = restoreValue(s, original, op, reload_reg);
      o.set(current_value);
      current_reg = reload_reg;
    } else if (!contains(reg_class, current_reg) || clobbered(overwritten, current_reg)) {
      std::tie(current_value, current_reg) =
          copyIntoClass(s, op, operands, o, current_value, current_reg, reg_class, pinned, dying, overwritten);
    }

    if (c.tied_to < 0) {
      if (o.last_use && !isModeled(current_reg))
        dying.push_back({current_value, current_reg});
      continue;
    }
    Value *tied_result = op.results[c.tied_to];
    assert(tied_result->type.kind == Constraint::RegClass);
    if (o.last_use) {
      freeRegister(s, current_value, current_reg);
      handed_over[origin(operand_value)] = current_value;
    }
    assignRegister(s, tied_result, current_reg);
    pinned.insert(tied_result);
  }

  for (auto &[v, reg] : dying)
    freeRegister(s, v, reg);
  return dying;
}

// Whether result flows back into dying, an argument of the header of the
// loop being allocated, through the block arguments of the loop: then it is
// the argument's next round, and taking its register saves the copy on the
// back edge.
bool Allocator::carriedBack(RegAllocState &s, Value *result, Value *dying) {
  const Loop *l = getLoop(s.b);
  Value *argument = origin(dying);
  if (l->depth == 0 || argument->owner != l->getHeader())
    return false;
  SmallVector<Value *, 8> pending = {result};
  SortedValueSet seen = {result};
  while (!pending.empty()) {
    Value *v = pending.pop_back_val();
    for (Operand &use : v->uses()) {
      BlockEdge *edge = use.getEdge();
      if (!edge || !loops.contains(*l, *edge->dest))
        continue;
      Value *target_value = edge->dest->arguments[use.number];
      if (target_value == argument)
        return true;
      if (!seen.contains(target_value) && seen.size() < 32) {
        seen.insert(target_value);
        pending.push_back(target_value);
      }
    }
  }
  return false;
}

// Whether an operation of the loop being allocated reads v behind op, which is
// in the current block, or in another block.
bool Allocator::isReadBehind(RegAllocState &s, Value *v, Operation &op) {
  const Loop *l = getLoop(s.b);
  return any_of(origin(v)->uses(), [&](Operand &use) {
    Operation *reader = use.getOperation();
    if (!reader || !loops.contains(*l, *reader->parent))
      return false;
    return reader->parent != &s.b || flow->getPosition(*reader) > flow->getPosition(op);
  });
}

void Allocator::findCarriedHomes(Block &b) {
  carried_homes.clear();
  if (getLoop(b)->depth == 0)
    return;
  for (Operation *op : b.operations)
    for (Value *next : op->results) {
      if (next->type.kind != Constraint::RegClass)
        continue;
      for (Operand &use : next->uses()) {
        BlockEdge *edge = use.getEdge();
        if (!edge || !isBackEdge(*edge))
          continue;
        const AllocState *header = entryState(*edge->dest);
        if (unsigned reg = header ? header->getRegister(edge->dest->arguments[use.number]) : 0)
          carried_homes.push_back({next, std::max<int64_t>(flow->getPosition(*op), 0), units(reg)});
      }
    }
}

// The homes of carried values that result, which op defines, would still be in
// where the next value to go there is defined.
RegUnits Allocator::homesTakenOver(RegAllocState &s, Operation &op, Value *result) {
  RegUnits homes;
  if (carried_homes.empty())
    return homes;
  auto position_of = [&](const Operation &at) { return std::max<int64_t>(flow->getPosition(at), 0); };
  int64_t start = position_of(op), end = start;
  for (const Operand &use : result->uses()) {
    const Operation *reader = use.getOperation();
    if (!reader || reader->parent != &s.b) {
      end = std::numeric_limits<int64_t>::max();
      break;
    }
    end = std::max(end, position_of(*reader));
  }
  for (const CarriedHome &home : carried_homes)
    if (home.next != result && home.position > start && home.position < end)
      homes |= home.units;
  return homes;
}

// Move carried, an old carried value that op may read, to the register that
// boundary, the entry of the loop that Edge leads back to, expects it in. The
// one that is there may be another such value and moves first: a loop can shift
// several values by a place on each round.
bool Allocator::moveHome(RegAllocState &s, Operation &op, Value *carried, BlockEdge &edge, const AllocState &boundary,
                         unsigned max_depth) {
  for (unsigned i = 0, e = edge.operands.size(); i != e; ++i) {
    if (origin(edge.operands[i]->get()) != carried)
      continue;
    unsigned home = boundary.getRegister(edge.dest->arguments[i]);
    if (!home || clobbered(s.next_uses.lookahead(*carried).may_clobber, home))
      continue;
    if (!available(s.assigned_units, home) && max_depth) {
      Value *occupant = registerOccupant(s, home);
      if (!occupant || occupant == carried || occupant->getDefiningOperation() == &op ||
          !moveHome(s, op, occupant, edge, boundary, max_depth - 1))
        continue;
    }
    if (tryPreserve(s, carried, op, home))
      return true;
  }
  return false;
}

// Move an old carried value to its home before its successor is defined.
bool Allocator::moveCarriedValue(RegAllocState &s, Operation &op, Value *result, unsigned reg) {
  constexpr unsigned max_depth = 3;
  if (getLoop(s.b)->depth == 0)
    return false;
  Value *occupant = registerOccupant(s, reg);
  // Another result of op is there to stay.
  if (!occupant || occupant->getDefiningOperation() == &op)
    return false;
  for (Operand &use : result->uses()) {
    BlockEdge *edge = use.getEdge();
    if (!edge)
      continue;
    Block &dest = *edge->dest;
    const Loop *l = getLoop(dest);
    if (l->depth == 0 || l->getHeader() != &dest || !loops.contains(*l, *edge->source))
      continue;
    const AllocState *boundary = entryState(dest);
    if (!boundary || boundary->getRegister(dest.arguments[use.number]) != reg)
      continue;
    if (edgeWeight(*edge) < 0.5 * weight(s.b))
      continue;
    if (moveHome(s, op, occupant, *edge, *boundary, max_depth))
      return true;
  }
  return false;
}

// Empty the register result wants where that costs nothing: an old carried
// value in it moves to its own header register, and occupants with a valid
// slot, or that a clobber evicts before their next use anyway, are
// displaced. With operands_read, where s.NextUses is behind the reads of op,
// that goes for its operands as well.
void Allocator::claimDesired(RegAllocState &s, Operation &op, Value *result, unsigned reg, const SortedValueSet &pinned,
                             bool operands_read) {
  if (available(s.assigned_units, reg))
    return;
  moveCarriedValue(s, op, result, reg);
  SmallVector<Value *, 2> occupants = registerOccupants(s, reg);
  if (occupants.empty() || any_of(occupants, [&](Value *v) {
        return pinned.contains(v) &&
               !(operands_read && any_of(op.operands, [&](Operand *o) { return origin(o->get()) == v; }));
      }))
    return;
  if (all_of(occupants, [&](Value *v) { return s.in_memory.contains(v) || doomed(s, v); }))
    displaceRegister(s, reg, op);
}

// Assign registers to results. A class result takes its wish if that
// register is free, then a register an operand of this operation just died
// in, then whatever is free.
void Allocator::assignResults(RegAllocState &s, Operation &op, ArrayRef<Value *> results, SortedValueSet &pinned,
                              ArrayRef<std::pair<Value *, unsigned>> vacated) {
  for (Value *result : results) {
    const Constraint &type = result->type;
    if (type.kind == Constraint::FixedReg) {
      unsigned reg = type.reg;
      if (!available(s.assigned_units, reg)) {
        if (isModeled(reg))
          continue;
        // The operation overwrites the register anyway: who is in it has
        // to go. The store goes in front of the operation.
        displaceRegister(s, reg, op);
      }
      assignRegister(s, result, reg);
      // Not to be claimed by a class result of the operation behind it.
      pinned.insert(result);
      continue;
    }
    if (type.kind != Constraint::RegClass)
      continue;
    if (type.tied_to >= 0) {
      assert(type.reg && "tied result without a register");
      continue;
    }

    // A desired register that is clobbered while the value lives is ignored.
    RegUnits avoid_units = avoidUnits(s, result) | tiedChainAvoidUnits(s, result);
    unsigned desired_reg = desiredRegister(s, result);
    bool can_use_desired = desired_reg && !clobbered(loopLocalClobbers(s, avoid_units), desired_reg);
    if (can_use_desired) {
      FlowCursor at_operation = s.next_uses;
      s.next_uses.passReads();
      claimDesired(s, op, result, desired_reg, pinned, /*operands_read=*/true);
      s.next_uses = at_operation;
    }
    avoid_units = fallbackClobbers(s, result, type.reg_class, avoid_units);
    unsigned reg = 0;
    if (can_use_desired && available(s.assigned_units, desired_reg)) {
      reg = desired_reg;
    } else {
      auto reuse = [&](const RegUnits &homes) -> unsigned {
        for (auto &[vacated_value, vacated_reg] : vacated)
          if (contains(type.reg_class, vacated_reg) && available(s.assigned_units, vacated_reg) &&
              !clobbered(homes, vacated_reg) &&
              !clobbered(carriedBack(s, result, vacated_value) ? loopLocalClobbers(s, avoid_units) : avoid_units,
                         vacated_reg))
            return vacated_reg;
        return 0;
      };
      // Leave the home of a carried value free for it where another register
      // does as well.
      if (RegUnits homes = homesTakenOver(s, op, result); homes.any()) {
        reg = reuse(homes);
        if (!reg)
          reg = availableFromClass(s.assigned_units | homes, type.reg_class, avoid_units);
        if (reg && clobbered(avoid_units, reg))
          reg = 0;
        // A copy each round costs more than to save a register.
        if (!reg)
          reg = takeUnsaved(s, type.reg_class, avoid_units | homes, [&] { return weight(s.b); });
      }
      if (!reg)
        reg = reuse(RegUnits());
    }
    if (!reg) {
      auto remat = loop_rematerialization.find(result);
      const Loop *l =
          remat == loop_rematerialization.end() || remat->second.empty() ? nullptr : remat->second.begin()->first;
      reg = takeRegister(s, type.reg_class, op, pinned, avoid_units, nextUseDistance(s.next_uses, result), l, result);
    }
    assignRegister(s, result, reg);
    pinned.insert(result);
  }
}

void Allocator::allocateOperation(RegAllocState &s, Operation &op) {
  unsigned num_constraints = op.operands.size();
  // Never live, so it gets no register.
  if (op.name == &GenericOp::arbitrary && isArbitrary(op.results[0]))
    return;

  // The values this operation reads or defines, whose registers must survive
  // until it has run: making room for one operand must not evict another.
  SortedValueSet pinned;
  for (Operand *o : op.operands)
    if (o->get()->type.isRegister())
      pinned.insert(origin(o->get()));

  pinFixedAndTied(s, op, num_constraints, pinned);
  SmallVector<std::pair<Value *, unsigned>, 4> vacated = resolveOperands(s, op, num_constraints, pinned);
  SmallVector<Value *, 4> fixed, others;
  for (Value *result : op.results) {
    (result->type.kind == Constraint::FixedReg ? fixed : others).push_back(result);
    // One that took the register of an operand over keeps it.
    if (result->type.kind == Constraint::RegClass && result->type.tied_to >= 0)
      pinned.insert(result);
  }
  // A fixed result writes its register whatever holds it, so it goes first,
  // and the others take neither its register nor a clobbered one.
  assignResults(s, op, fixed, pinned, vacated);
  // Not in the free registers that the operation clobbers. The results of a
  // call come back after its clobbers, in any of their registers.
  RegUnits reserved;
  if (!others.empty() && !op.hasTrait(Trait::Call))
    reserved = getClobberedUnits(op) & ~s.assigned_units;
  s.assigned_units |= reserved;
  assignResults(s, op, others, pinned, vacated);
  s.assigned_units &= ~reserved;

  for (Value *result : op.results)
    maybeFreeUnusedValue(s, result);

  if (op.hasTrait(Trait::Clobbers))
    spillAcrossCall(s, op);
}
