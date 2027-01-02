//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Register allocation: copies, spill slots, what an eviction costs and whom
// it turns out, preservation of a value across a clobber, and the exchange
// of an unsaved register for one that lives across calls.
//
//===----------------------------------------------------------------------===//

#include "Machine/RegAllocImpl.h"

using namespace lamvil;
using namespace lamvil::mir;

constexpr int64_t no_next_use = int64_t(1) << 30;

Value *Allocator::copyValue(RegAllocState &s, Value *v, Operation &before, unsigned reg_class) {
  Value *copy = duplicateValue(before, v, reg_class);
  s.instructions_inserted = true;
  return copy;
}

// The slot v spills to, created the first time it is asked for. The store
// that fills it is placed once the function is allocated.
StackObject *Allocator::stackObject(Value *v) {
  if (StackObject *slot = spill_infos.lookup(v))
    return slot;
  Value *leader = leaderOf(v);
  StackObject *slot = spill_infos.lookup(leader);
  if (!slot) {
    // As large as the largest of the values that share it.
    auto group = spill_groups.find(leader);
    auto consider = [&](Value *member) {
      StackObject &made = target.makeSpillSlot(*member);
      if (!slot || made.size > slot->size)
        slot = &made;
    };
    if (group == spill_groups.end())
      consider(v);
    else
      for (Value *member : group->second)
        consider(member);
    spill_infos[leader] = slot;
  }
  spill_infos[v] = slot;
  return slot;
}

// Give up the register of original, noting that its slot has to be filled.
// Before records where the value left its register, not where the store
// goes. Only an eviction that finds the slot empty is recorded, and a
// rematerializable value needs no slot.
void Allocator::spillValue(RegAllocState &s, Value *original, Operation &before) {
  Value *v = s.current.find(original)->second;
  unsigned reg = v->type.reg;
  if (!isRematerializable(original)) {
    if (!callee_saved.empty())
      noteFrameUse(s.b);
    if (!s.in_memory.contains(original)) {
      stackObject(original);
      auto point = s.preservation_points.find(original);
      Block *b = before.parent;
      unsigned index = indexOf(before);
      spill_points[original].push(point != s.preservation_points.end()
                                      ? point->second
                                      : SpillPoint{b, index ? b->operations[index - 1] : nullptr, v});
    }
    s.in_memory.insert(original);
  }
  freeRegister(s, v, reg);
}

// Restore original into reg as a new value.
Value *Allocator::restoreValue(RegAllocState &s, Value *original, Operation &before, unsigned reg) {
  Value *reloaded;
  if (isRematerializable(original)) {
    reloaded = &target.rematerialize(before, *original);
  } else {
    StackObject *slot = spill_infos.find(original)->second;
    reloaded = &target.reload(before, *slot);
    local_reloads[reloaded] = slot;
  }
  standIn(reloaded, original);
  assignRegister(s, reloaded, reg);
  s.instructions_inserted = true;
  return reloaded;
}

// The one value whose eviction frees Reg: the only value on any of its
// units, which may hold the whole register, a part of it or more.
Value *Allocator::registerOccupant(RegAllocState &s, unsigned reg) {
  Value *occupant = nullptr;
  bool several = false;
  forEachUnit(units(reg), [&](unsigned unit) {
    Value *v = s.reg_unit2_value[unit];
    if (!v)
      return;
    if (!occupant)
      occupant = v;
    else if (occupant != v)
      several = true;
  });
  return several ? nullptr : occupant;
}

// The values on any unit of reg.
SmallVector<Value *, 2> Allocator::registerOccupants(RegAllocState &s, unsigned reg) {
  SmallVector<Value *, 2> occupants;
  forEachUnit(units(reg), [&](unsigned unit) {
    Value *v = s.reg_unit2_value[unit];
    if (v && !is_contained(occupants, v))
      occupants.push_back(v);
  });
  return occupants;
}

int64_t Allocator::nextUseDistance(const FlowCursor &next_uses, Value *v) {
  return next_uses.lookahead(*v).getDistance();
}

// Whether a clobber in this block takes the register of v before its next
// use.
bool Allocator::doomed(RegAllocState &s, Value *v) {
  FlowSummary ahead = s.next_uses.lookahead(*v);
  return clobbered(ahead.local_before_use, s.getRegister(v));
}

BlockReads::BlockReads(unsigned num_values, ArrayRef<Read> reads) {
  begin.assign(num_values + 1, 0);
  for (auto &[v, position] : reads)
    ++begin[v->id + 1];
  for (unsigned i = 0; i != num_values; ++i)
    begin[i + 1] += begin[i];
  positions.extend(reads.size());
  OwnedVec<unsigned> next;
  next.append({begin.begin(), num_values});
  for (auto &[v, position] : reads)
    positions[next[v->id]++] = position;
}

bool BlockReads::isReadIn(const Value &v, const Loop &l) const {
  if (v.id + 1 >= begin.size())
    return false;
  auto last = positions.begin() + begin[v.id + 1];
  auto first = std::lower_bound(positions.begin() + begin[v.id], last, l.begin);
  return first != last && *first < l.end;
}

void Allocator::collectReads() {
  Temp &temp = f.alloc.temp;
  Vec<BlockReads::Read> reads;
  ArrayRef<Block *> blocks = loops.getBlocks(loops.getRoot());
  for (unsigned i = 0, e = blocks.size(); i != e; ++i) {
    for (Operation *op : blocks[i]->operations)
      for (Operand *o : op->operands)
        reads.push(temp, {o->get(), i});
    for (BlockEdge *edge : blocks[i]->outs)
      for (Operand *o : edge->operands)
        reads.push(temp, {o->get(), i});
  }
  reads_before = BlockReads(f.getNumValueIds(), reads);
}

// Find out what the blocks of each loop read and clobber, their peak demand
// per bank and the cost of rebuilding an invariant at the entry of a
// loop: a spilled invariant that is expected in a register at the header is
// recreated on every back edge, if the loop reads it where it could use the
// register as it is.
void Allocator::prepareLoopCosts(const RegisterPressure *pressure) {
  loop_clobbers.assign(loops.getNumLoops(), RegUnits());
  loop_pressure.assign(loops.getNumLoops(), {});
  block_clobbers.assign(f.getNumBlockNumbers(), {});
  // Inner loops first.
  for (unsigned number = loops.getNumLoops(); number--;) {
    const Loop *l = &loops.getLoop(number);
    RegUnits &clobbers = loop_clobbers[l->number];
    auto &peak = loop_pressure[l->number];
    if (l->depth && pressure)
      peak.assign(target.pressure_banks.size(), 0);
    for (Loop::Member m : l->members) {
      if (Loop *child = m.l) {
        clobbers |= loopClobbers(*child);
        for (unsigned bank = 0, e = peak.size(); bank != e; ++bank)
          peak[bank] = std::max(peak[bank], loop_pressure[child->number][bank]);
        continue;
      }
      Block *b = m.b;
      RegUnits &in_block = block_clobbers[b->number];
      for (Operation *op : b->operations)
        in_block |= operationClobbers(*op);
      clobbers |= in_block;
      if (peak.empty())
        continue;
      ArrayRef<unsigned> demand = pressure->blocks[b->number];
      for (unsigned bank = 0, e = peak.size(); bank != e; ++bank)
        peak[bank] = std::max(peak[bank], demand[bank]);
    }
  }
  if (loops.getNumLoops() == 1)
    return;
  collectReads();
  // Again, so the first loop of a value is the innermost around it.
  for (unsigned number = loops.getNumLoops(); --number;) {
    const Loop *l = &loops.getLoop(number);
    Block *header = l->getHeader();
    for (Value *v : live->getLiveIn(*header)) {
      if (!isRematerializable(v) || loops.contains(*l, *v->getBlock()))
        continue;
      if (readsInPlace(v, l))
        loop_rematerialization[v][l] = weight(*header);
    }
  }
}

// Whether swapping operands of the reader of Use, which is tied, ties a value
// computed in l instead.
bool Allocator::tiesOtherOperand(const Operand &use, const Loop *l) {
  Operation &reader = *use.getOperation();
  SmallVector<Commutation, 2> swaps;
  target.getCommutations(reader, swaps);
  return any_of(swaps, [&](const Commutation &swap) {
    if (swap.index0 != use.number && swap.index1 != use.number)
      return false;
    unsigned other = swap.index0 == use.number ? swap.index1 : swap.index0;
    Value *v = reader.operands[other]->get();
    return v != use.get() && !isRematerializable(v) && loops.contains(*l, *v->getBlock());
  });
}

// Whether l reads v where a register that holds it saves something. A read in
// a fixed register, a tied one and an edge operand need a copy anyway, but for
// a tied read that can swap with a value of the loop. A copy still saves
// something where it is cheaper than the recreation and the peak demand of the
// loop leaves the bank of v a register.
bool Allocator::readsInPlace(Value *v, const Loop *l) {
  bool cheaper = target.getRecreationCost(*v) > 1.0 && hasRoom(v, l);
  for (Operand &use : v->uses()) {
    Operation *reader = use.getOperation();
    if (!reader || !loops.contains(*l, *reader->parent))
      continue;
    if (use.c.kind == Constraint::RegClass ? use.c.tied_to < 0 || cheaper || tiesOtherOperand(use, l)
                                           : use.c.kind == Constraint::FixedReg && cheaper)
      return true;
  }
  return false;
}

// Whether the registers of the bank of v hold the peak demand of l but for
// the values that live through the outermost loop around it unread.
bool Allocator::hasRoom(Value *v, const Loop *l) {
  ArrayRef<unsigned> peak = loop_pressure[l->number];
  if (peak.empty())
    return false;
  const Loop *outermost = l;
  while (outermost->parent && outermost->parent->depth > 0)
    outermost = outermost->parent;
  SmallVector<Value *, 16> passing;
  for (Value *live_in : live->getLiveIn(*l->getHeader()))
    if (!reads_before.isReadIn(*live_in, *outermost))
      passing.push_back(live_in);
  for (unsigned bank = 0, e = target.pressure_banks.size(); bank != e; ++bank) {
    const PressureBank &pb = target.pressure_banks[bank];
    if (!pb.domain(v->type))
      continue;
    int64_t unread = count_if(passing, [&](Value *live_in) { return pb.domain(live_in->type) != 0; });
    if (int64_t(peak[bank]) - unread > int64_t(pb.getCapacity()))
      return false;
  }
  return true;
}

double Allocator::rematerializationCost(RegAllocState &s, Value *v) {
  double cost = s.next_uses.lookahead(*v).use_weight;
  auto it = loop_rematerialization.find(v);
  if (it != loop_rematerialization.end())
    for (auto &[l, weight] : it->second)
      if (&s.b == v->getBlock() || loops.contains(*l, s.b))
        cost = std::max(cost, weight);
  return cost * target.getRecreationCost(*v);
}

// The weighted store that spilling v adds: none with a valid stack copy,
// else one at its definition or here, whichever is colder.
double Allocator::spillStoreCost(RegAllocState &s, Value *v) {
  if (s.in_memory.contains(v))
    return 0.0;
  return std::min(weight(*v->getBlock()), weight(s.b));
}

// Free a register of Class by spilling who holds it. An eviction that a
// clobber makes inevitable comes first, then values defined outside the loop
// and unused in it; the rest rank by their store plus their restores per
// instruction of distance to their next use. With farther_than, only values
// used further away than that go, and only for a work of max_cost at most.
unsigned Allocator::evictRegister(RegAllocState &s, unsigned reg_class, Operation &before, const SortedValueSet &keep,
                                  const RegUnits &avoid_units, int64_t farther_than, const Loop *l, double max_cost) {
  Value *victim = nullptr;
  unsigned victim_reg = 0;
  std::tuple<bool, bool, double, int64_t> victim_key;
  if (!l)
    l = getLoop(s.b);
  for (PhysReg reg : getMembers(reg_class)) {
    if (clobbered(avoid_units, reg))
      continue;
    Value *occupant = registerOccupant(s, reg);
    if (!occupant || keep.contains(occupant))
      continue;
    int64_t distance = nextUseDistance(s.next_uses, occupant);
    bool is_doomed = doomed(s, occupant);
    if (!is_doomed && distance <= farther_than)
      continue;
    bool dormant = l && l->depth > 0 && !reads_before.isReadIn(*occupant, *l) &&
                   !is_contained(demoted_arguments, occupant) && !loops.contains(*l, *occupant->getBlock());
    double cost = is_doomed ? 0.0 : twoPartCost(s, occupant, distance);
    std::tuple<bool, bool, double, int64_t> key(is_doomed, dormant, -cost, distance);
    if (!victim || key > victim_key) {
      victim = occupant;
      victim_reg = reg;
      victim_key = key;
    }
  }
  // A value that is lost anyway goes first. Otherwise take an unsaved register if that is cheaper, also compared with
  // what turning out values has cost so far.
  if (!victim || !std::get<0>(victim_key))
    if (Unsaved u = cheapestUnsaved(s.b, reg_class, avoid_units); u.reg && u.cost <= max_cost) {
      const bool is_dormant = l && l->depth > 0;
      if (!victim || std::pair(is_dormant, -u.cost) >= std::pair(std::get<1>(victim_key), std::get<2>(victim_key)) ||
          paysForSave(s.b, u.reg, spillRestoreCost(s, victim) / 2.0))
        return saveHere(s, u.reg);
    }
  if (!victim || (!std::get<0>(victim_key) && spillRestoreCost(s, victim) > max_cost))
    return 0;
  // A free register that the victim can stay in is cheaper than its slot.
  unsigned bank = target.getCopyClass(*s.current.find(victim)->second);
  RegUnits avoid = loopLocalClobbers(s, avoidUnits(s, victim));
  auto is_refuge = [&](PhysReg reg) { return available(s.assigned_units, reg) && !clobbered(avoid, reg); };
  if (bank == no_class || none_of(getMembers(bank), is_refuge) ||
      !tryPreserve(s, victim, before, /*preferred=*/0, bank))
    spillValue(s, victim, before);
  return victim_reg;
}

// What an eviction costs: the store in full, since it is paid once whatever
// comes next, and the restores per instruction of distance to the next use.
// The recreation of a constant is divided like a restore. The distance divides
// without its loop exit penalties.
double Allocator::twoPartCost(RegAllocState &s, Value *v, int64_t distance) {
  if (distance < no_next_use)
    distance %= FlowInfo::loop_exit_penalty;
  double divisor = double(std::max<int64_t>(distance, 1));
  if (isRematerializable(v))
    return rematerializationCost(s, v) / divisor;
  FlowSummary ahead = s.next_uses.lookahead(*v);
  return 2.0 * (spillStoreCost(s, v) + ahead.use_weight / divisor);
}

// Whether the function has to have set up its frame before op.
static bool usesFrame(const Operation &op) {
  if (op.hasTrait(Trait::Call))
    return !op.hasTrait(Trait::Terminator);
  ArrayRef<Property> props(op.props, op.name->fields.size());
  return any_of(props, [](const Property &p) { return p.address.has_address && p.address.address.object; });
}

// What a push and a pop cost in comparison with two accesses to a slot. They are shorter, and a register has no
// latency, so that a function runs as fast with more of them if no loop runs more often than the function and it does
// not call itself. For size they are always better, however rarely the accesses run, so that their cost only decides
// between registers.
constexpr double default_save_price = 1.4, save_price_without_loops = 0.1, save_price_for_size = 1e-5;

// Find the callee-saved registers that cost a save. The function saves those that an operation writes anyway.
void Allocator::findUnsaved(ArrayRef<PhysReg> registers) {
  // Nothing to keep in a function that does not return.
  if (f.getExit().ins.empty())
    return;
  RegUnits taken;
  for (const Block *b : {&f.getEntry(), &f.getExit()})
    for (const Value *v : b->arguments)
      if (v->type.kind == Constraint::FixedReg)
        taken |= units(v->type.reg);
  for (Block *b : f.blocks)
    for (Operation *op : b->operations) {
      taken |= operationClobbers(*op);
      for (const Value *v : op->results)
        if (v->type.kind == Constraint::FixedReg)
          taken |= units(v->type.reg);
    }
  for (PhysReg reg : registers)
    if (!clobbered(taken, reg)) {
      unsaved |= units(reg);
      callee_saved.push_back(reg);
    }
  if (callee_saved.empty())
    return;
  unallocatable_units |= unsaved;
  bool repeats = f.hasProperty(FunctionProperty::CallsItself);
  for (unsigned number = 1; number != loops.getNumLoops(); ++number)
    repeats |= weight(*loops.getLoop(number).getHeader()) > weight(f.getEntry());
  save_price = f.hasProperty(FunctionProperty::OptimizesSize) ? save_price_for_size
               : repeats                                      ? default_save_price
                                                              : save_price_without_loops;
  for (Block *b : f.blocks)
    if (any_of(b->operations, [](const Operation *op) { return usesFrame(*op); }))
      noteFrameUse(*b);
}

// Whether to take an unsaved register rather than to turn out a value for
// which that costs cost. Each time the value may be the cheaper one, but its
// register is free only until its next use, and the unsaved one for good. So
// once the function has spent as much on values as the save costs, take the
// register.
bool Allocator::paysForSave(Block &b, unsigned reg, double cost) {
  spent_beside_saves += cost;
  if (spent_beside_saves < saveCost(b, reg))
    return false;
  spent_beside_saves = 0.0;
  return true;
}

// How often the hottest block that writes reg while v lives runs: there v has
// to leave the register. Infinite if there is none.
double Allocator::clobberWeight(RegAllocState &s, Value *v, unsigned reg) {
  auto clobbers = [&](unsigned number) { return clobbered(block_clobbers[number], reg); };
  if (clobbers(s.b.number))
    return weight(s.b);
  double heaviest = 0.0;
  live->forEachLiveIn(*v, [&](unsigned number) {
    if (clobbers(number))
      heaviest = std::max(heaviest, weight(number));
  });
  // Otherwise a value that v is passed on to meets the write.
  return heaviest ? heaviest : HUGE_VAL;
}

// A register of Class, spilling someone out of one if needed. Distance is
// how far the next use of placed, which takes it, is.
unsigned Allocator::takeRegister(RegAllocState &s, unsigned reg_class, Operation &before, const SortedValueSet &keep,
                                 const RegUnits &avoid_units, int64_t distance, const Loop *l, Value *placed) {
  unsigned available = availableFromClass(s.assigned_units, reg_class, avoid_units);
  if (available && !clobbered(avoid_units, available))
    return available;
  if (avoid_units.any()) {
    // Only registers that are clobbered later are free. Evicting a value that
    // is needed later out of one it may keep pays for itself once and leaves
    // this value in a register throughout, unless saving this one where it is
    // clobbered is colder.
    double max_cost = available && placed ? 4.0 * clobberWeight(s, placed, available) : HUGE_VAL;
    if (unsigned reg = evictRegister(s, reg_class, before, keep, avoid_units, distance, l, max_cost))
      return reg;
  }
  if (available)
    return available;
  unsigned reg = evictRegister(s, reg_class, before, keep, avoid_units);
  if (!reg && avoid_units.any())
    reg = evictRegister(s, reg_class, before, keep);
  if (!reg) {
    // `keep` also has the values whose copies are in the fixed registers of a call already. A call with the arguments
    // of preserve_none leaves four registers, and such values can be in all of them.
    SortedValueSet read;
    for (Value *v : before.results)
      read.insert(v);
    for (Operand *o : before.operands)
      read.insert(origin(o->get()));
    reg = evictRegister(s, reg_class, before, read);
  }
  if (!reg)
    unreachable("no register can be freed");
  return reg;
}

// Additional work until the next restore, in weighted instructions: a stack
// copy removes the store, a constant needs only its recreation.
double Allocator::spillRestoreCost(RegAllocState &s, Value *v) {
  FlowSummary ahead = s.next_uses.lookahead(*v);
  if (isRematerializable(v))
    return rematerializationCost(s, v);
  return 2.0 * (spillStoreCost(s, v) + ahead.use_weight);
}

// Move a live value to a register that survives a conflict at before. Only
// free registers are candidates, those of its class or of Class. The operands
// of before keep their locations; later uses find the copy through the current
// value.
bool Allocator::tryPreserve(RegAllocState &s, Value *original, Operation &before, unsigned preferred,
                            unsigned reg_class) {
  if (isRematerializable(original))
    return false;
  Value *current = s.current.find(original)->second;
  if (reg_class == no_class)
    reg_class = target.getCopyClass(*current);
  if (reg_class == no_class || weight(s.b) >= spillRestoreCost(s, original))
    return false;
  // A reload may be in any register, also in one that does not keep all of a vector during a call.
  reg_class = reloadClass(original, reg_class);
  // The operand that reads the value last, if its turn has not come: it can be in a register that before clobbers.
  const Operand *last_read = nullptr;
  for (const Operand *o : before.operands)
    if (o->last_use && o->c.tied_to < 0 && origin(o->get()) == original &&
        (o->c.kind == Constraint::RegClass ||
         (o->c.kind == Constraint::FixedReg && o->get()->type.assignedReg() != o->c.reg)))
      last_read = o;
  RegUnits forbidden_by_op;
  if (last_read) {
    for (const Operand *o : before.operands)
      if (o != last_read && o->c.kind == Constraint::FixedReg)
        forbidden_by_op |= units(o->c.reg);
  } else {
    forbidden_by_op = operationClobbers(before);
  }
  // Dead inputs and unused outputs may have been freed already.
  for (Operand *o : before.operands)
    if (unsigned reg = o->get()->type.assignedReg())
      forbidden_by_op |= units(reg);
  for (Value *result : before.results)
    if (unsigned reg = result->type.assignedReg())
      forbidden_by_op |= units(reg);
  const RegUnits forbidden = forbidden_by_op | unallocatable_units;
  if (!preferred && last_read && last_read->c.kind == Constraint::FixedReg && contains(reg_class, last_read->c.reg) &&
      available(forbidden | s.assigned_units, last_read->c.reg))
    preferred = last_read->c.reg;
  unsigned reg;
  if (preferred) {
    reg = preferred;
    if (!contains(reg_class, reg) || !available(forbidden | s.assigned_units, reg))
      return false;
  } else {
    RegUnits avoid_units = avoidUnits(s, original);
    reg = availableFromClass(forbidden | s.assigned_units, reg_class, avoid_units);
    // A register that a call ahead overwrites would take another copy.
    if (reg ? clobbered(avoid_units, reg) && calls_ahead.contains(&s.b) : before.hasTrait(Trait::Call))
      if (unsigned saved = takeUnsaved(s, reg_class, forbidden_by_op | (reg ? avoid_units : RegUnits()), [&] {
            return spillStoreCost(s, original) + laterReloads(s, original, before) - weight(s.b);
          }))
        reg = saved;
  }
  if (!reg)
    return false;
  // A later store must not read the original register after it was reused:
  // remember the point in front of the copy.
  if (!s.in_memory.contains(original)) {
    unsigned index = indexOf(before);
    s.preservation_points.try_emplace(
        original, SpillPoint{before.parent, index ? before.parent->operations[index - 1] : nullptr, current});
  }
  Value *saved = copyValue(s, current, before);
  standIn(saved, original);
  freeRegister(s, current, current->type.reg);
  assignRegister(s, saved, reg);
  return true;
}

// An unsaved register of Class, if its store and its restore on the way out
// cost no more than what a value saves that lives there: its own store and a
// reload after each call that it is read after. The cheapest register goes.
// The factor is only for evictions: without it, the code here is
// shorter and as fast.
// Most calls find none, and get_benefit is slow.
unsigned Allocator::takeUnsaved(RegAllocState &s, unsigned reg_class, const RegUnits &forbidden,
                                function_ref<double()> get_benefit) {
  const Unsaved u = cheapestUnsaved(s.b, reg_class, forbidden);
  if (!u.reg || u.cost > default_save_price * get_benefit())
    return 0;
  return saveHere(s, u.reg);
}

// Where code that is to run once for b goes: in front of every loop.
Block &Allocator::aboveLoops(Block &b) {
  const Loop *l = getLoop(b);
  if (l->depth == 0)
    return b;
  while (l->parent && l->parent->depth > 0)
    l = l->parent;
  Block *header = l->getHeader();
  auto *above = dominators.getNode(header)->getIDom();
  return above ? *above->getBlock() : *header;
}

// Have the function save the unsaved register reg, which a value of b is to take.
void Allocator::save(Block &b, unsigned reg) {
  saves |= saveOf(reg);
  unsaved &= ~units(reg);
  unallocatable_units &= ~units(reg);
  noteFrameUse(b);
}

// Have the function save the unsaved register reg, and make it free in the block of s. Returns reg.
unsigned Allocator::saveHere(RegAllocState &s, unsigned reg) {
  save(s.b, reg);
  s.assigned_units &= ~units(reg);
  return reg;
}

// The function saves registers where it sets up its frame.
void Allocator::noteFrameUse(Block &b) {
  save_region = &aboveLoops(save_region ? *dominators.findNearestCommonDominator(save_region, &b) : b);
}

// What taking the unsaved register reg in b costs: its store and its reload.
// The function saves all of them in one place, so if that
// has to move up for this one, the others cost more as well.
double Allocator::saveCost(Block &b, unsigned reg) {
  Block &region = aboveLoops(save_region ? *dominators.findNearestCommonDominator(save_region, &b) : b);
  double cost = 0.0;
  if (save_region)
    cost = std::popcount(saves) * (weight(region) - weight(*save_region));
  if (!(saves & saveOf(reg)))
    cost += weight(region);
  return save_price * std::max(0.0, cost);
}

// The unsaved register of Class outside avoid_units that costs least to take in b. Its number is 0 if there is none.
Allocator::Unsaved Allocator::cheapestUnsaved(Block &b, unsigned reg_class, const RegUnits &avoid_units) {
  Unsaved best;
  for (PhysReg reg : callee_saved)
    if (clobbered(unsaved, reg) && contains(reg_class, reg) && !clobbered(avoid_units, reg))
      if (const double cost = saveCost(b, reg); cost < best.cost)
        best = {reg, cost};
  return best;
}

// What reloads of v cost from op on, which is a call or defines v, if v is only
// in memory behind each call: one serves the reads up to the next call.
double Allocator::laterReloads(RegAllocState &s, Value *v, Operation &op) {
  v = origin(v);
  int position = positions.lookup(&op);
  if (position < 0)
    return 0.0;
  ArrayRef<EntryReloads> entries = entryReloads(v);
  auto entry = [&](const Block &b) { return lookupReloads(entries, b); };
  FutureReloads of_arguments;
  for (const PassedOn &p : passed_on.lookup(v))
    if (p.edge->source == &s.b)
      of_arguments += argumentReloads(p);
  ArrayRef<unsigned> calls = calls_of[s.b.number];
  if (calls.empty() || calls.back() < unsigned(position))
    return (successorReloads(s.b, entry) += of_arguments).in_register;
  ArrayRef<Read> all = reads.lookup(v);
  auto is_before = [&](const Read &r) { return postorder_of[r.b->number] < postorder_of[s.b.number]; };
  return reloadsBehindCalls(s.b, readsIn(s.b, partition_point(all, is_before), all.end()), position, of_arguments,
                            entry);
}

// Those from first on that are in b.
ArrayRef<Allocator::Read> Allocator::readsIn(const Block &b, const Read *first, const Read *end) {
  const Read *last = first;
  while (last != end && last->b == &b)
    ++last;
  return ArrayRef<Read>(first, last - first);
}

// What the reloads of a value cost behind the calls of b at position or later, of which there is at least one, and from
// there on. `reads_in_b`: those of the value. `of_arguments`: what those of the arguments cost that b passes it to.
// `entry`: what they cost from the entry of a block on.
template <class Entry>
double Allocator::reloadsBehindCalls(Block &b, ArrayRef<Read> reads_in_b, unsigned position, FutureReloads of_arguments,
                                     Entry entry) {
  ArrayRef<unsigned> calls = calls_of[b.number];
  double total = 0.0;
  // An operand of the next call is read in front of it.
  for (unsigned i = calls.size(); i-- != 0 && calls[i] >= position;) {
    bool is_last = i + 1 == calls.size();
    double cost = 0.0;
    for (const Read &r : reads_in_b)
      if (r.position > calls[i] && (is_last || r.position <= calls[i + 1]))
        cost += r.reload_cost;
    total += std::min(cost, 1.0) * weight(b);
    if (is_last)
      total += (successorReloads(b, entry) += of_arguments).at(cost != 0.0);
  }
  return total;
}

ArrayRef<Allocator::EdgeShare> Allocator::sharesOf(const Block &b) const {
  const unsigned i = postorder_of[b.number];
  return {shares.begin() + first_share[i], first_share[i + 1] - first_share[i]};
}

// What the reloads of a value cost behind b where it is live into, by where the value is at the end of b.
template <class Entry> Allocator::FutureReloads Allocator::successorReloads(const Block &b, Entry entry) {
  FutureReloads result;
  for (const auto &[edge, share] : sharesOf(b)) {
    const FutureReloads behind = entry(*edge->dest);
    result.in_memory += behind.in_memory * share;
    result.in_register += behind.in_register * share;
  }
  return result;
}

// What the reloads of the argument behind the edge cost. The argument is where the value is that is passed to it, as
// they can share a slot.
Allocator::FutureReloads Allocator::argumentReloads(const PassedOn &p) {
  auto it = entry_reloads.find(p.argument);
  if (it == entry_reloads.end())
    return {};
  FutureReloads result = lookupReloads(it->second, *p.edge->dest);
  for (const auto &[edge, share] : sharesOf(*p.edge->source))
    if (edge == p.edge)
      return {result.in_memory * share, result.in_register * share};
  return {};
}

Allocator::FutureReloads Allocator::lookupReloads(ArrayRef<EntryReloads> entries, const Block &b) const {
  const unsigned at = postorder_of[b.number];
  auto it = partition_point(entries, [&](const EntryReloads &e) { return e.postorder < at; });
  return it != entries.end() && it->postorder == at ? it->reloads : FutureReloads();
}

// What the reloads of v cost from the entry of each block on that it is live into, or whose argument it is. `depth`:
// how many arguments v has been passed on to. An argument that is passed on to itself has no cost in the next round.
ArrayRef<Allocator::EntryReloads> Allocator::entryReloads(Value *v, unsigned depth) {
  constexpr unsigned max_depth = 8;
  if (auto [it, fresh] = entry_reloads.try_emplace(v); !fresh)
    return it->second;
  ArrayRef<PassedOn> passed = passed_on.lookup(v);
  if (depth != max_depth)
    for (const PassedOn &p : passed)
      entryReloads(p.argument, depth + 1);
  for (const PassedOn &p : passed)
    reloads_of_arguments[p.edge->source->number] += argumentReloads(p);
  OwnedVec<EntryReloads> &entries = entry_reloads[v];
  bool is_cyclic = false;
  auto add = [&](unsigned number) {
    if (postorder_of[number] == ~0u)
      return;
    entries.push({postorder_of[number], {}});
    is_cyclic |= is_reentered[number];
  };
  live->forEachLiveIn(*v, add);
  if (!v->getDefiningOperation())
    add(v->getBlock()->number);
  sort(entries, [](const EntryReloads &l, const EntryReloads &r) { return l.postorder < r.postorder; });
  ArrayRef<Read> all = reads.lookup(v);
  auto entry = [&](const Block &b) { return reloads_of_block[b.number]; };
  // One round is exact without a loop. Around one, the costs converge only in the limit; a few rounds are close.
  constexpr unsigned rounds = 4;
  for (unsigned round = 0; round != rounds; ++round) {
    bool changed = false;
    // Both are in postorder.
    const Read *next = all.begin();
    for (const EntryReloads &e : entries) {
      Block &b = *postorder[e.postorder];
      while (next != all.end() && postorder_of[next->b->number] < e.postorder)
        ++next;
      ArrayRef<Read> reads_in_b = readsIn(b, next, all.end());
      ArrayRef<unsigned> calls = calls_of[b.number];
      const FutureReloads of_arguments = reloads_of_arguments[b.number];
      double cost = 0.0;
      for (const Read &r : reads_in_b)
        if (calls.empty() || r.position <= calls.front())
          cost += r.reload_cost;
      cost = std::min(cost, 1.0) * weight(b);
      FutureReloads fresh;
      if (!calls.empty())
        fresh.in_memory = fresh.in_register = reloadsBehindCalls(b, reads_in_b, 0, of_arguments, entry);
      else
        fresh = successorReloads(b, entry) += of_arguments, fresh.in_memory = fresh.at(cost != 0.0);
      fresh.in_memory += cost;
      FutureReloads &old = reloads_of_block[b.number];
      changed |= fresh.in_memory - old.in_memory > 1e-2 * fresh.in_memory ||
                 fresh.in_register - old.in_register > 1e-2 * fresh.in_register;
      old = fresh;
    }
    if (!changed || !is_cyclic)
      break;
  }
  for (EntryReloads &e : entries)
    e.reloads = std::exchange(reloads_of_block[postorder[e.postorder]->number], FutureReloads());
  for (const PassedOn &p : passed)
    reloads_of_arguments[p.edge->source->number] = {};
  return entries;
}

// For the exchange at calls: find the calls, what a reload for each read costs
// and the blocks that a call follows.
void Allocator::findCalls() {
  positions = IdMap<int>(f.getNumOperationIds(), -1);
  calls_of.resize(f.getNumBlockNumbers());
  SmallVector<Block *, 16> pending;
  for (Block *b : f.blocks) {
    for (unsigned i = 0, e = b->operations.size(); i != e; ++i) {
      positions[b->operations[i]] = i;
      if (b->operations[i]->hasTrait(Trait::Call))
        calls_of[b->number].push(i);
    }
    if (!calls_of[b->number].empty()) {
      calls_ahead.insert(b);
      pending.push_back(b);
    }
  }
  if (pending.empty())
    return;
  while (!pending.empty()) {
    Block *b = pending.pop_back_val();
    for (BlockEdge *edge : b->ins)
      if (calls_ahead.insert(edge->source))
        pending.push_back(edge->source);
  }
  postorder.append({reverse_post_order.begin(), reverse_post_order.end()});
  std::reverse(postorder.begin(), postorder.end());
  postorder_of.assign(f.getNumBlockNumbers(), ~0u);
  for (unsigned i = 0, e = postorder.size(); i != e; ++i)
    postorder_of[postorder[i]->number] = i;
  reloads_of_block.assign(f.getNumBlockNumbers(), FutureReloads());
  reloads_of_arguments.assign(f.getNumBlockNumbers(), FutureReloads());
  reads.reset(f.getNumValueIds());
  passed_on.reset(f.getNumValueIds());
  for (Block *b : postorder) {
    for (unsigned i = 0, e = b->operations.size(); i != e; ++i) {
      Operation *op = b->operations[i];
      for (Operand *o : op->operands) {
        if (!o->get()->type.isRegister())
          continue;
        // The reload for any other read takes the place of a copy or becomes
        // part of the operation, but it is a load all the same.
        bool needs_register =
            o->c.kind == Constraint::RegClass && o->c.tied_to < 0 && !target.foldsReload(*op, o->number);
        reads[o->get()].push_back({b, i, needs_register ? 1.0 : 0.5});
      }
    }
    first_share.push(shares.size());
    ArrayRef<double> edge_probabilities = probabilities.get(*b);
    for (unsigned i = 0, e = b->outs.size(); i != e; ++i) {
      const BlockEdge *const edge = b->outs[i];
      const double dest_weight = weight(*edge->dest);
      shares.push({edge, dest_weight > 0 ? weight(*b) * edge_probabilities[i] / dest_weight : 0.0});
      for (Operand *o : edge->operands) {
        Value *argument = edge->dest->arguments[o->number];
        if (!o->get()->type.isRegister())
          continue;
        // The result of the function, for example.
        if (argument->type.kind == Constraint::FixedReg)
          reads[o->get()].push_back({b, unsigned(b->operations.size()), 0.5});
        else if (argument->type.isRegister())
          passed_on[o->get()].push_back({edge, argument});
      }
    }
  }
  first_share.push(shares.size());
  is_reentered.assign(f.getNumBlockNumbers(), false);
  for (Block *b : postorder)
    for (BlockEdge *edge : b->outs)
      if (postorder_of[edge->dest->number] >= postorder_of[b->number])
        is_reentered[edge->dest->number] = true;
}

// Empty reg, whatever is in it, because something needs exactly it.
void Allocator::displaceRegister(RegAllocState &s, unsigned reg, Operation &before) {
  forEachUnit(units(reg), [&](unsigned unit) {
    Value *v = s.reg_unit2_value[unit];
    if (v && !tryPreserve(s, v, before))
      spillValue(s, v, before);
  });
}

void Allocator::maybeFreeUnusedValue(RegAllocState &s, Value *v) {
  // Without uses the value may still have to reach a successor: the operand
  // that fed a block argument goes when the argument goes to memory.
  if (v->hasUses() || live->isLiveOut(s.b, *v))
    return;
  const Constraint &type = v->type;
  if (!type.isRegister() || (type.kind == Constraint::FixedReg && isModeled(type.reg)))
    return;
  freeRegister(s, v, type.reg);
}

// Get everything that outlives a call out of the registers it overwrites.
void Allocator::spillAcrossCall(RegAllocState &s, Operation &op) {
  RegUnits clobbers = getClobberedUnits(op);
  SmallVector<Value *, 16> at_risk;
  for (auto &[v, current] : s.current)
    if (clobbered(clobbers, current->type.reg) &&
        none_of(op.results, [&](Value *result) { return origin(result) == v; }))
      at_risk.push_back(v);
  // The store goes in front of the call, so that an operand of the call
  // still reads the register it was put in.
  for (Value *v : at_risk)
    if (!tryPreserve(s, v, op))
      spillValue(s, v, op);
}

// Point o at the value that holds it in a register right now. The register
// is 0 for a value without one and for one that is only in its slot or has
// to be recreated.
std::pair<Value *, unsigned> Allocator::remapOperand(RegAllocState &s, Operand &o) {
  Value *v = o.get();
  const Constraint &type = v->type;
  if (!type.isRegister())
    return {v, 0};
  // Never allocated, so never moved.
  if (type.kind == Constraint::FixedReg && isModeled(type.reg))
    return {v, type.reg};
  Value *current = currentValue(s, v);
  if (!current)
    return {v, 0};
  if (current != v)
    o.set(current);
  return {current, current->type.reg};
}
