//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The lookahead of register allocation, see RegAlloc.h.
//
// Each block is walked once for the events of its values. What a block does to
// the lookahead of a value then has a closed form but for the hints, so that
// a change at the end of a block costs time for the values that changed, and
// what lies in front of each event is written down once the ends are known.
//
//===----------------------------------------------------------------------===//

#include "Machine/RegAlloc.h"
#include <queue>

using namespace lamvil;
using namespace lamvil::mir;

unsigned FlowInfo::UnitSets::get(const RegUnits &units) {
  auto [it, fresh] = numbers.try_emplace(units.bits, sets.size());
  if (fresh)
    sets.push_back(units);
  return it->second;
}

unsigned FlowInfo::UnitSets::findUnion(unsigned a, unsigned b) {
  auto [it, fresh] = unions.try_emplace(std::minmax(a, b), 0);
  if (fresh)
    it->second = get(sets[a] | sets[b]);
  return it->second;
}

//===----------------------------------------------------------------------===//
// Hints
//===----------------------------------------------------------------------===//

// The better of two hints for one register: by weight, then by distance.
static bool isBetter(const FlowHint &a, const FlowHint &b) {
  return a.weight > b.weight || (a.weight == b.weight && a.distance < b.distance);
}

// The best hint of each register.
FlowHints FlowInfo::mergeHints(FlowHints a, FlowHints b) {
  if (b.empty() || a == b)
    return a;
  if (a.empty())
    return b;
  SmallVector<FlowHint, 8> merged;
  bool is_a = true, is_b = true;
  auto it_a = a.begin(), it_b = b.begin();
  while (it_a != a.end() || it_b != b.end()) {
    int order = it_a == a.end() ? 1 : it_b == b.end() ? -1 : int((*it_a).reg) - int((*it_b).reg);
    bool take_b = order > 0 || (order == 0 && isBetter(*it_b, *it_a));
    merged.push_back(take_b ? *it_b : *it_a);
    is_a &= !take_b;
    is_b &= take_b || (order == 0 && *it_a == *it_b);
    if (order <= 0)
      ++it_a;
    if (order >= 0)
      ++it_b;
  }
  if (is_a)
    return a;
  if (is_b)
    return b;
  return FlowHints(hint_alloc.copy(std::span<const FlowHint>(merged)).data(), merged.size(), 0);
}

FlowHints FlowInfo::mergeHint(FlowHints hints, FlowHint fresh) {
  if (hints == FlowHints(&fresh, 1, 0))
    return hints;
  FlowHints merged = mergeHints(hints, FlowHints(&fresh, 1, 0));
  // New is a temporary.
  if (merged == FlowHints(&fresh, 1, 0))
    return FlowHints(hint_alloc.create<FlowHint>(fresh), 1, 0);
  return merged;
}

// The hints whose registers do not touch the set.
FlowHints FlowInfo::dropHints(FlowHints hints, unsigned units) {
  auto is_dropped = [&](const FlowHint &h) { return getUnits(h.reg).intersects(sets[units]); };
  if (none_of(hints, is_dropped))
    return hints;
  SmallVector<FlowHint, 8> kept;
  for (const FlowHint &h : hints)
    if (!is_dropped(h))
      kept.push_back(h);
  if (kept.empty())
    return FlowHints();
  return FlowHints(hint_alloc.copy(std::span<const FlowHint>(kept)).data(), kept.size(), 0);
}

//===----------------------------------------------------------------------===//
// Events
//===----------------------------------------------------------------------===//

// The walk up each block that finds the events of its values.
class FlowInfo::Collector {
  // A live value, and the units written since its last read: a write of units
  // all written already adds nothing.
  struct LiveValue {
    unsigned slot;
    RegUnits written;
  };
  // Those that may be in the same registers.
  struct Bank {
    RegUnits domain;
    std::vector<LiveValue> values;
  };

  FlowInfo &flow;
  SmallVector<Bank, 8> banks;
  // in the current block: the slot of each value, and its bank and place there
  // while it is live.
  IdMap<int> slot_of;
  struct Place {
    int bank = -1;
    unsigned index = 0;
  };
  std::vector<Place> places;
  unsigned first_slot = 0;

  unsigned getSlot(const Value *v) {
    int &slot = slot_of[v];
    if (slot < 0) {
      slot = flow.slots.size();
      flow.slots.emplace_back();
      flow.slots.back().v = v;
      places.emplace_back();
    }
    return slot;
  }
  void read(const Value *v);
  void end(unsigned slot);
  void clobber(int64_t position, const RegUnits &units, const Value *reader = nullptr);

public:
  Collector(FlowInfo &flow, unsigned num_values) : flow(flow), slot_of(num_values, -1) {}
  void run(const Block &b, const Liveness &live);
};

void FlowInfo::Collector::read(const Value *v) {
  const RegUnits domain = flow.domains.lookup(v);
  if (!domain.any())
    return;
  unsigned slot = getSlot(v);
  Place &at = places[slot - first_slot];
  if (at.bank >= 0) {
    banks[at.bank].values[at.index].written = RegUnits();
    return;
  }
  at.bank = find_if(banks, [&](const Bank &b) { return b.domain == domain; }) - banks.begin();
  if (at.bank == int(banks.size()))
    banks.push_back({domain, {}});
  at.index = banks[at.bank].values.size();
  banks[at.bank].values.push_back({slot, RegUnits()});
}

void FlowInfo::Collector::end(unsigned slot) {
  Place &at = places[slot - first_slot];
  if (at.bank < 0)
    return;
  std::vector<LiveValue> &values = banks[at.bank].values;
  values[at.index] = values.back();
  places[values.back().slot - first_slot].index = at.index;
  values.pop_back();
  at.bank = -1;
}

void FlowInfo::Collector::clobber(int64_t position, const RegUnits &units, const Value *reader) {
  unsigned set = 0;
  for (Bank &b : banks) {
    if (b.values.empty() || !units.intersects(b.domain))
      continue;
    for (LiveValue &l : b.values) {
      Slot &s = flow.slots[l.slot];
      if (s.v == reader || !(units & ~l.written).any())
        continue;
      l.written |= units;
      // The whole mask: a value in a fixed register may be copied elsewhere
      // to survive the instruction.
      if (!set)
        set = flow.sets.get(units);
      s.clobbered = flow.sets.unite(s.clobbered, set);
      flow.events.push_back({l.slot, int32_t(position), Event::Clobber, set, 0, -1});
    }
  }
}

// The events, last first: per instruction the conflicts of its fixed inputs,
// its reads, its writes and its definitions.
void FlowInfo::Collector::run(const Block &b, const Liveness &live) {
  BlockInfo &info = flow.blocks[b.number];
  info.b = &b;
  info.slots_begin = first_slot = flow.slots.size();
  info.events_begin = flow.events.size();
  places.clear();
  for (Bank &other : banks)
    other.values.clear();
  for (const Value *v : live.getLiveOut(b))
    read(v);
  // An operation that is no instruction takes no room.
  for (const Operation *op : b.operations) {
    flow.positions[op] = info.end;
    if (!op->hasTrait(Trait::NoCode))
      info.end += 4;
  }
  for (const Operation *op : reverse(b.operations)) {
    int32_t position = flow.positions.lookup(op);
    for (const Value *r : op->results)
      if (flow.domains.lookup(r).any()) {
        unsigned slot = getSlot(r);
        end(slot);
        flow.slots[slot].defined = true;
        flow.events.push_back({slot, position + 3, Event::Define, 0, 0, -1});
      }
    const RegUnits &clobbers = getClobberedUnits(*op);
    clobber(position + 2, clobbers);
    SmallVector<std::pair<const Value *, unsigned>, 4> fixed_reads;
    for (const Operand *o : op->operands) {
      const Value *v = o->get();
      if (!flow.domains.lookup(v).any() || isArbitrary(v))
        continue;
      unsigned slot = getSlot(v);
      const bool lives_on = places[slot - first_slot].bank >= 0;
      read(v);
      unsigned fixed = 0;
      int tied = -1;
      if (o->c.kind == Constraint::FixedReg) {
        fixed = o->c.reg;
        fixed_reads.push_back({v, fixed});
        // The value needs another register or its slot anyway then.
        if (lives_on && getUnits(fixed).intersects(clobbers))
          fixed = 0;
      } else if (o->c.kind == Constraint::RegClass && o->c.tied_to >= 0) {
        const Value *result = op->results[o->c.tied_to];
        if (flow.domains.lookup(result).any()) {
          tied = getSlot(result);
          flow.slots[tied].tied_source = slot;
        }
      }
      flow.slots[slot].changes_hints |= fixed || tied >= 0;
      flow.events.push_back({slot, position + 1, Event::Use, 0, fixed, tied});
    }
    for (auto [reader, reg] : fixed_reads)
      clobber(position, getUnits(reg), reader);
  }
  for (const Value *argument : b.arguments)
    if (flow.domains.lookup(argument).any())
      getSlot(argument);

  auto events = flow.events.begin() + info.events_begin;
  auto is_later = [](const Event &a, const Event &c) { return a.position > c.position; };
  if (!std::is_sorted(events, flow.events.end(), is_later))
    std::stable_sort(events, flow.events.end(), is_later);
  info.slots_end = flow.slots.size();
  info.events_end = flow.events.size();

  // Group the events by slot.
  std::span<Slot> slots(flow.slots.data() + info.slots_begin, info.slots_end - info.slots_begin);
  ArrayRef<Event> block_events(flow.events.data() + info.events_begin, info.events_end - info.events_begin);
  for (const Event &e : block_events) {
    Slot &s = flow.slots[e.slot];
    ++s.events_end;
    if (e.kind == Event::Use)
      s.first_use = e.position;
  }
  unsigned next = info.events_begin;
  for (Slot &s : slots) {
    s.events_begin = next;
    next += s.events_end;
    s.events_end = s.events_begin;
    slot_of[s.v] = -1;
  }
  flow.event_lists.resize(info.events_end);
  for (unsigned i = info.events_begin; i != info.events_end; ++i)
    flow.event_lists[flow.slots[flow.events[i].slot].events_end++] = i;
}

//===----------------------------------------------------------------------===//
// Propagation
//===----------------------------------------------------------------------===//

double FlowInfo::getWeight(const Block &b) const { return std::min(frequencies.get(b), 1000000.0); }

// What leaving a loop adds to a distance, four positions an instruction.
int64_t FlowInfo::getPenalty(const Block &source, const Block &target) const {
  const Loop *l = loops.getLoopFor(source);
  const Loop *other = loops.getLoopFor(target);
  while (other->depth > l->depth)
    other = other->parent;
  return other == l ? 0 : 4 * loop_exit_penalty;
}

int FlowInfo::findSlot(const Block &b, const Value &v) const {
  if (v.id >= refs_of.size())
    return -1;
  ArrayRef<SlotRef> refs(slot_refs.data() + refs_of[v.id].begin, refs_of[v.id].size);
  // By the order in which the blocks were collected.
  unsigned order = blocks[b.number].slots_begin;
  const SlotRef *it =
      refs.size() == 1 ? refs.begin() : partition_point(refs, [&](SlotRef r) { return r.slot < order; });
  return it != refs.end() && it->block == b.number ? int(it->slot) : -1;
}

struct FlowInfo::EdgeIn {
  const BlockEdge *edge;
  // How many blocks were collected from the block to the source.
  unsigned order;
  int64_t end;
  // What the edge adds to a position in the block.
  int64_t shift;
};

// The slot in the source of the edge for the value of s, a slot of the block.
int FlowInfo::findSlotNear(const Slot &s, const EdgeIn &in) const {
  const Block &source = *in.edge->source;
  // There, if the value lives in each block between the two.
  unsigned at = s.ref + in.order;
  const Slice refs = refs_of[s.v->id];
  if (at - refs.begin < refs.size && slot_refs[at].block == source.number)
    return slot_refs[at].slot;
  return findSlot(source, *s.v);
}

// Merge A, a path on from the end of the block, into what lies ahead there;
// whether that changed anything. Losing the register costs a restore before
// the first use on every path, so the weight is that of the hottest. A
// clobber on one path only is one the value cannot avoid.
bool FlowInfo::mergeExit(Slot &s, const Ahead &a) {
  Ahead &exit = s.exit;
  bool has_changed = !std::exchange(s.reached, true);
  auto set = [&](auto &to, auto x) {
    has_changed |= !(to == x);
    to = x;
  };
  set(exit.next_use, std::min(exit.next_use, a.next_use));
  set(exit.transfer, std::min(exit.transfer, a.transfer));
  set(exit.use_weight, std::max(exit.use_weight, a.use_weight));
  set(exit.may_clobber, sets.unite(exit.may_clobber, a.may_clobber));
  set(exit.affinity, sets.unite(exit.affinity, a.affinity));
  if (!a.hints.empty())
    set(exit.hints, mergeHints(exit.hints, a.hints));
  return has_changed;
}

// What lies ahead of the value of s in front of its first event. Source gets
// the slot whose hints this changes too, or -1.
FlowInfo::Ahead FlowInfo::front(Slot &s, double weight, int &source) {
  Ahead a = s.exit;
  source = -1;
  if (s.first_use >= 0) {
    a.next_use = s.first_use;
    a.use_weight = weight;
  }
  a.may_clobber = sets.unite(a.may_clobber, s.clobbered);
  a.affinity = sets.unite(a.affinity, s.clobbered);
  if (a.hints.empty() && !s.changes_hints)
    return a;
  for (unsigned i = s.events_begin; i != s.events_end; ++i) {
    const Event &e = events[event_lists[i]];
    switch (e.kind) {
    case Event::Clobber:
      a.hints = dropHints(a.hints, e.units);
      break;
    case Event::Use:
      if (e.fixed)
        a.hints = mergeHint(a.hints, {e.fixed, e.position, weight});
      if (e.tied >= 0)
        a.hints = mergeHints(a.hints, slots[e.tied].at_definition);
      break;
    case Event::Define:
      if (s.tied_source >= 0 && !(s.at_definition == a.hints))
        source = s.tied_source;
      s.at_definition = a.hints;
      break;
    }
  }
  return a;
}

// Take what lies ahead of v at the start of b to the ends of the blocks in
// front of b, in whose positions it is further away.
template <class Fn>
void FlowInfo::propagate(const Block &b, ArrayRef<EdgeIn> edges, const Slot &s, const Ahead &front, Fn changed) {
  const Value &v = *s.v;
  bool is_argument = v.owner == &b;
  for (const EdgeIn &in : edges) {
    const Value *incoming = is_argument ? in.edge->operands[v.number]->get() : &v;
    if (isArbitrary(incoming))
      continue;
    const Block &source = *in.edge->source;
    int index = is_argument ? findSlot(source, *incoming) : findSlotNear(s, in);
    if (index < 0 || (is_argument && slots[index].v != incoming))
      continue;
    Ahead a = front;
    if (a.next_use < FlowSummary::never)
      a.next_use += in.shift;
    if (a.transfer < FlowSummary::never)
      a.transfer += in.shift;
    a.hints = a.hints.shifted(in.shift);
    if (is_argument) {
      // The register may change at the edge, so a clobber in the life of
      // the argument does not bind the register of what feeds it.
      a.transfer = in.end;
      a.may_clobber = 0;
      if (v.type.kind == Constraint::FixedReg) {
        a.next_use = in.end;
        a.use_weight = getWeight(source);
        a.hints = mergeHint(a.hints, {v.type.reg, in.end, a.use_weight});
      }
    }
    if (mergeExit(slots[index], a))
      changed(source.number, index);
  }
}

// A backward analysis: successors before predecessors, whatever the order of
// the blocks. The pending block first in that order goes next, so that a loop
// settles before the blocks in front of it are looked at again. Better paths
// replace worse ones, so what a block was told before need not be looked at
// again.
void FlowInfo::solve(ArrayRef<Block *> reverse_post_order) {
  // The slots of each block whose ends changed since it was looked at, first
  // come first served.
  struct Queue {
    unsigned place;
    int first = -1, last = -1;
  };
  std::vector<Queue> pending(blocks.size());
  std::priority_queue<unsigned> worklist;
  auto push = [&](Queue &q, int index) {
    if (slots[index].next_pending != not_pending)
      return;
    slots[index].next_pending = -1;
    (q.first < 0 ? q.first : slots[q.last].next_pending) = index;
    q.last = index;
  };
  auto changed = [&](unsigned number, unsigned index) {
    Queue &q = pending[number];
    if (q.first < 0)
      worklist.push(q.place);
    push(q, index);
  };
  for (unsigned i = 0, e = reverse_post_order.size(); i != e; ++i) {
    unsigned number = reverse_post_order[i]->number;
    pending[number].place = i;
    for (unsigned index = blocks[number].slots_begin; index != blocks[number].slots_end; ++index)
      changed(number, index);
  }
  SmallVector<EdgeIn, 8> edges;
  while (!worklist.empty()) {
    const Block &b = *reverse_post_order[worklist.top()];
    worklist.pop();
    double weight = getWeight(b);
    edges.clear();
    for (const BlockEdge *edge : b.ins) {
      const BlockInfo &source = blocks[edge->source->number];
      edges.push_back(
          {edge, source.order - blocks[b.number].order, source.end, source.end + getPenalty(*edge->source, b)});
    }
    // It may grow by values tied to those in it, and by a loop of one block.
    Queue &q = pending[b.number];
    while (q.first >= 0) {
      Slot &s = slots[q.first];
      q.first = std::exchange(s.next_pending, not_pending);
      int source;
      Ahead ahead = front(s, weight, source);
      if (source >= 0)
        push(q, source);
      if (!s.defined)
        propagate(b, edges, s, ahead, changed);
    }
  }
}

// Write down what lies ahead in front of each event of the block.
void FlowInfo::record(const BlockInfo &info) {
  double weight = getWeight(*info.b);
  for (unsigned index = info.slots_begin; index != info.slots_end; ++index) {
    Slot &s = slots[index];
    s.records_begin = records.size();
    Ahead a = s.exit;
    for (unsigned i = s.events_begin; i != s.events_end; ++i) {
      const Event &e = events[event_lists[i]];
      switch (e.kind) {
      case Event::Clobber:
        a.may_clobber = sets.unite(a.may_clobber, e.units);
        a.affinity = sets.unite(a.affinity, e.units);
        a.local = sets.unite(a.local, e.units);
        a.hints = dropHints(a.hints, e.units);
        break;
      case Event::Use:
        if (e.fixed)
          a.hints = mergeHint(a.hints, {e.fixed, e.position, weight});
        // A tied result passes its preferences on.
        if (e.tied >= 0)
          a.hints = mergeHints(a.hints, slots[e.tied].at_definition);
        a.next_use = e.position;
        a.use_weight = weight;
        a.local = 0;
        break;
      case Event::Define:
        break;
      }
      // Repeated operands at one position give one answer.
      if (records.size() != s.records_begin && records.back().position == e.position)
        records.back().a = a;
      else
        records.push_back({e.position, a});
    }
    s.records_end = records.size();
    std::reverse(records.begin() + s.records_begin, records.end());
  }
}

FlowInfo::FlowInfo(const MIFunction &f, const Liveness &live, const CFGInfo &cfg,
                   function_ref<unsigned(const Value &)> copy_class)
    : loops(cfg.loops), frequencies(cfg.frequencies), domains(f.getNumValueIds()),
      positions(f.getNumOperationIds(), -1), blocks(f.getNumBlockNumbers()) {
  // A fixed result fixes its definition, not every later representative:
  // include the registers a copy may use, so that it sees their clobbers too.
  auto add_domain = [&](const Value *v) {
    if (v->type.kind == Constraint::RegClass) {
      domains[v] = getClassUnits(v->type.reg_class);
    } else if (v->type.kind == Constraint::FixedReg) {
      unsigned reg_class = copy_class(*v);
      domains[v] = reg_class != no_class ? getClassUnits(reg_class) : getUnits(v->type.reg);
    }
  };
  for (Block *b : f.blocks) {
    for (Value *argument : b->arguments)
      add_domain(argument);
    for (Operation *op : b->operations)
      for (Value *r : op->results)
        add_domain(r);
  }
  // The caller's values of one class differ only in the register that the exit
  // wants them in, unless the function uses one of these registers itself: the
  // first one has slots for all of them.
  RegUnits fixed;
  for (const Block *b : f.blocks)
    for (const Operation *op : b->operations) {
      if (op->hasTrait(Trait::Clobbers))
        fixed |= getClobberMask(*op);
      for (const Value *r : op->results)
        if (r->type.kind == Constraint::FixedReg)
          fixed |= getUnits(r->type.reg);
      for (const Operand *o : op->operands)
        if (o->c.kind == Constraint::FixedReg)
          fixed |= getUnits(o->c.reg);
    }
  const Block &exit = f.getExit();
  auto is_callers = [&](const Value &v) {
    return v.type.kind == Constraint::FixedReg && !getUnits(v.type.reg).intersects(fixed) &&
           v.getNumUses() == exit.ins.size() && all_of(v.uses(), [&](Operand &use) {
             const BlockEdge *edge = use.getEdge();
             if (!edge || edge->dest != &exit)
               return false;
             const Constraint &wanted = exit.arguments[use.number]->type;
             return wanted.kind == Constraint::FixedReg && wanted.reg == v.type.reg;
           });
  };
  SmallVector<const Value *, 2> leaders;
  SmallVector<std::pair<const Value *, const Value *>, 16> followers;
  for (const Value *v : f.getEntry().arguments) {
    if (!is_callers(*v))
      continue;
    auto it = find_if(leaders, [&](const Value *l) { return domains[l] == domains[v]; });
    if (it == leaders.end()) {
      leaders.push_back(v);
    } else {
      followers.push_back({v, *it});
      domains[v] = RegUnits();
    }
  }
  // Most values that live into a block live out of it or of one in front.
  size_t num_slots = f.getNumValueIds();
  for (Block *b : f.blocks)
    num_slots += live.getLiveIn(*b).size() + live.getLiveOut(*b).size();
  slots.reserve(num_slots);
  Collector events(*this, f.getNumValueIds());
  for (unsigned order = 0; Block *b : f.blocks) {
    blocks[b->number].order = order++;
    events.run(*b, live);
  }

  refs_of.resize(f.getNumValueIds());
  for (const Slot &s : slots)
    ++refs_of[s.v->id].size;
  for (unsigned next = 0; Slice &refs : refs_of) {
    refs.begin = next;
    next += std::exchange(refs.size, 0);
  }
  slot_refs.resize(slots.size());
  for (Block *b : f.blocks) {
    const BlockInfo &info = blocks[b->number];
    for (unsigned i = info.slots_begin; i != info.slots_end; ++i) {
      Slice &refs = refs_of[slots[i].v->id];
      slots[i].ref = refs.begin + refs.size++;
      slot_refs[slots[i].ref] = {b->number, i};
    }
  }
  for (auto [v, leader] : followers)
    refs_of[v->id] = refs_of[leader->id];

  solve(cfg.reverse_post_order);
  records.reserve(this->events.size());
  for (Block *b : f.blocks)
    record(blocks[b->number]);
}

//===----------------------------------------------------------------------===//
// Queries
//===----------------------------------------------------------------------===//

FlowSummary FlowInfo::summarize(const Ahead &a, int64_t position) const {
  auto distance = [&](int64_t at) { return at >= FlowSummary::never ? FlowSummary::never : at - position; };
  return {distance(a.next_use), distance(a.transfer),      a.use_weight, sets[a.may_clobber], sets[a.affinity],
          sets[a.local],        a.hints.shifted(-position)};
}

FlowSummary FlowInfo::lookahead(const Block &b, int64_t position, const Value &v) const {
  int index = findSlot(b, v);
  if (index < 0)
    return summarize(Ahead(), position);
  const Slot &s = slots[index];
  ArrayRef<Record> list(records.data() + s.records_begin, s.records_end - s.records_begin);
  const Record *at = partition_point(list, [&](const Record &r) { return r.position < position; });
  FlowSummary result = summarize(at != list.end() ? at->a : s.exit, position);
  if (s.v != &v)
    result.hints = result.hints.forRegister(v.type.reg);
  return result;
}
