//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Ordering a block by measured register demand.
//
// The input is scheduled, unallocated MIR whose unspillable lifetimes are
// repaired. For each block a dependency graph is built and schedules are
// explored from the bottom with a beam search. The input order stays unless a
// complete legal candidate improves the objective without raising the peak of
// a register bank above the input's and its capacity. The objective predicts
// instructions first: spills, copies on loop edges, separated pairs that the
// target wants adjacent and copies for tied operands; then peaks and the area
// of live values.
//
// No instruction, edge or block membership changes.
//
//===----------------------------------------------------------------------===//

#include "Machine/IdMap.h"
#include "Machine/Passes.h"
#include "Machine/RegAllocParts.h"
#include <array>
#include <numeric>

namespace lamvil::mir {
namespace {
// The limits of the search.
constexpr unsigned beam_width = 4;
// A longer block gets the greedy run alone.
constexpr unsigned beam_max_operations = 48;
// The beam for a block that still exceeds capacity.
constexpr unsigned retry_beam_width = 16;
// A longer block keeps its order.
constexpr unsigned max_operations = 512;
constexpr unsigned ready_limit = 32;
// Evaluations of each search of a block.
constexpr unsigned max_evaluations = 20000;
constexpr unsigned max_banks = 4;
} // namespace

static bool emitsInstruction(const Operation &op) { return !op.hasTrait(Trait::NoCode | Trait::Unscheduled); }

// The most pairs of a read and a write that may share a register. Each register in `clobbers` is a write as well.
static unsigned matchCount(ArrayRef<uint64_t> reads, ArrayRef<uint64_t> writes, uint64_t clobbers) {
  if (reads.empty() || (writes.empty() && !clobbers))
    return 0;
  // The read that each write is paired with.
  SmallVector<int, 8> owners(writes.size(), -1);
  unsigned clobber_owners[64];
  uint64_t free_clobbers = clobbers, seen_clobbers;
  SmallVector<bool, 8> seen;
  auto augment = [&](auto &&self, unsigned read) -> bool {
    if (const uint64_t fitting = reads[read] & free_clobbers) {
      clobber_owners[std::countr_zero(fitting)] = read;
      free_clobbers &= ~(fitting & -fitting);
      return true;
    }
    for (unsigned write = 0, e = writes.size(); write != e; ++write) {
      if (seen[write] || !(reads[read] & writes[write]))
        continue;
      seen[write] = true;
      if (owners[write] < 0 || self(self, owners[write])) {
        owners[write] = read;
        return true;
      }
    }
    while (const uint64_t taken = reads[read] & clobbers & ~seen_clobbers) {
      const unsigned i = std::countr_zero(taken);
      seen_clobbers |= uint64_t(1) << i;
      if (self(self, clobber_owners[i])) {
        clobber_owners[i] = read;
        return true;
      }
    }
    return false;
  };
  unsigned count = 0;
  for (unsigned read = 0, e = reads.size(); read != e; ++read) {
    seen.assign(writes.size(), false);
    seen_clobbers = 0;
    count += augment(augment, read);
  }
  return count;
}

// The registers of Bank that op needs at once besides those of the values
// that live across it: the footprint of its reads, writes and clobbers, in
// which a read that dies may share the register of a write. Crosses says
// which of its operands live across it.
static unsigned footprint(const PressureBank &bank, const Operation &op, function_ref<bool(const Value *)> crosses) {
  // The domain of each result that takes a register of the bank.
  SmallVector<uint64_t, 4> writes(op.results.size(), 0);
  for (unsigned i = 0, e = op.results.size(); i != e; ++i)
    if (!isArbitrary(op.results[i]))
      writes[i] = bank.domain(op.results[i]->type);
  uint64_t clobbers = (bank.registers & getClobberMask(op)).bits;
  uint64_t destroyed = clobbers;
  for (uint64_t domain : writes)
    if (std::has_single_bit(domain))
      destroyed |= domain;

  struct Read {
    const Value *v;
    uint64_t domain;
    int tied_to;
  };
  SmallVector<Read, 8> reads;
  for (Operand *o : op.operands) {
    const Value *v = o->get();
    if (isArbitrary(v))
      continue;
    uint64_t domain = bank.domain(o->c);
    if (!domain)
      continue;
    int tied = o->c.kind == Constraint::RegClass ? o->c.tied_to : -1;
    if (tied >= 0) {
      domain &= writes[tied];
      assert(domain && "incompatible tied register constraints");
    }
    // A crossing value pays for its read already, unless the read must use a
    // register that the instruction destroys: then the value is kept
    // elsewhere and a transient copy counts as well.
    if (tied < 0 && (domain & ~destroyed) && crosses(v))
      continue;
    Read *same = find_if(reads, [&](const Read &r) {
      return r.v == v && (r.domain & domain) && (r.tied_to < 0 || tied < 0 || r.tied_to == tied);
    });
    if (same == reads.end()) {
      reads.push_back({v, domain, tied});
      continue;
    }
    same->domain &= domain;
    if (tied >= 0)
      same->tied_to = tied;
  }
  // Most operations write one register, which any read can share that may be in it.
  if (!clobbers && writes.size() <= 1) {
    const uint64_t write = writes.empty() ? 0 : writes[0];
    return reads.size() + (write && none_of(reads, [&](const Read &r) { return r.domain & write; }));
  }
  // A tie forces a particular reuse, which the matching below cannot take.
  // The write still occupies a register.
  SmallVector<uint64_t, 4> tied_writes, result_writes;
  SmallVector<uint64_t, 8> untied_reads;
  for (const Read &r : reads) {
    if (r.tied_to < 0) {
      untied_reads.push_back(r.domain);
      continue;
    }
    tied_writes.push_back(writes[r.tied_to] & r.domain);
    writes[r.tied_to] = 0;
  }
  result_writes = tied_writes;
  SmallVector<uint64_t, 4> reuse_writes;
  for (uint64_t domain : writes)
    if (domain) {
      result_writes.push_back(domain);
      reuse_writes.push_back(domain);
    }
  // Clobbers and results are one footprint of writes: fixed return registers
  // are commonly both, and a flexible result may take a clobbered register.
  const unsigned num_clobbers = std::popcount(clobbers);
  unsigned write_count = result_writes.size() + num_clobbers - matchCount(result_writes, {}, clobbers);
  // For the reuse of an input by an output, only the clobbers count that no
  // fixed result stands for.
  uint64_t fixed_results = 0;
  for (uint64_t domain : result_writes)
    if (std::has_single_bit(domain))
      fixed_results |= domain;
  const uint64_t other_clobbers = clobbers & ~fixed_results;
  const unsigned fixed_clobbers = num_clobbers - std::popcount(other_clobbers);
  int footprint = tied_writes.size() + untied_reads.size() + reuse_writes.size() + std::popcount(other_clobbers) -
                  matchCount(untied_reads, reuse_writes, other_clobbers);
  // Each flexible result that overlaps a clobber takes one write slot less.
  int flexible_overlap = result_writes.size() + num_clobbers - fixed_clobbers - write_count;
  return std::max({int(reads.size()), int(write_count), footprint - flexible_overlap});
}

RegisterPressure computeRegisterPressure(const MIFunction &f, const Liveness &live, const LoopTree &loops,
                                         ArrayRef<PressureBank> banks) {
  assert(f.hasProperty(FunctionProperty::Scheduled) && !f.hasProperty(FunctionProperty::RegistersAssigned));
  RegisterPressure result;
  result.banks = banks;
  result.blocks.resize(f.getNumBlockNumbers());
  unsigned num_banks = banks.size();
  // The values live behind the current operation, and how many of each bank.
  IdSet after(f.getNumValueIds());
  SmallVector<unsigned, max_banks> count;
  auto add = [&](const Value &v, int n) {
    for (unsigned bank = 0; bank != num_banks; ++bank)
      if (banks[bank].domain(v.type))
        count[bank] += n;
  };
  for (const Block *b : f.blocks) {
    if (!loops.getLoopFor(*b)->depth)
      continue;
    after.clear();
    count.assign(num_banks, 0);
    for (const Value *v : live.getLiveOut(*b)) {
      after.insert(v);
      add(*v, 1);
    }
    SmallVector<unsigned, 2> &peaks = result.blocks[b->number];
    peaks.assign(count.begin(), count.end());
    for (const Operation *current : reverse(b->operations)) {
      const Operation &op = *current;
      for (const Value *r : op.results)
        if (after.erase(r))
          add(*r, -1);
      if (!op.hasTrait(Trait::Unscheduled))
        for (unsigned bank = 0; bank != num_banks; ++bank) {
          unsigned needed = count[bank] + footprint(banks[bank], op, [&](const Value *v) { return after.contains(v); });
          peaks[bank] = std::max(peaks[bank], needed);
        }
      for (Operand *o : op.operands)
        if (o->get() && !isArbitrary(o->get()) && after.insert(o->get()))
          add(*o->get(), 1);
    }
  }
  return result;
}

//===----------------------------------------------------------------------===//
// The state of a search
//===----------------------------------------------------------------------===//

// The lists are a few numbers long.
static bool containsNumber(ArrayRef<unsigned> list, unsigned n) {
  for (unsigned other : list)
    if (other == n)
      return true;
  return false;
}

namespace {
using Key = std::array<uint64_t, 8>;

// What a schedule of a suffix of the block costs.
struct Score {
  // Per bank, the most registers needed at once, and the values live in front
  // of what is placed.
  unsigned peaks[max_banks] = {};
  unsigned live[max_banks] = {};
  uint64_t excess_area = 0;
  uint64_t live_area = 0;
  uint64_t unspillable_area = 0;
  unsigned live_unspillable = 0;
  // Two for each tied input that outlives its instruction, one if the result
  // can be separate: the value changes its register then.
  unsigned copies = 0;
  // Requested pairs with an instruction between them.
  unsigned adjacency_misses = 0;
  int pending_first = -1;
  unsigned carried_copies = 0;
};

struct State {
  Score s;
  // The values live in front of what is placed; and per carried value those
  // that may take the register of its old value before it is defined, while
  // the last read of the old value is still to come above, empty once decided.
  SmallVector<Word, 8> sets;
};

// A complete order of the block, by place in it.
struct Schedule {
  Score s;
  Vec<unsigned> order;
};

// A value of the block that an edge passes back as the next value of an
// argument the block reads, the old value.
struct CarriedUpdate {
  unsigned definition;
  unsigned fresh, old;
};

// The places and value numbers of the block looked at, for all problems of a
// function: only one of them is in use at a time.
struct Numbering {
  static constexpr int unseen = -2, none = -1;
  IdMap<int> positions;
  IdMap<int> values;
  explicit Numbering(const MIFunction &f)
      : positions(f.getNumOperationIds(), none), values(f.getNumValueIds(), unseen) {}
};

struct PressureContext {
  const MIFunction &f;
  // Of the block looked at.
  Temp &temp;
  ArrayRef<PressureBank> banks;
  RegUnits unspillable_units;
  Numbering numbers;
  const Liveness &live;

  PressureContext(MIFunction &f, const Liveness &live, ArrayRef<PressureBank> banks, ArrayRef<PhysReg> unspillable)
      : f(f), temp(f.alloc.temp), banks(banks), numbers(f), live(live) {
    assert(banks.size() <= max_banks);
    for (PhysReg reg : unspillable)
      unspillable_units |= getUnits(reg);
  }
  bool isUnspillable(const Value &v) const {
    return v.type.kind == Constraint::FixedReg && getUnits(v.type.reg).intersects(unspillable_units);
  }
};

// The operations of a block by number, and what an order of them costs.
class BlockProblem {
  // What an operation does, by the numbers of values and operations.
  struct OperationInfo {
    SmallVector<unsigned, 4> uses;
    SmallVector<unsigned, 2> definitions;
    // Each tied input and the inputs it can be commuted with.
    SmallVector<std::pair<unsigned, SmallVector<unsigned, 1>>, 1> ties;
    // Whether a tied input that lives on is copied by an instruction.
    bool copies_tied = true;
    // The unspillable units it overwrites.
    RegUnits clobbers;
    bool clobbers_unspillable = false;
    bool uses_unspillable = false;
    // The banks it reads, writes or clobbers a register of, one bit each.
    unsigned banks = 0;
    // Whether it takes an instruction, and whether it is one for the pairs.
    bool weight = false;
    // The first operation of the requested pair it ends, or -1.
    int adjacent_first = -1;
    // The carried values it defines or reads the old one of.
    bool touches_carried = false;
    // Where its footprints start in footprints, one per bank for each subset
    // of its uses; -1 if it has too many of them.
    int footprints = -1;
  };

  PressureContext &ctx;
  const Block &b;
  ArrayRef<PressureBank> banks;
  std::vector<OperationInfo> infos;
  // Which banks each value takes a register of, one bit each, and what
  // unspillable units.
  Vec<uint8_t> value_banks;
  Vec<unsigned> unspillable_values;
  unsigned value_words = 0;
  // Whether an operation clobbers registers of a bank.
  bool has_clobbers = false;
  // The footprint of an operation depends on which of its operands cross it,
  // not on the other live values. -1 until asked for.
  static constexpr unsigned max_cached_uses = 6;
  Vec<int16_t> footprints;

public:
  Vec<Operation *> operations;
  // The values that take a register of a bank or an unspillable one.
  Vec<Value *> values;
  Vec<CarriedUpdate> carried;
  // The pairs that the policy wants adjacent.
  SmallVector<std::pair<unsigned, unsigned>, 4> pairs;
  State initial;

  BlockProblem(PressureContext &ctx, const Block &b, ShouldScheduleAdjacent policy, CanCommute commute,
               HasSeparateResult is_separate);
  unsigned size() const { return operations.size(); }

  // The number of the operation of the block that defines v, or -1.
  int definition(const Value *v) const {
    const Operation *def = v ? v->getDefiningOperation() : nullptr;
    return def && def->parent == &b ? ctx.numbers.positions.lookup(def) : Numbering::none;
  }
  bool hasClobbers() const { return has_clobbers; }

  unsigned excess(const Score &s) const {
    unsigned result = 0;
    for (unsigned i = 0, e = banks.size(); i != e; ++i)
      if (s.peaks[i] > banks[i].getCapacity())
        result += s.peaks[i] - banks[i].getCapacity();
    return result;
  }
  uint64_t peakSum(const Score &s) const {
    uint64_t result = 0;
    for (unsigned i = 0, e = banks.size(); i != e; ++i)
      result += s.peaks[i];
    return result;
  }
  // The part of the final key that predicts instructions. A copy on a loop
  // edge executes every iteration, where a separated pair only loses a fused
  // decode.
  Key costKey(const Score &s) const {
    return {excess(s), s.carried_copies, s.adjacency_misses, s.excess_area, s.copies, 0};
  }
  // Ranks partial schedules: peaks below capacity still predict the excess
  // that the rest of the block may add.
  Key key(const Score &s) const {
    return {excess(s),  s.carried_copies, s.adjacency_misses, s.excess_area,
            peakSum(s), s.live_area,      s.unspillable_area, s.copies};
  }
  // Ranks complete schedules: a copy is an instruction, a lower peak within
  // capacity is not.
  Key finalKey(const Score &s) const {
    Key result = costKey(s);
    result[5] = peakSum(s);
    result[6] = s.live_area;
    result[7] = s.unspillable_area;
    return result;
  }

  // Score what placing operation index in front of s gives; false if that
  // puts a write of an unspillable register into the life of one of its
  // values.
  bool score(const State &s, unsigned index, Score &fresh);
  // Change the sets of s, whose score is that of s with index in front, to
  // match.
  void place(State &s, unsigned index);
  // The score of an order of the block; nothing if it is not legal.
  std::optional<Score> evaluate(ArrayRef<Operation *> order);

private:
  Word *live(State &s) const { return s.sets.data(); }
  Word *watch(State &s, unsigned i) const { return s.sets.data() + (1 + i) * value_words; }
  const Word *live(const State &s) const { return s.sets.data(); }
  const Word *watch(const State &s, unsigned i) const { return s.sets.data() + (1 + i) * value_words; }
  int valueIndex(const Value &v);
  int getFootprint(unsigned index, unsigned bank, uint64_t crossing);
};
} // namespace

int BlockProblem::valueIndex(const Value &v) {
  int &index = ctx.numbers.values[&v];
  if (index != Numbering::unseen)
    return index;
  index = Numbering::none;
  unsigned in_banks = 0;
  for (unsigned bank = 0, e = banks.size(); bank != e; ++bank)
    if (banks[bank].domain(v.type))
      in_banks |= 1u << bank;
  bool unspillable = ctx.isUnspillable(v);
  if (isArbitrary(&v) || !(in_banks || unspillable))
    return index;
  index = values.size();
  values.push(ctx.temp, const_cast<Value *>(&v));
  value_banks.push(ctx.temp, in_banks);
  if (unspillable)
    unspillable_values.push(ctx.temp, index);
  return index;
}

// The pairs of a producer and a reader of its result in the block that policy
// wants adjacent, each operation in at most one.
static SmallVector<std::pair<Operation *, Operation *>, 4> requestedPairs(ArrayRef<Operation *> operations,
                                                                          ShouldScheduleAdjacent policy) {
  SmallVector<std::pair<Operation *, Operation *>, 4> result;
  DenseSet<const Operation *> used;
  for (Operation *second : reverse(operations)) {
    if (!emitsInstruction(*second) || used.count(second))
      continue;
    for (Operand *o : second->operands) {
      Operation *first = o->get() ? o->get()->getDefiningOperation() : nullptr;
      if (first && first->parent == second->parent && emitsInstruction(*first) && policy(*first, *second) &&
          !used.count(first)) {
        result.push_back({first, second});
        used.insert(first);
        used.insert(second);
        break;
      }
    }
  }
  return result;
}

// Whether no instruction is between first and the one at end.
static bool areAdjacent(ArrayRef<Operation *> operations, const Operation *first, unsigned end) {
  while (end--) {
    if (operations[end] == first)
      return true;
    if (emitsInstruction(*operations[end]))
      return false;
  }
  return false;
}

BlockProblem::BlockProblem(PressureContext &ctx, const Block &b, ShouldScheduleAdjacent policy, CanCommute commute,
                           HasSeparateResult is_separate)
    : ctx(ctx), b(b), banks(ctx.banks) {
  for (Operation *op : b.operations)
    if (!op->hasTrait(Trait::Unscheduled))
      operations.push(ctx.temp, op);
  unsigned size = operations.size();
  infos.resize(size);
  SmallVector<std::pair<unsigned, unsigned>, 2> commutations;
  for (unsigned i = 0; i != size; ++i) {
    Operation &op = *operations[i];
    ctx.numbers.positions[&op] = i;
    OperationInfo &info = infos[i];
    for (Operand *o : op.operands)
      if (int index = valueIndex(*o->get()); index >= 0 && !containsNumber(info.uses, index)) {
        info.uses.push_back(index);
        info.banks |= value_banks[index];
      }
    for (Value *r : op.results)
      if (int index = valueIndex(*r); index >= 0) {
        info.definitions.push_back(index);
        info.banks |= value_banks[index];
      }
    info.clobbers = getClobberedUnits(op) & ctx.unspillable_units;
    info.clobbers_unspillable = info.clobbers.any();
    commutations.clear();
    if (commute &&
        any_of(op.operands, [](const Operand *o) { return o->c.kind == Constraint::RegClass && o->c.tied_to >= 0; }))
      commute(op, commutations);
    info.copies_tied = !is_separate || !is_separate(op);
    for (Operand *o : op.operands) {
      if (o->c.kind != Constraint::RegClass || o->c.tied_to < 0)
        continue;
      int tied = valueIndex(*o->get());
      if (tied < 0)
        continue;
      info.ties.emplace_back();
      info.ties.back().first = tied;
      for (auto [index0, index1] : commutations) {
        if (index0 != o->number && index1 != o->number)
          continue;
        int partner = valueIndex(*op.operands[index0 == o->number ? index1 : index0]->get());
        if (partner >= 0 && partner != tied)
          info.ties.back().second.push_back(partner);
      }
    }
    if (op.hasTrait(Trait::Clobbers)) {
      RegUnits clobbers = getClobberMask(op);
      for (unsigned bank = 0, e = banks.size(); bank != e; ++bank)
        if (banks[bank].registers.intersects(clobbers)) {
          info.banks |= 1u << bank;
          has_clobbers = true;
        }
    }
    info.weight = !op.hasTrait(Trait::NoCode);
    if (info.uses.size() <= max_cached_uses) {
      info.footprints = footprints.size();
      const unsigned n = banks.size() << info.uses.size();
      footprints.extend(ctx.temp, n);
      std::fill_n(footprints.begin() + info.footprints, n, -1);
    }
  }
  // A value that only passes through costs the allocator nothing here when it
  // gives up its register: its next read is beyond the block, so it is the
  // first to go. Only unspillable ones stay in the model.
  SmallVector<unsigned, 8> live_indices;
  for (Value *v : ctx.live.getLiveOut(b))
    if (ctx.numbers.values.lookup(v) != Numbering::unseen || ctx.isUnspillable(*v))
      if (int index = valueIndex(*v); index >= 0)
        live_indices.push_back(index);

  value_words = numWords(values.size());
  for (OperationInfo &info : infos)
    info.uses_unspillable = any_of(info.uses, [&](unsigned v) { return containsNumber(unspillable_values, v); });

  // The values that edges pass as the next value of an argument the block
  // reads and does not pass on. As for the loop-carried order of the normal
  // scheduler, the edges of a successor that only this block reaches count
  // too; so do the edges into the block, for a loop header that computes a
  // next value the rest of the loop carries to its back edge.
  SmallVector<BlockEdge *, 8> edges(b.outs.begin(), b.outs.end());
  for (BlockEdge *edge : b.outs)
    if (edge->dest->ins.size() == 1 && edge->dest != &b)
      append_range(edges, edge->dest->outs);
  for (BlockEdge *edge : b.ins)
    if (edge->source != &b && (edge->source->ins.size() != 1 || edge->source->ins[0]->source != &b))
      edges.push_back(edge);
  for (BlockEdge *edge : edges)
    for (Operand *o : edge->operands) {
      int defined_by = definition(o->get());
      if (defined_by < 0)
        continue;
      int fresh = ctx.numbers.values.lookup(o->get());
      int old = ctx.numbers.values.lookup(edge->dest->arguments[o->number]);
      if (fresh < 0 || old < 0 || is_contained(live_indices, unsigned(old)))
        continue;
      carried.push(ctx.temp, {unsigned(defined_by), unsigned(fresh), unsigned(old)});
      infos[defined_by].touches_carried = true;
    }
  // The numbers of the values are not asked for again.
  for (Value *v : values)
    ctx.numbers.values[v] = Numbering::unseen;
  for (Operation *op : operations) {
    for (Operand *o : op->operands)
      ctx.numbers.values[o->get()] = Numbering::unseen;
    for (Value *r : op->results)
      ctx.numbers.values[r] = Numbering::unseen;
  }

  initial.sets.assign((1 + carried.size()) * value_words, 0);
  for (unsigned v : live_indices)
    setBit(live(initial), v);
  for (unsigned bank = 0, e = banks.size(); bank != e; ++bank) {
    unsigned count = count_if(live_indices, [&](unsigned v) { return value_banks[v] >> bank & 1; });
    initial.s.live[bank] = initial.s.peaks[bank] = count;
  }
  initial.s.live_unspillable =
      count_if(live_indices, [&](unsigned v) { return containsNumber(unspillable_values, v); });

  if (policy)
    for (auto [first, second] : requestedPairs(operations, policy)) {
      pairs.push_back({unsigned(ctx.numbers.positions.lookup(first)), unsigned(ctx.numbers.positions.lookup(second))});
      infos[pairs.back().second].adjacent_first = pairs.back().first;
    }
}

// The registers of Bank that operation index needs besides those of the
// values that live across it, where crossing says which of its uses do.
int BlockProblem::getFootprint(unsigned index, unsigned bank, uint64_t crossing) {
  const OperationInfo &info = infos[index];
  if (!(info.banks >> bank & 1))
    return 0;
  int16_t *cached = nullptr;
  if (info.footprints >= 0) {
    cached = &footprints[info.footprints + crossing * banks.size() + bank];
    if (*cached >= 0)
      return *cached;
  }
  int result = footprint(banks[bank], *operations[index], [&](const Value *v) {
    for (unsigned i = 0, e = info.uses.size(); i != e; ++i)
      if (values[info.uses[i]] == v)
        return bool(crossing >> i & 1);
    return false;
  });
  if (cached)
    *cached = result;
  return result;
}

bool BlockProblem::score(const State &old, unsigned index, Score &fresh) {
  const OperationInfo &info = infos[index];
  const Score &s = old.s;
  const Word *live_set = live(old);
  unsigned num_banks = banks.size();
  auto is_defined = [&](unsigned v) { return containsNumber(info.definitions, v); };
  auto is_through = [&](unsigned v) { return testBit(live_set, v) && !is_defined(v); };

  // Nothing may overwrite an unspillable value that the suffix needs, and two
  // values of one register cannot be live_set at once.
  fresh = s;
  if (s.live_unspillable || info.uses_unspillable) {
    RegUnits live_units;
    unsigned count = 0;
    for (unsigned v : unspillable_values) {
      bool through = is_through(v);
      if (!through && !(info.uses_unspillable && containsNumber(info.uses, v)))
        continue;
      ++count;
      if (count == 1 && !info.clobbers_unspillable && !info.uses_unspillable) {
        // Only values that were live_set already: they agree with each other.
        count = 0;
        for (unsigned other : unspillable_values)
          count += is_through(other);
        break;
      }
      RegUnits units = getUnits(values[v]->type.reg) & ctx.unspillable_units;
      if ((through && units.intersects(info.clobbers)) || live_units.intersects(units))
        return false;
      live_units |= units;
    }
    fresh.live_unspillable = count;
  }

  // The operands that live_set on behind the operation, and the live_set values in
  // front of it and across it.
  uint64_t crossing = 0;
  unsigned through[max_banks];
  std::copy_n(s.live, num_banks, through);
  for (unsigned v : info.definitions)
    if (testBit(live_set, v))
      for (unsigned bank = 0; bank != num_banks; ++bank)
        through[bank] -= value_banks[v] >> bank & 1;
  std::copy_n(through, num_banks, fresh.live);
  for (unsigned i = 0, e = info.uses.size(); i != e; ++i) {
    unsigned v = info.uses[i];
    if (is_through(v)) {
      crossing |= i < 64 ? uint64_t(1) << i : 0;
      continue;
    }
    for (unsigned bank = 0; bank != num_banks; ++bank)
      fresh.live[bank] += value_banks[v] >> bank & 1;
  }
  for (unsigned bank = 0; bank != num_banks; ++bank) {
    unsigned pressure = through[bank] + getFootprint(index, bank, crossing);
    unsigned capacity = banks[bank].getCapacity();
    fresh.peaks[bank] = std::max(s.peaks[bank], pressure);
    if (info.weight) {
      fresh.excess_area += pressure > capacity ? pressure - capacity : 0;
      fresh.live_area += fresh.live[bank];
    }
  }
  if (info.weight)
    fresh.unspillable_area += fresh.live_unspillable;
  // A tied input that outlives its instruction is copied first, unless the
  // allocator can commute in an input that dies here.
  for (auto &[tied, partners] : info.ties)
    if (is_through(tied) && all_of(partners, is_through))
      fresh.copies += info.copies_tied ? 2 : 1;

  // Whether a result can only have the register of old, which dies here.
  auto takes_register = [&](unsigned old) {
    return any_of(info.ties, [&](const auto &tie) { return tie.first == old && all_of(tie.second, is_through); });
  };

  // Follow each carried value upwards from its definition to the last read of
  // its old value. The edge needs a copy if the old value is still live_set where
  // the new one is defined, or if a tied result takes the register of the old
  // value and lives across that definition. Any other result leaves the
  // register free.
  for (unsigned i = 0, e = carried.size(); i != e; ++i) {
    const Word *competitors = watch(old, i);
    if (any_of(info.definitions, [&](unsigned v) { return testBit(competitors, v); }) && takes_register(carried[i].old))
      ++fresh.carried_copies;
    if (info.touches_carried && index == carried[i].definition && is_through(carried[i].old))
      ++fresh.carried_copies;
  }
  if (info.weight) {
    if (s.pending_first >= 0 && s.pending_first != int(index))
      ++fresh.adjacency_misses;
    fresh.pending_first = info.adjacent_first;
  }
  return true;
}

void BlockProblem::place(State &s, unsigned index) {
  const OperationInfo &info = infos[index];
  Word *live_set = live(s);
  // Live is what crosses the operation from here on, until its uses join.
  for (unsigned v : info.definitions)
    resetBit(live_set, v);
  for (unsigned i = 0, e = carried.size(); i != e; ++i) {
    const CarriedUpdate &c = carried[i];
    Word *competitors = watch(s, i);
    bool reads_old = containsNumber(info.uses, c.old);
    if (reads_old || any_of(info.definitions, [&](unsigned v) { return testBit(competitors, v); }))
      std::fill_n(competitors, value_words, 0);
    if (index != c.definition || reads_old || testBit(live_set, c.old))
      continue;
    forEachBit(live_set, value_words, [&](unsigned v) {
      if (value_banks[v] & value_banks[c.fresh])
        setBit(competitors, v);
    });
    for (unsigned v : info.uses)
      resetBit(competitors, v);
  }
  for (unsigned v : info.uses)
    setBit(live_set, v);
}

std::optional<Score> BlockProblem::evaluate(ArrayRef<Operation *> order) {
  State s = initial;
  for (Operation *op : reverse(order)) {
    if (op->hasTrait(Trait::Unscheduled))
      continue;
    unsigned index = ctx.numbers.positions.lookup(op);
    Score fresh;
    if (!score(s, index, fresh))
      return std::nullopt;
    s.s = fresh;
    place(s, index);
  }
  return s.s;
}

//===----------------------------------------------------------------------===//
// Orders of a block
//===----------------------------------------------------------------------===//

// A bank that fits may fill up; one beyond capacity keeps its peak.
static SmallVector<unsigned, max_banks> getLimits(ArrayRef<PressureBank> banks, const Score &baseline) {
  SmallVector<unsigned, max_banks> limits;
  for (unsigned i = 0, e = banks.size(); i != e; ++i)
    limits.push_back(std::max<unsigned>(baseline.peaks[i], banks[i].getCapacity()));
  return limits;
}

static bool exceeds(const Score &s, ArrayRef<unsigned> limits) {
  for (unsigned i = 0, e = limits.size(); i != e; ++i)
    if (s.peaks[i] > limits[i])
      return true;
  return false;
}

//===----------------------------------------------------------------------===//
// The search
//===----------------------------------------------------------------------===//

namespace {
class PressureSearch {
  // A schedule of a suffix of the block.
  struct Node {
    State s;
    // The operations still to place, and those of them that nothing still to
    // place comes behind.
    SmallVector<Word, 2> remaining, ready;
    // The last operation placed and the node it was placed in, by the index of
    // its step; -1 for none.
    int trail = -1;
  };
  // An operation placed in front of a node of the beam.
  struct Candidate {
    Key k;
    unsigned parent;
    unsigned index;
    Score s;
  };

  BlockProblem &p;
  Temp &temp;
  ArrayRef<PressureBank> banks;
  unsigned words;
  // Per operation, those that come behind it and in front of it.
  Vec<Word> successor_sets, predecessor_sets;
  Node initial;
  std::vector<Node> beam, next_beam;
  Vec<Candidate> candidates;
  struct Step {
    int before;
    unsigned index;
  };
  Vec<Step> trails;

  void order(unsigned first, unsigned second) {
    setBit(&successor_sets[first * words], second);
    setBit(&predecessor_sets[second * words], first);
  }
  void place(Node &n, const Candidate &c);
  bool dominates(const Node &a, const Node &b) const;

public:
  PressureSearch(BlockProblem &p, Temp &temp, ArrayRef<PressureBank> banks, const Score &baseline);
  std::optional<Schedule> search(const Score &baseline, unsigned width);
  void retry(Schedule &incumbent);
};
} // namespace

PressureSearch::PressureSearch(BlockProblem &p, Temp &temp, ArrayRef<PressureBank> banks, const Score &baseline)
    : p(p), temp(temp), banks(banks), words(numWords(p.size())) {
  unsigned size = p.size();
  successor_sets.assign(temp, size * words, 0);
  predecessor_sets.assign(temp, size * words, 0);
  for (unsigned i = 0; i != size; ++i) {
    for (const Operand *o : p.operations[i]->operands)
      if (int def = p.definition(o->get()); def >= 0 && def != int(i))
        order(def, i);
    // The terminator is last even where it does not depend on an operation
    // whose result is live in another block.
    if (p.operations[i]->hasTrait(Trait::Terminator))
      for (unsigned j = 0; j != size; ++j)
        if (j != i)
          order(j, i);
  }
  // Keep the requested pairs that are together while the block is within
  // capacity. An overfull block keeps a soft preference, so that the search may
  // split a pair to lower the demand for spills.
  if (!p.excess(baseline))
    for (auto [first, second] : p.pairs)
      if (areAdjacent(p.operations, p.operations[first], second))
        for (unsigned i = 0; i != size; ++i)
          if (emitsInstruction(*p.operations[i])) {
            if (i < first)
              order(i, first);
            else if (i > second)
              order(second, i);
          }
  initial.s = p.initial;
  initial.remaining.resize(words);
  initial.ready.resize(words);
  for (unsigned i = 0; i != size; ++i) {
    setBit(initial.remaining.data(), i);
    if (all_of(ArrayRef<Word>(&successor_sets[i * words], words), [](Word w) { return w == 0; }))
      setBit(initial.ready.data(), i);
  }
}

// Put the operation of c, a candidate for n, in front of n.
void PressureSearch::place(Node &n, const Candidate &c) {
  n.s.s = c.s;
  p.place(n.s, c.index);
  Word *remaining = n.remaining.data(), *ready = n.ready.data();
  resetBit(remaining, c.index);
  resetBit(ready, c.index);
  forEachBit(&predecessor_sets[c.index * words], words, [&](unsigned i) {
    if (testBit(remaining, i) && !intersects(&successor_sets[i * words], remaining, words))
      setBit(ready, i);
  });
}

// Whether A is at least as good as b in every respect. Only schedules of the
// same suffix compare: what is live above them then agrees.
bool PressureSearch::dominates(const Node &node_a, const Node &node_b) const {
  if (node_a.remaining != node_b.remaining || node_a.s.sets != node_b.s.sets)
    return false;
  const Score &a = node_a.s.s, &b = node_b.s.s;
  for (unsigned i = 0, e = banks.size(); i != e; ++i)
    if (a.peaks[i] > b.peaks[i])
      return false;
  return a.excess_area <= b.excess_area && a.copies <= b.copies && a.live_area <= b.live_area &&
         a.unspillable_area <= b.unspillable_area && a.adjacency_misses <= b.adjacency_misses &&
         a.pending_first == b.pending_first && a.carried_copies <= b.carried_copies;
}

// A beam search from the bottom of the block for a complete schedule with a
// lower final key than baseline.
std::optional<Schedule> PressureSearch::search(const Score &baseline, unsigned width) {
  trails.clear();
  beam.assign(1, initial);
  auto add_trail = [&](Node &n, unsigned index) {
    trails.push(temp, {n.trail, index});
    n.trail = trails.size() - 1;
  };
  unsigned evaluations = 0;
  // No peak goes beyond that of the baseline, but for a bank that fits and
  // stays within capacity: such a peak costs nothing.
  SmallVector<unsigned, max_banks> bound = getLimits(banks, baseline);
  for (unsigned round = 0, e = p.size(); round != e; ++round) {
    candidates.clear();
    for (unsigned parent = 0, i = beam.size(); parent != i; ++parent) {
      // The original suffix first, which wins exact ties.
      unsigned legal = 0;
      for (unsigned w = words; w-- != 0 && legal < ready_limit;)
        for (Word bits = beam[parent].ready[w]; bits && legal < ready_limit;) {
          unsigned bit = std::countr_zero(bits);
          bits &= ~(Word(1) << bit);
          if (++evaluations > max_evaluations)
            return std::nullopt;
          Candidate c;
          c.parent = parent;
          c.index = w * word_bits + bit;
          if (!p.score(beam[parent].s, c.index, c.s) || exceeds(c.s, bound))
            continue;
          c.k = p.key(c.s);
          candidates.push(temp, c);
          ++legal;
        }
    }
    if (candidates.empty())
      return std::nullopt;
    if (width == 1) {
      // The first of the lowest key.
      const Candidate *best = &candidates[0];
      for (const Candidate &c : candidates)
        if (c.k < best->k)
          best = &c;
      place(beam[0], *best);
      add_trail(beam[0], best->index);
      continue;
    }
    SmallVector<unsigned, 64> order(candidates.size());
    std::iota(order.begin(), order.end(), 0);
    sort(order, [&](unsigned a, unsigned b) { return std::tie(candidates[a].k, a) < std::tie(candidates[b].k, b); });
    if (next_beam.size() < width)
      next_beam.resize(width);
    unsigned taken = 0;
    for (unsigned i : order) {
      const Candidate &c = candidates[i];
      Node &fresh = next_beam[taken];
      fresh = beam[c.parent];
      place(fresh, c);
      if (any_of(ArrayRef<Node>(next_beam).take_front(taken),
                 [&](const Node &other) { return dominates(other, fresh); }))
        continue;
      add_trail(fresh, c.index);
      if (++taken == width)
        break;
    }
    beam.resize(taken);
    for (unsigned i = 0; i != taken; ++i)
      std::swap(beam[i], next_beam[i]);
  }
  // The beam is in the order of its keys.
  const Node &best = beam.front();
  if (!(p.finalKey(best.s.s) < p.finalKey(baseline)))
    return std::nullopt;
  Schedule result;
  result.s = best.s.s;
  result.order.reserve(temp, p.size());
  for (int i = best.trail; i >= 0; i = trails[i].before)
    result.order.push(temp, trails[i].index);
  assert(result.order.size() == p.size());
  return result;
}

// Search a block that still exceeds capacity again with a wider beam. A block
// with clobbers, whose excess may be forced, keeps its result, as does one
// whose excess is that of its exit already, which no order lowers.
void PressureSearch::retry(Schedule &incumbent) {
  const Score &old = incumbent.s;
  if (p.excess(old) <= p.excess(p.initial.s) || p.hasClobbers())
    return;
  std::optional<Schedule> fresh = search(old, retry_beam_width);
  if (fresh && p.excess(fresh->s) < p.excess(old) && fresh->s.carried_copies <= old.carried_copies &&
      fresh->s.adjacency_misses <= old.adjacency_misses && fresh->s.copies <= old.copies)
    incumbent = std::move(*fresh);
}

void schedulePressure(MIFunction &f, const Liveness &live, ArrayRef<PressureBank> banks, ArrayRef<PhysReg> unspillable,
                      ShouldScheduleAdjacent policy, CanCommute commute, HasSeparateResult is_separate) {
  assert(f.hasProperty(FunctionProperty::Scheduled) && !f.hasProperty(FunctionProperty::RegistersAssigned));
  PressureContext ctx(f, live, banks, unspillable);
  for (Block *b : f.blocks) {
    unsigned size = count_if(b->operations, [](const Operation *op) { return !op->hasTrait(Trait::Unscheduled); });
    if (size < 2 || size > max_operations)
      continue;
    ctx.temp.reset();
    BlockProblem problem(ctx, *b, policy, commute, is_separate);
    std::optional<Score> baseline = problem.evaluate(problem.operations);
    if (!baseline)
      unreachable("pressure scheduling requires repaired unspillable lifetimes");
    // A lower peak within capacity is no instruction less.
    if (problem.costKey(*baseline) == Key())
      continue;
    PressureSearch search(problem, ctx.temp, banks, *baseline);
    // The greedy run, then a beam for a short block.
    Schedule best;
    best.s = *baseline;
    if (std::optional<Schedule> fresh = search.search(*baseline, 1))
      best = std::move(*fresh);
    if (size <= beam_max_operations)
      if (std::optional<Schedule> fresh = search.search(*baseline, beam_width);
          fresh && problem.finalKey(fresh->s) < problem.finalKey(best.s))
        best = std::move(*fresh);
    if (best.order.empty()) {
      best.order.extend(ctx.temp, size);
      std::iota(best.order.begin(), best.order.end(), 0);
    }
    search.retry(best);
    if (!is_sorted(best.order)) {
      Vec<Operation *> order;
      for (Operation *op : b->operations)
        if (op->hasTrait(Trait::Unscheduled))
          order.push(ctx.temp, op);
      for (unsigned index : best.order)
        order.push(ctx.temp, problem.operations[index]);
      assert(order.size() == b->operations.size());
      std::copy(order.begin(), order.end(), b->operations.begin());
    }
  }
}
} // namespace lamvil::mir
