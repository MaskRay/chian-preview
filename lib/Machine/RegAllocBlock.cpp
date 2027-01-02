//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Register allocation: the walk over one block, with reads folded into
// their operations where a value is only in its slot, and what follows the
// walk over all blocks: where the stores of spilled values go, the folding
// of reloads and constants that allocation left, and the driver.
//
//===----------------------------------------------------------------------===//

#include "Machine/RegAllocImpl.h"

using namespace lamvil;
using namespace lamvil::mir;

// Read an operand straight from its slot instead of reloading it, where its
// value is in memory only, nothing else in the block reads it and the target
// has a memory form. A tied operand has none; where the operation commutes
// it with an untied operand whose value dies here, the two swap. Returns the
// operation that stands in the block now.
Operation &Allocator::foldReload(RegAllocState &s, Operation &op) {
  if (op.hasTrait(Trait::Unscheduled) || op.name == &GenericOp::arbitrary)
    return op;
  for (unsigned index = 0, e = op.operands.size(); index != e; ++index) {
    const Constraint &c = op.operands[index]->c;
    if (c.kind != Constraint::RegClass || c.tied_to >= 0)
      continue;
    if (Operation *folded = foldOperandReload(s, op, index))
      return *folded;
  }
  SmallVector<Commutation, 4> swaps;
  target.getCommutations(op, swaps);
  for (const Commutation &swap : swaps) {
    // Swapping back must restore the operation.
    if (!swap.plain)
      continue;
    for (auto [tied, untied] : {std::pair(swap.index0, swap.index1), std::pair(swap.index1, swap.index0)}) {
      const Constraint &tied_c = op.operands[tied]->c;
      const Constraint &untied_c = op.operands[untied]->c;
      if (tied_c.kind != Constraint::RegClass || tied_c.tied_to < 0 || untied_c.kind != Constraint::RegClass ||
          untied_c.tied_to >= 0 || !op.operands[untied]->last_use)
        continue;
      commuteReload(swap, op);
      if (Operation *folded = foldOperandReload(s, op, untied))
        return *folded;
      commuteReload(swap, op);
    }
  }
  return op;
}

// Swap the operands of swap; whether an operand is the last use of a value
// goes with the value.
void Allocator::commuteReload(const Commutation &swap, Operation &op) {
  Operand *first = op.operands[swap.index0];
  Operand *second = op.operands[swap.index1];
  bool first_dies = first->last_use;
  bool second_dies = second->last_use;
  target.commute(op, swap);
  if (first_dies == second_dies)
    return;
  std::swap(first->last_use, second->last_use);
}

// op with operand index read from its slot, or null.
Operation *Allocator::foldOperandReload(RegAllocState &s, Operation &op, unsigned index) {
  Value *v = op.operands[index]->get();
  if (isArbitrary(v))
    return nullptr;
  Value *original = origin(v);
  if (s.current.contains(original) || !s.in_memory.contains(original) || !spill_infos.contains(original) ||
      isRematerializable(original))
    return nullptr;
  // Repeated inputs must die here: folding would otherwise only move their
  // reload to a successor.
  unsigned num_same = 0;
  bool some_dies = false;
  for (Operand *o : op.operands) {
    if (origin(o->get()) != original)
      continue;
    if (o->get() != v)
      return nullptr;
    ++num_same;
    some_dies |= o->last_use;
  }
  if (num_same > 1 && !some_dies)
    return nullptr;
  if (readLater(original, op))
    return nullptr;
  SmallVector<unsigned, 4> dying;
  SmallVector<Operand *, 4> dying_operands;
  for (unsigned i = 0, e = op.operands.size(); i != e; ++i)
    if (op.operands[i]->last_use) {
      dying.push_back(i);
      dying_operands.push_back(op.operands[i]);
    }
  DenseMap<unsigned, unsigned> moved;
  Operation *replacement =
      target.foldReload(op, index, *spill_infos.find(original)->second, dying, registersLivingOn(s, op), moved);
  if (!replacement)
    return nullptr;
  // Reading the slot may have set up the frame in front of everything.
  s.instructions_inserted = true;
  // The operands that were last uses are those of the replacement now.
  for (unsigned i = 0, e = dying.size(); i != e; ++i) {
    dying_operands[i]->last_use = false;
    auto it = moved.find(dying[i]);
    if (it != moved.end())
      replacement->operands[it->second]->last_use = true;
  }
  return replacement;
}

// The registers whose values live on past Op: everything in a register now
// but what op reads last.
SmallVector<unsigned, 16> Allocator::registersLivingOn(RegAllocState &s, Operation &op) {
  SortedValueSet dying;
  for (Operand *o : op.operands)
    if (o->last_use)
      dying.insert(origin(o->get()));
  SmallVector<unsigned, 16> living_on;
  for (auto &[v, current] : s.current)
    if (!dying.contains(v))
      living_on.push_back(current->type.reg);
  return living_on;
}

void Allocator::allocateBlock(RegAllocState &s, Block &b) {
  markLastUses(b);
  inheritTiedPreferences(s);
  findCarriedHomes(b);

  // An argument nothing reads would hold its register to the end of the
  // block and be spilled across calls on the way.
  for (Value *argument : b.arguments) {
    if (!argument->hasUses() && s.current.contains(argument) && !live->isLiveOut(b, *argument))
      freeRegister(s, argument, s.getRegister(argument));
  }

  for (unsigned index = 0; index < b.operations.size(); ++index) {
    Operation *op = b.operations[index];
    s.next_uses.move(*op);
    // One operand at a time: a trap may read several from their slots.
    while (true) {
      Operation &folded = foldReload(s, *op);
      if (&folded == op)
        break;
      op = &folded;
    }
    allocateOperation(s, *op);
    if (s.instructions_inserted) {
      index = indexOf(*op);
      s.instructions_inserted = false;
    }
  }
  assert(all_of(s.current, [&](const auto &e) { return live->isLiveOut(b, *e.first); }) &&
         "a register holds a value that dies in the block");
}

// The argument that names v at the entry of b. Its operands and its register are still to be set.
Value &Allocator::addBoundaryParameter(Block &b, Value *v) {
  const unsigned reg_class = v->type.kind == Constraint::RegClass ? v->type.reg_class : target.getCopyClass(*v);
  Value &parameter = b.addArgument(reg_class != no_class ? target.getStandInType(*v, reg_class) : v->type);
  for (BlockEdge *edge : b.ins)
    edge->addOperand();
  standIn(&parameter, v);
  boundary_parameters[b.number][v] = &parameter;
  return parameter;
}

// Start the allocation of a block from the state its edges agreed on. A
// value that lives in keeps its name if all edges bring the same one in the
// same register, or gets an argument of the block that names it there.
void Allocator::seedState(RegAllocState &s, const EntryLocations &entry) {
  Block &b = s.b;
  s.in_memory = entry.in_memory;
  // The value that all edges bring for v in reg, or null.
  SmallVector<unsigned, 4> next(b.ins.size(), 0);
  auto common_value = [&](Value *v, unsigned reg) -> Value * {
    Value *common = nullptr;
    for (unsigned i = 0, e = b.ins.size(); i != e; ++i) {
      const AllocState *before = exitState(*b.ins[i]->source);
      Value *incoming = before ? before->current.lookupInOrder(v, next[i]) : nullptr;
      if (!incoming || incoming->type.reg != reg || (common && incoming != common))
        return nullptr;
      common = incoming;
    }
    return common;
  };
  for (auto &[v, reg] : entry.reg_of) {
    Value *current = v->getBlock() == &b ? v : common_value(v, reg);
    if (!current)
      current = &addBoundaryParameter(b, v);
    assignRegister(s, current, reg);
  }
}

// The operation to insert in front of to land right behind the definition
// of V: the top of its block for an argument; behind a terminator, which
// defines results only for its first edge, the top of the block of that
// edge.
Operation &Allocator::afterDefinition(Value *v) {
  if (auto *b = dyn_cast<Block>(v->owner))
    return topOf(*b);
  Operation *op = cast<Operation>(v->owner);
  Block &b = *op->parent;
  unsigned index = indexOf(*op) + 1;
  if (index < b.operations.size())
    return *b.operations[index];
  Block &successor = *b.outs[0]->dest;
  assert(successor.ins.size() == 1);
  return topOf(successor);
}

// The least frequent block top that serves every point of Needs: its block
// dominates all of them, lies below the definition of v and has v in its
// register on entry. Of equally frequent ones the deepest.
std::optional<Allocator::StorePlace> Allocator::dominatingTop(Value *v, ArrayRef<SpillPoint> needs) {
  Block *definition = v->getBlock();
  Block *b = needs[0].b;
  for (const SpillPoint &need : needs.drop_front())
    b = dominators.findNearestCommonDominator(b, need.b);
  std::optional<StorePlace> best;
  while (b != definition) {
    const AllocState *state = entryState(*b);
    if (state && state->current.contains(v) && !state->isInMemory(v) && (!best || weight(*b) < best->weight))
      best = StorePlace{&topOf(*b), weight(*b), state->representative(v)};
    auto *parent = dominators.getNode(b)->getIDom();
    if (!parent)
      break;
    b = parent->getBlock();
  }
  return best;
}

// The needs whose block the block of no other need strictly dominates.
SmallVector<SpillPoint, 8> Allocator::firstNeeds(ArrayRef<SpillPoint> needs) {
  // In the preorder of the tree, what a block dominates follows it.
  SmallVector<Block *, 8> blocks;
  for (const SpillPoint &need : needs)
    blocks.push_back(need.b);
  sort(blocks,
       [&](Block *l, Block *r) { return dominators.getNode(l)->getPosition() < dominators.getNode(r)->getPosition(); });
  unsigned num_first = 0;
  for (Block *b : blocks)
    if (!num_first || !dominators.dominates(blocks[num_first - 1], b))
      blocks[num_first++] = b;
  blocks.truncate(num_first);
  SmallVector<SpillPoint, 8> first;
  for (const SpillPoint &need : needs) {
    const unsigned position = dominators.getNode(need.b)->getPosition();
    Block *const *it =
        partition_point(blocks, [&](Block *b) { return dominators.getNode(b)->getPosition() < position; });
    if (it != blocks.end() && *it == need.b)
      first.push_back(need);
  }
  return first;
}

// Fill the slot of every value that was evicted, now that all points are
// known. The store has to come before every eviction point and before every
// edge that displaced the value at a boundary while it was still in its
// register. The least frequent of these serves:
// * the one eviction point, when that is all there is;
// * a store at each eviction point, or at each recorded edge;
// * a store at each of both, without those another of them dominates;
// * the top of a block below the definition that dominates all of them and
//   has the value in its register;
// * the definition, which dominates every point.
// On ties the later point wins. An eviction point whose block was taken to
// memory afterwards has no register to store from; it drops out where every
// edge into its block brings the slot filled, else only the definition and
// the dominating top remain.
void Allocator::emitDeferredSpills() {
  Temp &temp = f.alloc.temp;
  Vec<Value *> values;
  for (auto &entry : spill_points)
    values.push(temp, entry.first);
  unsigned num_spilled = values.size();
  for (auto &entry : spill_infos) {
    Value *v = entry.first;
    if (displaced.contains(v) && !spill_points.contains(v) && !filled_on_entry.contains(v))
      values.push(temp, v);
  }
  std::sort(values.begin() + num_spilled, values.end(),
            [&](Value *l, Value *r) { return value_order.lookup(l) < value_order.lookup(r); });

  using Positions = SmallVector<std::pair<Operation *, Value *>, 2>;
  struct Choice {
    double weight;
    // A later position has a lower number.
    int preference;
    Positions places;
  };
  auto places_of = [](ArrayRef<SpillPoint> needs) {
    Positions places;
    for (const SpillPoint &need : needs)
      places.push_back({&need.getInsertionPoint(), need.v});
    return places;
  };
  auto weight_of = [&](ArrayRef<SpillPoint> needs) {
    double sum = 0;
    for (const SpillPoint &need : needs)
      sum += weight(*need.b);
    return sum;
  };
  for (Value *v : values) {
    ArrayRef<SpillPoint> points, edges;
    auto points_it = spill_points.find(v);
    if (points_it != spill_points.end())
      points = points_it->second;
    if (displaced.contains(v)) {
      auto edges_it = displaced_edges.find(v);
      if (edges_it != displaced_edges.end())
        edges = edges_it->second;
    }
    SmallVector<SpillPoint, 8> needs(points);
    append_range(needs, edges);
    bool available_points = all_of(points, [&](const SpillPoint &point) { return pointAvailable(v, point); });
    SmallVector<Choice, 4> choices;
    choices.push_back({weight(*v->getBlock()), 3, {{&afterDefinition(v), v}}});
    // A carried argument and its entering value have the same bits: where
    // they share a slot, filling it at the entering definition serves every
    // eviction of the argument, and so on through the loops around.
    Value *entering = v;
    for (auto it = carried.find(entering); it != carried.end(); it = carried.find(entering)) {
      Value *source = it->second.v;
      if (leaderOf(source) != leaderOf(v))
        break;
      choices.push_back({weight(*source->getBlock()), 3, {{&afterDefinition(source), source}}});
      entering = source;
    }
    if (available_points && points.size() == 1 && !displaced.contains(v))
      choices.push_back({weight(*points[0].b), 0, places_of(points)});
    if (points.empty() && !edges.empty()) {
      choices.push_back({weight_of(edges), 1, places_of(edges)});
    } else if (available_points && !points.empty() && !edges.empty()) {
      // Below the definition only when strictly less frequent: the factor
      // keeps sums of rounded weights from winning a tie.
      const SmallVector<SpillPoint, 8> first = firstNeeds(needs);
      choices.push_back({weight_of(first) * (1 + 1e-9), 4, places_of(first)});
    } else if (available_points && points.size() > 1 && edges.empty()) {
      // A store where each need arises.
      choices.push_back({weight_of(points), 1, places_of(points)});
    }
    if (!needs.empty())
      if (auto top = dominatingTop(v, needs))
        choices.push_back({top->weight, 2, {{top->at, top->v}}});
    const Choice *best = &choices.front();
    for (const Choice &c : choices)
      if (std::make_pair(c.weight, c.preference) < std::make_pair(best->weight, best->preference))
        best = &c;
    StackObject *slot = spill_infos.find(v)->second;
    // Any bits do for an arbitrary value, which has no register.
    for (auto &[at, representative] : best->places) {
      if (!isArbitrary(representative))
        target.spill(*at, *representative, *slot);
    }
  }
}

// Whether the representative of point still holds v in a register: a block
// argument does only while the entry of its block has the value in one.
bool Allocator::pointAvailable(Value *v, const SpillPoint &point) {
  Value *representative = point.v;
  auto *b = dyn_cast<Block>(representative->owner);
  return !origins.lookup(representative) || !b || entryState(*b)->current.contains(v);
}

const AllocState *Allocator::snapshot(const RegAllocState &s) {
  auto current = s.current.view();
  current.entries = f.copyArray(current.entries);
  return f.alloc.create<AllocState>(current, f.copyArray(ArrayRef<Value *>(s.in_memory)));
}

// The inputs other than skip whose register a result of op takes: they
// cannot live on past it.
static SmallVector<unsigned, 4> inputsDyingIntoResults(Operation &op, unsigned skip) {
  SmallVector<unsigned, 4> result_regs;
  for (Value *result : op.results)
    if (unsigned reg = result->type.assignedReg())
      result_regs.push_back(reg);
  SmallVector<unsigned, 4> dying;
  for (unsigned index = 0, e = op.operands.size(); index != e; ++index) {
    unsigned reg = op.operands[index]->get()->type.assignedReg();
    if (index != skip && reg && is_contained(result_regs, reg))
      dying.push_back(index);
  }
  return dying;
}

// Fold the restores that ended up with one reader, the operation right
// behind them, into that reader. The first fold keeps a restore when a later
// instruction reads the same value; allocation may have evicted that
// register before the later read. The hook must not write a register that
// holds a value living on: where another input of the reader has the
// register of one of its results, that input dies there, and the hook hears
// so with the registers live behind the reader; elsewhere every assigned
// register counts as living on.
void Allocator::foldAllocatedReloads() {
  if (local_reloads.empty())
    return;
  SmallVector<unsigned, 32> assigned;
  RegUnits all_assigned;
  auto note = [&](Value *v) {
    unsigned reg = v->type.assignedReg();
    if (reg && !is_contained(assigned, reg)) {
      assigned.push_back(reg);
      all_assigned |= units(reg);
    }
  };
  for (Block *b : f.blocks) {
    for (Value *argument : b->arguments)
      note(argument);
    for (Operation *op : b->operations)
      for (Value *result : op->results)
        note(result);
  }
  DenseMap<Block *, DenseMap<Operation *, RegUnits>> live_after;
  for (auto &[reloaded, slot] : local_reloads) {
    Operand *use = reloaded->getSingleUse();
    if (!use || !use->getOperation())
      continue;
    Operation *op = use->getOperation();
    Operation *load = reloaded->getDefiningOperation();
    Block *b = op->parent;
    if (!b || b != load->parent)
      continue;
    unsigned index = indexOf(*op);
    if ((index ? b->operations[index - 1] : b->operations.back()) != load)
      continue;
    if (use->c.kind != Constraint::RegClass || use->c.tied_to >= 0)
      continue;
    SmallVector<unsigned, 4> dying = inputsDyingIntoResults(*op, use->number);
    SmallVector<unsigned, 32> living_on = assigned;
    if (!dying.empty()) {
      auto [it, fresh] = live_after.try_emplace(b);
      if (fresh) {
        // With every assigned register live at the end of the block.
        RegUnits live_units = all_assigned;
        for (Operation *later : reverse(b->operations)) {
          it->second[later] = live_units;
          for (Value *result : later->results)
            if (unsigned reg = result->type.assignedReg())
              live_units &= ~units(reg);
          if (later->hasTrait(Trait::Clobbers))
            live_units &= ~getClobberMask(*later);
          for (Operand *o : later->operands)
            if (unsigned reg = o->get()->type.assignedReg())
              live_units |= units(reg);
        }
      }
      auto units = it->second.find(op);
      if (units == it->second.end()) {
        // An earlier fold replaced the reader after the walk.
        dying.clear();
      } else {
        living_on.clear();
        for (unsigned reg : assigned)
          if (clobbered(units->second, reg))
            living_on.push_back(reg);
      }
    }
    DenseMap<unsigned, unsigned> moved;
    target.foldReload(*op, use->number, *slot, dying, living_on, moved);
  }
}

// Fold each rematerializable value that ended up with one untied reader in
// its block into that reader, where the target can read it from where its
// definition reads it. Returns whether anything folded.
bool Allocator::foldAllocatedConstants() {
  bool folded = false;
  for (Block *b : f.blocks) {
    SmallVector<Operation *, 32> operations(b->operations.begin(), b->operations.end());
    for (Operation *op : operations) {
      if (op->parent != b)
        continue;
      for (Value *v : op->results) {
        Operand *use = v->getSingleUse();
        if (!use || !use->getOperation() || use->getOperation()->parent != b || !isRematerializable(v))
          continue;
        Operation &reader = *use->getOperation();
        if (use->c.kind == Constraint::RegClass && use->c.tied_to < 0) {
          DenseMap<unsigned, unsigned> moved;
          folded |= target.foldConstant(reader, use->number, *v, moved) != nullptr;
        }
        break;
      }
    }
  }
  return folded;
}

// Let the values that an edge passes into an argument share a slot with it
// where their lives do not interfere. Definitions count as well as reads: a
// result that is unused locally can overwrite a slot when its store is placed
// at the definition.
void Allocator::coalesceSpillSlots() {
  // A carried argument goes first into the slot of the value it stands in
  // for: the same bits, and the slot is filled before the loop.
  struct Pair {
    Value *first, *second;
  };
  Temp &temp = f.alloc.temp;
  Vec<Pair> pairs;
  for (auto &[argument, carried_argument] : carried)
    pairs.push(temp, {carried_argument.v, argument});
  for (Block *b : f.blocks)
    for (BlockEdge *edge : b->outs)
      for (unsigned i = 0, e = edge->operands.size(); i != e; ++i) {
        Value *source = edge->operands[i]->get();
        Value *argument = edge->dest->arguments[i];
        if (source != argument && !carried.contains(argument) && source->type.kind == Constraint::RegClass &&
            argument->type.kind == Constraint::RegClass && source->type.reg_class == argument->type.reg_class &&
            !isRematerializable(source))
          pairs.push(temp, {source, argument});
      }
  if (pairs.empty())
    return;
  // Number the candidates in the order of the pairs.
  IdMap<unsigned> numbers(f.getNumValueIds(), ~0u);
  Vec<Value *> candidates;
  for (auto &[first, second] : pairs)
    for (Value *v : {first, second})
      if (numbers.lookup(v) == ~0u) {
        numbers[v] = candidates.push(temp, v);
      }

  // By the number of a carried argument, that of the value it stands in for.
  Vec<unsigned> carried_numbers(temp, candidates.size(), ~0u);
  for (auto &[argument, carried_argument] : carried)
    carried_numbers[numbers.lookup(argument)] = numbers.lookup(carried_argument.v);

  // Two candidates of which `n` is defined while `other` is live, except for a carried argument and its value.
  struct Conflict {
    unsigned n, other;
  };
  Vec<Conflict> conflicts;
  Vec<unsigned> live_numbers, places(temp, candidates.size(), ~0u);
  auto enter = [&](Value *v) {
    unsigned n = numbers.lookup(v);
    if (n == ~0u || places[n] != ~0u)
      return;
    places[n] = live_numbers.push(temp, n);
  };
  auto leave = [&](unsigned n) {
    if (places[n] == ~0u)
      return;
    live_numbers[places[n]] = live_numbers.back();
    places[live_numbers.back()] = places[n];
    live_numbers.pop();
    places[n] = ~0u;
  };
  auto define = [&](ArrayRef<Value *> definitions) {
    for (Value *v : definitions)
      enter(v);
    for (Value *v : definitions)
      if (unsigned n = numbers.lookup(v); n != ~0u)
        for (unsigned other : live_numbers)
          if (other != n && carried_numbers[n] != other && carried_numbers[other] != n)
            conflicts.push(temp, {n, other});
    for (Value *v : definitions)
      if (unsigned n = numbers.lookup(v); n != ~0u)
        leave(n);
  };
  for (Block *b : f.blocks) {
    for (Value *v : live->getLiveOut(*b))
      enter(v);
    for (Operation *op : reverse(b->operations)) {
      define(op->results);
      for (Operand *o : op->operands)
        enter(o->get());
    }
    define(b->arguments);
    while (!live_numbers.empty())
      leave(live_numbers.back());
  }
  // others[first_of[n]] up to others[first_of[n + 1]] have a conflict with n.
  Vec<unsigned> first_of(temp, candidates.size() + 1, 0), others(temp, 2 * conflicts.size(), 0);
  for (auto [n, other] : conflicts)
    ++first_of[n], ++first_of[other];
  for (unsigned i = 0, sum = 0; i != first_of.size(); ++i)
    sum += first_of[i], first_of[i] = sum;
  for (auto [n, other] : conflicts)
    others[--first_of[n]] = other, others[--first_of[other]] = n;

  // By leader, how many candidates and conflicts a group has.
  Vec<unsigned> leaders(temp, candidates.size(), 0), sizes(temp, candidates.size(), 0);
  std::vector<SmallVector<unsigned, 4>> groups(candidates.size());
  for (unsigned i = 0, e = candidates.size(); i != e; ++i) {
    leaders[i] = i;
    groups[i].push_back(i);
    sizes[i] = 1 + first_of[i + 1] - first_of[i];
  }
  auto interfere = [&](unsigned a, unsigned b) {
    if (sizes[a] > sizes[b])
      std::swap(a, b);
    for (unsigned n : groups[a])
      for (unsigned i = first_of[n]; i != first_of[n + 1]; ++i)
        if (leaders[others[i]] == b)
          return true;
    return false;
  };
  for (auto &[first, second] : pairs) {
    unsigned left = leaders[numbers.lookup(first)];
    unsigned right = leaders[numbers.lookup(second)];
    if (left == right || interfere(left, right))
      continue;
    sizes[left] += sizes[right];
    for (unsigned n : groups[right])
      leaders[n] = left;
    append_range(groups[left], groups[right]);
    groups[right].clear();
  }
  for (unsigned i = 0, e = candidates.size(); i != e; ++i) {
    Value *leader = candidates[leaders[i]];
    spill_leader[candidates[i]] = leader;
    // in the order of the pairs: the slot of the first largest member is
    // made.
    if (groups[leaders[i]].size() > 1)
      spill_groups[leader].push(candidates[i]);
  }
}

// Number every value by where it appears, to break ties by.
void Allocator::computeValueOrder() {
  value_order.reset(f.getNumValueIds());
  unsigned next = 0;
  for (Block *b : f.blocks) {
    for (Value *argument : b->arguments)
      value_order[argument] = next++;
    for (Operation *op : b->operations)
      for (Value *result : op->results)
        value_order[result] = next++;
  }
}

// Remove the arguments that allocation added and whose incoming values other
// than themselves are one value, replacing each by that value.
//
// An argument that has to stay for now has two different incoming values, and
// stays while both do: only when one of them is replaced is it looked at
// again.
void Allocator::simplifyBoundaryParameters() {
  Temp &temp = f.alloc.temp;
  Vec<Value *> pending;
  IdSet added(f.getNumValueIds());
  for (Block *b : reverse_post_order)
    for (auto &[v, parameter] : boundary_parameters[b->number])
      if (entryState(*b)->current.contains(v)) {
        pending.push(temp, parameter);
        added.insert(parameter);
      }
  if (pending.empty())
    return;
  IdMap<Value *> replacements(f.getNumValueIds());
  auto resolve = [&](Value *v) {
    Value *root = v;
    while (Value *next = replacements.lookup(root))
      root = next;
    while (v != root)
      v = std::exchange(replacements[v], root);
    return root;
  };
  // Per argument, those to look at again when it is replaced.
  DenseMap<Value *, SmallVector<Value *, 4>> watching;
  Vec<Value *> removed;
  std::reverse(pending.begin(), pending.end());
  while (!pending.empty()) {
    Value *parameter = pending.pop();
    if (replacements.lookup(parameter))
      continue;
    Value *only = nullptr, *another = nullptr;
    for (BlockEdge *edge : cast<Block>(parameter->owner)->ins) {
      Value *v = resolve(edge->operands[parameter->number]->get());
      if (v == parameter || v == only)
        continue;
      if (only) {
        another = v;
        break;
      }
      only = v;
    }
    if (another) {
      for (Value *v : {only, another})
        if (added.contains(v))
          watching[v].push_back(parameter);
      continue;
    }
    if (!only)
      continue;
    replacements[parameter] = only;
    removed.push(temp, parameter);
    auto waiting = watching.find(parameter);
    if (waiting != watching.end()) {
      pending.append(temp, {waiting->second.begin(), waiting->second.end()});
      watching.erase(waiting);
    }
  }
  for (Value *parameter : removed)
    parameter->replaceAllUsesWith(*resolve(parameter));
  for (Block *b : f.blocks)
    if (!boundary_parameters[b->number].empty())
      removeBlockArguments(*b, [&](const Value &argument) { return replacements.lookup(&argument) != nullptr; });
}

// A loop can carry a constant in a register for what is behind it only and
// recreate it on the way to the back edge, as the loop needs the register.
// Recreate it in front of each reader in the loop and at each exit instead
// where these run less often. What carried it is dead then.
void Allocator::sinkRecreations() {
  for (unsigned number = 1; number != loops.getNumLoops(); ++number) {
    const Loop &l = loops.getLoop(number);
    for (Value *argument : l.getHeader()->arguments)
      if (Value *v = origin(argument); v != argument && isRematerializable(v))
        sinkRecreations(l, v, argument);
  }
}

void Allocator::sinkRecreations(const Loop &l, Value *v, Value *argument) {
  double saved = 0.0;
  SetVector<Value *> carrying;
  SetVector<Operation *> readers;
  SetVector<Block *> exits;
  SmallVector<std::pair<Operand *, Block *>, 8> outside;
  carrying.insert(argument);
  for (unsigned i = 0; i != carrying.size(); ++i) {
    Value *current = carrying[i];
    if (Operation *definition = current->getDefiningOperation()) {
      saved += weight(*definition->parent);
    } else {
      for (BlockEdge *edge : cast<Block>(current->owner)->ins) {
        Value *passed = edge->operands[current->number]->get();
        if (!loops.contains(l, *passed->getBlock()))
          continue;
        if (origin(passed) != v)
          return;
        carrying.insert(passed);
      }
    }
    for (Operand &use : current->uses()) {
      BlockEdge *edge = use.getEdge();
      Block *user = edge ? edge->source : use.getOperation()->parent;
      if (loops.contains(l, *user)) {
        if (!edge) {
          readers.insert(use.getOperation());
          continue;
        }
        Value *next = edge->dest->arguments[use.number];
        if (origin(next) != v || !loops.contains(l, *edge->dest))
          return;
        carrying.insert(next);
        continue;
      }
      // Critical edges are split, so an exit is entered from the loop only.
      while (user->ins.size() != 1 || !loops.contains(l, *user->ins[0]->source)) {
        auto *above = dominators.getNode(user)->getIDom();
        if (!above || loops.contains(l, *above->getBlock()))
          return;
        user = above->getBlock();
      }
      exits.insert(user);
      outside.push_back({&use, user});
    }
  }
  for (Operation *reader : readers)
    saved -= weight(*reader->parent);
  for (Block *exit : exits)
    saved -= weight(*exit);
  if (saved <= 0.0)
    return;
  unsigned reg = argument->type.reg;
  for (Operation *reader : readers) {
    Value *recreated = emitRestore(*reader, v, reg);
    for (Operand *o : reader->operands)
      if (carrying.contains(o->get()))
        o->set(recreated);
  }
  DenseMap<Block *, Value *> at_exit;
  for (Block *exit : exits)
    at_exit[exit] = emitRestore(topOf(*exit), v, reg);
  for (auto &[use, exit] : outside)
    use->set(at_exit.lookup(exit));
}
