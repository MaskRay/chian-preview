//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The check that register allocation kept the value flow of a function.
//
// before allocation it records the value behind every register operand and,
// per edge, the value fed into each register argument of its target. After
// allocation a forward data flow maps each location, a value of the allocated
// function or a spill slot, to the original values it is known to hold:
//
// * An original operation defines its results as themselves. One without
//   register operands or ordering is invariant: it holds the results of every
//   original operation that computes the same, which edge moves may merge. So
//   does one without ordering that reads registers, until one of those is
//   defined again.
// * A copy or exchange passes on what its operands hold, a spill store passes
//   it into the slot and a reload out of it. A transfer of only the low bits
//   leaves a wider value truncated, which only a read of no more bits finds.
// * Anything else that was added is a rematerialization of the invariant
//   operations with its opcode and properties, or holds nothing known.
// * An operation that took over the results of an original one, such as a
//   memory form, reads the operands of that one where the target says.
//
// The semantics of rewritten instructions and memory other than spill slots
// are not checked.
//
//===----------------------------------------------------------------------===//

#include "Machine/MIRText.h"
#include "Machine/RegAlloc.h"
#include "Support/TreeMap.h"
#include <deque>
#include <set>

using namespace lamvil;
using namespace lamvil::mir;

namespace {
// A value, or with bits the low bits bits of one that is wider: what a
// transfer of that many bits leaves of it.
struct Held {
  Value *v;
  unsigned bits = 0;
  bool operator==(const Held &rhs) const { return v == rhs.v && bits == rhs.bits; }
  bool operator<(const Held &rhs) const { return std::tie(v, bits) < std::tie(rhs.v, rhs.bits); }
};

// The values a location is known to hold, sorted; empty for nothing known.
using Contents = SmallVector<Held, 2>;

template <class K> static bool isSame(const DenseMap<K, Contents> &a, const DenseMap<K, Contents> &b) {
  return a.size() == b.size() && all_of(a, [&](const auto &entry) {
           auto it = b.find(entry.first);
           return it != b.end() && it->second == entry.second;
         });
}

struct FlowState {
  DenseMap<const Value *, Contents> values;
  DenseMap<const StackObject *, Contents> slots;
  // Always empty, for what is in neither map.
  Contents unknown;
  bool operator==(const FlowState &rhs) const { return isSame(values, rhs.values) && isSame(slots, rhs.slots); }
};

// The opcode, properties and results of an operation, apart from the
// operation: removing one that nothing reads clears it.
struct Recipe {
  CSEKey properties;
  std::vector<Value *> results;
};

// How an added value got its contents, to trace a loss back with.
struct Source {
  enum KindTy : uint8_t { Moved, Loaded, Joined };
  KindTy kind;
  Value *from = nullptr;
  StackObject *slot = nullptr;
  Block *b = nullptr;
  unsigned index = 0;
};
} // namespace

static Contents only(Value *v) {
  return Contents{Held{v}};
}

static std::string joinParts(ArrayRef<std::string> parts, const char *between) {
  std::string text;
  for (const std::string &part : parts)
    text += (text.empty() ? "" : between) + part;
  return text;
}

static bool contains(const Contents &c, Held h) { return std::binary_search(c.begin(), c.end(), h); }

static void add(Contents &c, Held h) {
  auto it = std::lower_bound(c.begin(), c.end(), h);
  if (it == c.end() || !(*it == h))
    c.insert(it, h);
}

static Contents intersect(const Contents &a, const Contents &b) {
  Contents result;
  std::set_intersection(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(result));
  return result;
}

static const Contents &get(const FlowState &state, const Value *v) {
  auto it = state.values.find(v);
  return it == state.values.end() ? state.unknown : it->second;
}

static const Contents &get(const FlowState &state, const StackObject *slot) {
  auto it = state.slots.find(slot);
  return it == state.slots.end() ? state.unknown : it->second;
}

// Whether any bits will do at each read of v. Reads of an arbitrary value need
// not agree, since selection makes a constant where a freeze reads it.
static bool isUndefined(const Value *v) {
  const Operation *def = v->getDefiningOperation();
  return isArbitrary(v) || (def && def->name == &GenericOp::arbitrary);
}

static bool isRegisterValue(const Value *v) { return v->type.isRegister() && !isUndefined(v); }

// No register operand and no ordering: the state operands are arbitrary or
// the state of frame setup, which holds everywhere. A distinct operation,
// such as a committed arbitrary value, may produce other bits each time.
static bool isInvariant(const Operation &op) {
  return !op.hasTrait(Trait::Distinct) &&
         all_of(op.operands, [](const Operand *o) { return isArbitrary(o->get()) || isFrameReady(o->get()); });
}

struct ValueFlowCheck::Snapshot {
  // Per operation, the value each operand referred to; null where that is no
  // register or arbitrary.
  MapVector<const Operation *, std::vector<Value *>> operands;
  DenseMap<const Operation *, SmallVector<std::pair<unsigned, unsigned>, 2>> commutable;
  // The operation that defined each register result, and each other result:
  // a replacement takes the results over.
  DenseMap<const Value *, const Operation *> definitions;
  DenseMap<const Value *, const Operation *> producers;
  DenseMap<const Operation *, const OperationName *> operation_names;
  // Per edge, the value it fed into each register argument of its target,
  // where that was not arbitrary.
  DenseMap<const BlockEdge *, DenseMap<const Value *, Value *>> incoming;
  DenseMap<const Block *, std::vector<Value *>> arguments;
  DenseMap<const Value *, Block *> argument_blocks;
  DenseMap<const OperationName *, std::vector<Recipe>> invariant;
  // The operations that may disappear.
  DenseSet<const Operation *> removable;
  DenseSet<const Value *> invariant_values;
  // The register results of the invariant loads from constant memory and of
  // the invariant operations that make an integer.
  TreeMap<ConstantKey, Contents> constant_reads;
  DenseMap<uint64_t, Contents> register_constants;
  // The results of the original narrow moves, by what they move, how many
  // bits and the opcode: an added move of the same computes the same.
  TreeMap<std::tuple<const Value *, unsigned, const OperationName *>, std::vector<Value *>> narrow_moves;
  // What each of those results was moved from, and how many bits.
  DenseMap<const Value *, Held> narrow_sources;
  // For the results of operations that compute the same from the same values,
  // those of the others, and for what they read, all of their results.
  DenseMap<const Value *, SmallVector<Value *, 2>> twins, derived;
  DenseMap<const Value *, std::string> names;
  // The block arguments that always hold what another value holds.
  DenseMap<const Value *, Value *> leaders;
  // The leader of the values that always hold the same if not for their
  // subregisters, and in how many low bits; 0 for all.
  DenseMap<const Value *, Held> low_leaders;
};

// Find the operations of s that compute the same from the same registers.
static void findTwins(MIFunction &f, ValueFlowCheck::Snapshot &s) {
  auto leader_of = [&](const Value *v) -> const Value * {
    auto it = s.leaders.find(v);
    return it == s.leaders.end() ? v : it->second;
  };
  using Input = std::pair<const Value *, unsigned>;
  TreeMap<std::tuple<const OperationName *, std::vector<uint64_t>, std::vector<Input>>, SmallVector<Operation *, 2>>
      groups;
  for (Block *b : f.blocks)
    for (Operation *op : b->operations) {
      if (op->hasTrait(Trait::Distinct | Trait::Clobbers) || isInvariant(*op) || none_of(op->results, isRegisterValue))
        continue;
      std::vector<Input> inputs;
      for (const Operand *o : op->operands)
        if (isRegisterValue(o->get()))
          inputs.push_back({leader_of(o->get()), o->c.sub_reg});
        else if (!isArbitrary(o->get()) && !isFrameReady(o->get()))
          break;
        else
          inputs.push_back({nullptr, 0});
      if (inputs.size() != op->operands.size())
        continue;
      CSEKey properties;
      properties.addProperties(*op);
      groups[{op->name, std::vector<uint64_t>(properties.get().begin(), properties.get().end()), std::move(inputs)}]
          .push_back(op);
    }
  for (auto &[key, ops] : groups) {
    if (ops.size() < 2)
      continue;
    for (Operation *op : ops)
      for (Value *result : op->results) {
        if (!isRegisterValue(result))
          continue;
        for (Operation *other : ops)
          if (other != op && other->results[result->number]->type.sub_reg == result->type.sub_reg)
            s.twins[result].push_back(other->results[result->number]);
        for (auto &[read, sub_reg] : std::get<2>(key))
          if (read)
            s.derived[read].push_back(result);
      }
  }
}

// The arguments that only arbitrary values and each other reach.
static DenseSet<const Value *> arbitraryArguments(MIFunction &f) {
  DenseSet<const Value *> found;
  for (Block *b : f.blocks)
    for (Value *argument : b->arguments)
      if (!b->ins.empty() && argument->type.kind == Constraint::RegClass)
        found.insert(argument);
  for (bool changed = true; changed;) {
    changed = false;
    for (Block *b : f.blocks)
      for (Value *argument : b->arguments)
        if (found.contains(argument) && any_of(b->ins, [&](BlockEdge *edge) {
              const Value *v = edge->operands[argument->number]->get();
              return !isUndefined(v) && !found.contains(v);
            }))
          changed |= found.erase(argument) != 0;
  }
  return found;
}

ValueFlowCheck::ValueFlowCheck(MIFunction &f, RegAllocTarget &target)
    : f(f), target(target), before(std::make_unique<Snapshot>()) {
  Snapshot &s = *before;
  for (Block *b : f.blocks) {
    for (Value *argument : b->arguments)
      s.names[argument] = describe(*argument);
    for (Operation *op : b->operations)
      for (Value *result : op->results)
        s.names[result] = describe(*result);
  }

  DenseSet<const Value *> any_bits = arbitraryArguments(f);
  for (Block *b : f.blocks) {
    std::vector<Value *> &arguments = s.arguments[b];
    for (Value *argument : b->arguments)
      if (isRegisterValue(argument)) {
        arguments.push_back(argument);
        s.argument_blocks[argument] = b;
      }
    for (BlockEdge *edge : b->ins) {
      DenseMap<const Value *, Value *> &incoming = s.incoming[edge];
      for (Value *argument : arguments)
        if (Value *v = edge->operands[argument->number]->get(); isRegisterValue(v))
          incoming[argument] = v;
    }
    for (Operation *op : b->operations) {
      std::vector<Value *> &operands = s.operands[op];
      for (Operand *o : op->operands)
        operands.push_back(isRegisterValue(o->get()) && !any_bits.contains(o->get()) ? o->get() : nullptr);
      s.operation_names[op] = op->name;
      bool register_result = false;
      for (Value *result : op->results) {
        if (isRegisterValue(result)) {
          s.definitions[result] = op;
          register_result = true;
        } else {
          s.producers[result] = op;
        }
      }
      SmallVector<Commutation, 2> swaps;
      target.getCommutations(*op, swaps);
      for (const Commutation &swap : swaps)
        s.commutable[op].push_back({swap.index0, swap.index1});
      ValueTransfer transfer;
      if (target.classify(*op, transfer) && transfer.kind == ValueTransfer::Move && transfer.bits)
        for (auto [operand, result] : transfer.moves) {
          Value *source = op->operands[operand]->get();
          s.narrow_moves[{source, transfer.bits, op->name}].push_back(op->results[result]);
          s.narrow_sources[op->results[result]] = {source, transfer.bits};
        }
      // Without an effect an operation may go once nothing reads it; a read
      // that needed it would find the wrong value.
      bool invariant = isInvariant(*op);
      if (invariant || !hasEffect(*op))
        s.removable.insert(op);
      if (!invariant || !register_result)
        continue;
      Recipe &r = s.invariant[op->name].emplace_back();
      r.properties.addProperties(*op);
      r.results.assign(op->results.begin(), op->results.end());
      insert_range(s.invariant_values, op->results);
      ConstantKey key;
      uint64_t constant;
      bool read = target.getConstantRead(*op, key);
      bool number = target.getRegisterConstant(*op, constant);
      for (Value *result : op->results) {
        if (!isRegisterValue(result))
          continue;
        if (read)
          add(s.constant_reads[key], {result});
        if (number)
          add(s.register_constants[constant], {result});
      }
    }
  }
  auto get_moved = [&](const Value &v) -> Value * {
    const Operation *def = v.getDefiningOperation();
    ValueTransfer transfer;
    if (!def || !target.classify(*def, transfer) || transfer.kind != ValueTransfer::Move || transfer.moves.size() != 1)
      return nullptr;
    // Both are the low bits that the move moves.
    const Operand &o = *def->operands[transfer.moves[0].first];
    return transfer.bits && v.type.sub_reg && o.c.sub_reg == v.type.sub_reg && o.get()->type.sub_reg == v.type.sub_reg
               ? o.get()
               : nullptr;
  };
  for (auto [argument, leader] : equalArguments(f, get_moved))
    s.leaders[argument] = leader;
  auto equal = equalArguments(f, get_moved, /*skip=*/nullptr, /*any_bits=*/true);
  auto narrow = [&](Held &h, const Value &v) {
    unsigned bits = v.type.sub_reg ? 0 : target.getMovedBits(v);
    if (bits && (!h.bits || bits < h.bits))
      h.bits = bits;
  };
  for (auto [argument, leader] : equal) {
    Held &h = s.low_leaders.try_emplace(leader, Held{leader}).first->second;
    narrow(h, *leader);
    narrow(h, *argument);
    for (const Value *v : {argument, leader})
      if (auto *b = dyn_cast<Block>(v->owner))
        for (BlockEdge *edge : b->ins)
          for (const Value *in = edge->operands[v->number]->get(); in; in = get_moved(*in))
            narrow(h, *in);
  }
  for (auto [argument, leader] : equal)
    s.low_leaders[argument] = Held(s.low_leaders.lookup(leader));
  findTwins(f, s);
  if (s.leaders.empty())
    return;
  // Locations hold leaders, and so the moves are looked up by them.
  decltype(s.narrow_moves) moves;
  for (auto &[key, results] : s.narrow_moves) {
    auto [v, bits, name] = key;
    auto it = s.leaders.find(v);
    std::vector<Value *> &same = moves[{it == s.leaders.end() ? v : it->second, bits, name}];
    same.insert(same.end(), results.begin(), results.end());
  }
  s.narrow_moves = std::move(moves);
}

ValueFlowCheck::~ValueFlowCheck() = default;

// The register values of the allocated function that live into each block.
static DenseMap<const Block *, DenseSet<Value *>> computeLiveIns(MIFunction &f) {
  DenseMap<const Block *, DenseSet<Value *>> uses, definitions, live_in;
  for (Block *b : f.blocks) {
    DenseSet<Value *> &defined = definitions[b], &used = uses[b];
    insert_range(defined, b->arguments);
    auto read = [&](Value *v) {
      if (!defined.count(v) && isRegisterValue(v))
        used.insert(v);
    };
    for (Operation *op : b->operations) {
      for (Operand *o : op->operands)
        read(o->get());
      insert_range(defined, op->results);
    }
    for (BlockEdge *edge : b->outs)
      for (Operand *o : edge->operands)
        read(o->get());
    live_in[b];
  }
  std::deque<Block *> worklist(f.blocks.rbegin(), f.blocks.rend());
  DenseSet<Block *> queued;
  insert_range(queued, f.blocks);
  while (!worklist.empty()) {
    Block *b = worklist.front();
    worklist.pop_front();
    queued.erase(b);
    DenseSet<Value *> live = uses[b];
    for (Block *successor : b->successors())
      for (Value *v : live_in[successor])
        if (!definitions[b].count(v))
          live.insert(v);
    if (live.size() == live_in[b].size())
      continue;
    live_in[b] = std::move(live);
    for (Block *predecessor : b->predecessors())
      if (queued.insert(predecessor).second)
        worklist.push_back(predecessor);
  }
  return live_in;
}

namespace {
// How far a lost value is traced back, in steps.
constexpr unsigned trace_limit = 12;

struct Checker {
  MIFunction &f;
  const ValueFlowCheck::Snapshot &s;
  RegAllocTarget &target;
  DenseMap<const Block *, DenseSet<Value *>> live_ins;
  DenseMap<const Block *, FlowState> exit_states;
  std::vector<std::string> errors;
  // Where each value that holds no known value came from, for messages.
  DenseMap<const Value *, std::string> origins;
  // The state being checked, for messages.
  FlowState *current = nullptr;
  // The original operations that a replacement took the place of.
  DenseSet<const Operation *> replaced;
  DenseMap<const Value *, Source> sources;
  // The error reported for each wrong value, and how many more reads of it
  // there were.
  DenseMap<const Value *, unsigned> reported;
  MapVector<const Value *, unsigned> repeats;
  DenseSet<const Value *> traced;
  // Every spill slot. One with loads only is for an argument that is arbitrary
  // on each path.
  SetVector<StackObject *> slots;
  // The widths of the narrow transfers that left a truncated value.
  std::set<unsigned> truncations;
  // The values that a location of the block being walked may hold: the others
  // have no copy to make stale.
  DenseSet<const Value *> present;
  bool numbered = false;

  Checker(MIFunction &f, const ValueFlowCheck::Snapshot &s, RegAllocTarget &target)
      : f(f), s(s), target(target), live_ins(computeLiveIns(f)) {
    for (auto &entry : s.low_leaders)
      if (entry.second.bits)
        truncations.insert(entry.second.bits);
    // Of every narrow move that may come, before the first join.
    for (Block *b : f.blocks)
      for (Operation *op : b->operations) {
        ValueTransfer transfer;
        if (target.classify(*op, transfer) && transfer.bits)
          truncations.insert(transfer.bits);
      }
  }

  std::string name(const Value *v) {
    auto it = s.names.find(v);
    if (it != s.names.end())
      return it->second;
    // The prime tells an added %5 from the %5 of before.
    return describe(*v) + "'";
  }
  std::string name(Held h) {
    std::string result = name(h.v);
    if (h.bits)
      result += " (low " + std::to_string(h.bits) + " bits)";
    return result;
  }

  Held truncated(Held h, unsigned bits) {
    unsigned width = target.getMovedBits(*h.v);
    if (width && width <= bits && (!h.bits || h.bits >= width))
      return {h.v};
    if (h.bits)
      return h.bits <= bits ? h : Held{h.v, bits};
    truncations.insert(bits);
    return {h.v, bits};
  }
  // What a transfer of the low bits bits, all for 0, leaves of c.
  Contents truncate(const Contents &c, unsigned bits) {
    if (!bits)
      return c;
    Contents result;
    for (Held h : c)
      add(result, truncated(h, bits));
    return result;
  }
  // c, which an added move of bits bits left, with the results of the
  // original moves of the same bits and opcode of each of them; for a store
  // or load, without name, of any opcode.
  Contents narrowMoved(Contents c, unsigned bits, const OperationName *name) {
    if (!bits || s.narrow_moves.empty())
      return c;
    Contents result = c;
    for (Held h : c) {
      if (h.bits && h.bits != bits)
        continue;
      for (auto it = s.narrow_moves.lower_bound({h.v, bits, name}), end = s.narrow_moves.end();
           it != end && std::get<0>(it->first) == h.v && std::get<1>(it->first) == bits &&
           (!name || std::get<2>(it->first) == name);
           ++it)
        for (Value *same : it->second) {
          add(result, {same});
          present.insert(same);
        }
    }
    return result;
  }
  // Result was just moved from the low bits of another value: every location
  // that holds those holds the low bits of result, but maybe not what the
  // move clears above them.
  void spreadNarrowMove(FlowState &state, Value *result) {
    auto it = s.narrow_sources.find(result);
    if (it == s.narrow_sources.end())
      return;
    Value *source = leader(it->second.v);
    unsigned bits = it->second.bits;
    auto spread = [&](Contents &c) {
      if (none_of(c, [&](Held h) { return h.v == source && (!h.bits || h.bits >= bits); }))
        return;
      add(c, {result, bits});
      truncations.insert(bits);
    };
    for (auto &entry : state.values)
      spread(entry.second);
    for (auto &entry : state.slots)
      spread(entry.second);
    present.insert(result);
  }
  // c and the truncations of each of them that it implies.
  Contents withLowBits(const Contents &c) {
    Contents implied = c;
    for (Held h : c)
      for (unsigned bits : truncations) {
        if (!h.bits)
          add(implied, truncated(h, bits));
        else if (bits < h.bits)
          add(implied, {h.v, bits});
      }
    return implied;
  }

  // What an instruction that makes v anew leaves: maybe not the bits above it.
  Held remade(Value *v) {
    unsigned bits = target.getValueBits(*v);
    if (bits == target.getMovedBits(*v))
      return {v};
    truncations.insert(bits);
    return {v, bits};
  }

  // The value that locations hold where they hold v.
  Value *leader(Value *v) const {
    auto it = s.leaders.find(v);
    return it == s.leaders.end() ? v : it->second;
  }

  // Whether a read of the low bits bits, all for 0, of a location holding c
  // finds v.
  bool holds(const Contents &c, Value *v, unsigned bits) const {
    v = leader(v);
    auto reaches = [&](unsigned width) { return !width || (bits && width >= bits); };
    Held low = s.low_leaders.lookup(v);
    return any_of(c, [&](Held h) {
      return reaches(h.bits) && (h.v == v || (low.v && reaches(low.bits) && s.low_leaders.lookup(h.v).v == low.v));
    });
  }

  // The same for an instruction, which reads nothing of value above what v
  // has.
  bool finds(const Contents &c, Value *v, unsigned bits) {
    unsigned width = target.getValueBits(*v);
    if (width != target.getMovedBits(*v) && (!bits || bits > width))
      bits = width;
    return holds(c, v, bits);
  }

  std::string describeContents(const Contents &c) {
    if (c.empty())
      return "nothing known";
    std::vector<std::string> names;
    // Of each value the widest part, which comes first if whole, else last.
    for (unsigned i = 0, e = c.size(); i != e; ++i) {
      if (i && !c[i - 1].bits && c[i - 1].v == c[i].v) {
        while (i + 1 != e && c[i + 1].v == c[i].v)
          ++i;
        continue;
      }
      while (c[i].bits && i + 1 != e && c[i + 1].v == c[i].v)
        ++i;
      names.push_back(name(c[i]));
    }
    sort(names);
    return "{" + joinParts(names, ", ") + "}";
  }

  // Visit what is computed from v that a location may hold for a twin of it.
  void forEachDerived(const Value *v, function_ref<void(Value *)> visit) {
    SmallVector<const Value *, 8> pending = {v};
    DenseSet<const Value *> seen;
    seen.insert(v);
    while (!pending.empty()) {
      auto it = s.derived.find(pending.pop_back_val());
      if (it == s.derived.end())
        continue;
      for (Value *result : it->second)
        if (seen.insert(result).second) {
          visit(result);
          pending.push_back(result);
        }
    }
  }

  // A new instance of v makes every copy of the old one stale, and what was
  // computed from it.
  void kill(FlowState &state, Value *v) {
    remove(state, v);
    forEachDerived(v, [&](Value *result) { remove(state, result); });
  }
  void remove(FlowState &state, Value *v) {
    if (s.invariant_values.count(v) || !present.count(v))
      return;
    auto remove = [&](Contents &c) {
      auto first = std::lower_bound(c.begin(), c.end(), Held{v});
      auto last = first;
      while (last != c.end() && last->v == v)
        ++last;
      c.erase(first, last);
    };
    for (auto &entry : state.values)
      remove(entry.second);
    for (auto &entry : state.slots)
      remove(entry.second);
  }

  // What a location holds at the top of b, given what it holds at the end of
  // each incoming edge, null where that is not known yet: what every edge
  // agrees on, less the original arguments of b, which reach their block again
  // as a previous instance, plus each original argument whose incoming value
  // every edge carries.
  Contents join(Block &b, function_ref<const Contents *(BlockEdge &)> get_contents) {
    auto own_it = s.arguments.find(&b);
    ArrayRef<Value *> own;
    if (own_it != s.arguments.end())
      own = own_it->second;
    bool known = false;
    Contents result;
    SmallVector<Value *, 4> matched(own.begin(), own.end());
    // The same for the low bits of each.
    SmallVector<Held, 8> matched_low;
    for (Value *argument : own)
      for (unsigned bits : truncations)
        if (unsigned width = target.getMovedBits(*argument); !width || bits < width)
          matched_low.push_back({argument, bits});
    for (BlockEdge *edge : b.ins) {
      const Contents *at = get_contents(*edge);
      if (!at)
        continue;
      Contents incoming = truncations.empty() ? *at : withLowBits(*at);
      result = known ? intersect(result, incoming) : incoming;
      known = true;
      auto expected = s.incoming.find(edge);
      if (expected == s.incoming.end()) {
        matched.clear();
        matched_low.clear();
        continue;
      }
      // An arbitrary incoming value leaves the argument undefined on that
      // edge: whatever the edge carries will do.
      erase_if(matched, [&](Value *argument) {
        auto it = expected->second.find(argument);
        return it != expected->second.end() && !holds(incoming, it->second, target.getMovedBits(*argument));
      });
      erase_if(matched_low, [&](Held h) {
        auto it = expected->second.find(h.v);
        return it != expected->second.end() && !holds(incoming, it->second, h.bits);
      });
    }
    DenseSet<const Value *> stale;
    insert_range(stale, own);
    for (Value *argument : own)
      forEachDerived(argument, [&](Value *v) { stale.insert(v); });
    erase_if(result, [&](Held h) { return stale.contains(h.v); });
    for (Held h : matched_low)
      add(result, {leader(h.v), h.bits});
    for (Value *argument : matched)
      add(result, {leader(argument)});
    return result;
  }

  FlowState entryState(Block &b) {
    FlowState state;
    auto own_it = s.arguments.find(&b);
    ArrayRef<Value *> own;
    if (own_it != s.arguments.end())
      own = own_it->second;
    if (&b == &f.getEntry()) {
      for (Value *argument : own)
        state.values[argument] = only(argument);
      return state;
    }
    DenseMap<const BlockEdge *, const FlowState *> states;
    bool known = false;
    for (BlockEdge *edge : b.ins) {
      auto it = exit_states.find(edge->source);
      states[edge] = it == exit_states.end() ? nullptr : &it->second;
      known |= it != exit_states.end();
    }
    if (!known)
      return state;
    for (Value *v : live_ins[&b]) {
      Contents c = join(b, [&](BlockEdge &edge) -> const Contents * {
        const FlowState *exit = states[&edge];
        return exit ? &get(*exit, v) : nullptr;
      });
      if (!c.empty())
        state.values[v] = std::move(c);
    }
    // A slot that no predecessor has filled so far may still hold an
    // argument of this block: the edges not seen yet may fill it.
    SetVector<StackObject *> filled;
    if (!own.empty())
      filled = slots;
    else
      for (auto &entry : states)
        if (entry.second)
          for (auto &slot : entry.second->slots)
            filled.insert(const_cast<StackObject *>(slot.first));
    for (StackObject *slot : filled) {
      Contents c = join(b, [&](BlockEdge &edge) -> const Contents * {
        const FlowState *exit = states[&edge];
        return exit ? &get(*exit, slot) : nullptr;
      });
      if (!c.empty())
        state.slots[slot] = std::move(c);
    }
    for (Value *argument : b.arguments) {
      if (!isRegisterValue(argument))
        continue;
      unsigned index = argument->number;
      auto joined = [&] {
        return join(b, [&](BlockEdge &edge) -> const Contents * {
          const FlowState *exit = states[&edge];
          return exit ? &get(*exit, edge.operands[index]->get()) : nullptr;
        });
      };
      if (is_contained(own, argument)) {
        // checkEdges() has every edge pass the argument, but maybe not what is
        // above it in the register.
        Held h = remade(argument);
        h.v = leader(argument);
        if (h.bits)
          for (Held in : joined())
            if (in.v == h.v && h.bits && (!in.bits || in.bits > h.bits))
              h.bits = in.bits;
        state.values[argument] = {h};
        continue;
      }
      state.values[argument] = joined();
      origins[argument] = ("argument of " + std::to_string(b.number));
      sources[argument] = {Source::Joined, nullptr, nullptr, &b, index};
    }
    return state;
  }

  // The values whose register holds what store writes, as far as it writes
  // it.
  Contents storedConstant(const ValueTransfer &store) {
    uint64_t mask = store.bits && store.bits < 64 ? (uint64_t(1) << store.bits) - 1 : ~uint64_t(0);
    Contents values;
    for (auto &[constant, results] : s.register_constants)
      if ((constant & mask) == store.constant)
        for (Held h : results)
          add(values, remade(h.v));
    return truncate(values, store.bits);
  }

  void rematerialized(Operation &op, FlowState &state) {
    std::vector<const Recipe *> candidates;
    if (isInvariant(op)) {
      CSEKey properties;
      properties.addProperties(op);
      auto it = s.invariant.find(op.name);
      if (it != s.invariant.end())
        for (const Recipe &r : it->second)
          if (r.properties == properties && r.results.size() == op.results.size())
            candidates.push_back(&r);
      SmallVector<const OperationName *, 2> recreated;
      target.getRecreated(op, recreated);
      for (const OperationName *name : recreated)
        if (auto other = s.invariant.find(name); other != s.invariant.end())
          for (const Recipe &r : other->second)
            candidates.push_back(&r);
    }
    for (Value *result : op.results) {
      if (!isRegisterValue(result))
        continue;
      Contents &c = state.values[result];
      c.clear();
      for (const Recipe *r : candidates)
        c.push_back(remade(r->results[result->number]));
      sort(c);
      c.erase(std::unique(c.begin(), c.end()), c.end());
      origins[result] = "inserted " + describe(op);
    }
  }

  void transfer(Block &b, FlowState &state, bool check) {
    present.clear();
    for (auto &entry : state.values)
      for (Held h : entry.second)
        present.insert(h.v);
    for (auto &entry : state.slots)
      for (Held h : entry.second)
        present.insert(h.v);
    auto define = [&](Operation &op) {
      // Not isRegisterValue(): an arbitrary value read in several places
      // looks uncommitted once only its spill store, beside it, reads it.
      for (Value *result : op.results)
        if (s.definitions.count(result)) {
          kill(state, result);
          state.values[result] = only(result);
          if (auto it = s.twins.find(result); it != s.twins.end())
            for (Value *twin : it->second) {
              add(state.values[result], Held{twin});
              present.insert(twin);
            }
          spreadNarrowMove(state, result);
        }
      // A move also leaves what its operand holds, as far as it moves it, and
      // so what other moves of the same leave: edge moves may merge them.
      ValueTransfer transfer;
      if (!target.classify(op, transfer) || transfer.kind != ValueTransfer::Move)
        return;
      for (auto [operand, result] : transfer.moves) {
        Contents moved =
            narrowMoved(truncate(get(state, op.operands[operand]->get()), transfer.bits), transfer.bits, op.name);
        for (Held h : moved) {
          add(state.values[op.results[result]], h);
          present.insert(h.v);
        }
      }
    };
    for (Operation *op : b.operations) {
      auto expected = s.operands.find(op);
      if (expected != s.operands.end()) {
        if (check)
          checkOperation(*op, expected->second, state);
        // Equal invariant operations compute equal values, and one may stand
        // in for others that edge moves merged.
        if (any_of(op->results, [&](Value *r) { return s.invariant_values.count(r); }))
          rematerialized(*op, state);
        else
          define(*op);
        continue;
      }
      const Operation *original = nullptr;
      for (Value *result : op->results) {
        original = s.definitions.lookup(result);
        if (!original)
          original = s.producers.lookup(result);
        if (original)
          break;
      }
      if (original) {
        replaced.insert(original);
        if (check)
          checkReplacement(*op, *original, state);
        define(*op);
        continue;
      }
      ValueTransfer transfer;
      if (!target.classify(*op, transfer)) {
        rematerialized(*op, state);
        continue;
      }
      switch (transfer.kind) {
      case ValueTransfer::Move: {
        // All operands are read before any result is written.
        SmallVector<Contents, 2> moved;
        for (auto [operand, result] : transfer.moves)
          moved.push_back(get(state, op->operands[operand]->get()));
        for (unsigned i = 0; i != moved.size(); ++i) {
          auto move = transfer.moves[i];
          Contents &c = moved[i];
          Value *result = op->results[move.second];
          state.values[result] = narrowMoved(truncate(c, transfer.bits), transfer.bits, op->name);
          origins[result] = describe(*op);
          sources[result] = {Source::Moved, op->operands[move.first]->get()};
        }
        break;
      }
      case ValueTransfer::SlotStore:
        state.slots[transfer.slot] = narrowMoved(
            truncate(get(state, op->operands[transfer.moves[0].first]->get()), transfer.bits), transfer.bits, nullptr);
        break;
      case ValueTransfer::SlotConstant:
        state.slots[transfer.slot] = storedConstant(transfer);
        break;
      case ValueTransfer::SlotLoad: {
        Value *result = op->results[transfer.moves[0].second];
        state.values[result] = narrowMoved(truncate(get(state, transfer.slot), transfer.bits), transfer.bits, nullptr);
        origins[result] = "reload by " + describe(*op);
        sources[result] = {Source::Loaded, nullptr, transfer.slot, &b};
        break;
      }
      }
    }
  }

  void checkOperation(Operation &op, ArrayRef<Value *> expected, FlowState &state) {
    std::string where = (std::to_string(op.parent->number) + ": " + describe(op));
    unsigned num_operands = op.operands.size();
    if (num_operands != expected.size()) {
      errors.push_back(where + " has " + std::to_string(num_operands) + " operands, " +
                       std::to_string(expected.size()) + " before allocation");
      return;
    }
    auto reads = [&](unsigned position, unsigned index) {
      return !expected[position] ||
             finds(get(state, op.operands[index]->get()), expected[position], target.getOperandBits(op, index));
    };
    auto holds_swapped = [&](unsigned first, unsigned second) {
      for (unsigned i = 0, e = expected.size(); i != e; ++i)
        if (!reads(i, i == first ? second : i == second ? first : i))
          return false;
      return true;
    };
    if (holds_swapped(0, 0))
      return;
    if (auto it = s.commutable.find(&op); it != s.commutable.end())
      for (auto [first, second] : it->second)
        if (holds_swapped(first, second))
          return;
    for (unsigned i = 0, e = expected.size(); i != e; ++i)
      if (!reads(i, i))
        mismatch(where + " operand " + std::to_string(i), expected[i], op.operands[i]->get());
  }

  // op took the place of original and reads its operands from registers,
  // spill slots or constant memory.
  void checkReplacement(Operation &op, const Operation &original, FlowState &state) {
    ArrayRef<Value *> expected = s.operands.find(&original)->second;
    const OperationName &original_name = *s.operation_names.lookup(&original);
    auto get_contents = [&](const OperandSource &read) -> const Contents & {
      switch (read.kind) {
      case OperandSource::SlotRead:
        return get(state, read.slot);
      case OperandSource::ConstantRead: {
        auto it = s.constant_reads.find(read.key);
        return it == s.constant_reads.end() ? state.unknown : it->second;
      }
      case OperandSource::Operand:
        if (read.index < op.operands.size())
          return get(state, op.operands[read.index]->get());
        return state.unknown;
      case OperandSource::None:
        return state.unknown;
      }
      unreachable("covered switch");
    };
    auto found = [&](Value *v, const OperandSource &read) {
      if (!v)
        return true;
      unsigned bits = 0;
      if (read.kind == OperandSource::SlotRead)
        bits = read.bits;
      else if (read.kind == OperandSource::Operand && read.index < op.operands.size())
        bits = target.getOperandBits(op, read.index);
      return finds(get_contents(read), v, bits);
    };
    std::vector<std::vector<OperandSource>> mappings;
    target.getReplacementOperands(original_name, op, mappings);
    auto at = [](ArrayRef<OperandSource> mapping, unsigned index) {
      return index < mapping.size() ? mapping[index] : OperandSource();
    };
    for (ArrayRef<OperandSource> mapping : mappings) {
      bool all = true;
      for (unsigned i = 0, e = expected.size(); i != e && all; ++i)
        all = found(expected[i], at(mapping, i));
      if (all)
        return;
    }
    std::string where = (std::to_string(op.parent->number) + ": " + describe(op) + " replacing " + original_name.name);
    if (mappings.empty()) {
      errors.push_back(where + " is not a known replacement");
      return;
    }
    for (unsigned i = 0, e = expected.size(); i != e; ++i) {
      OperandSource read = at(mappings[0], i);
      Value *v = expected[i];
      if (found(v, read))
        continue;
      if (read.kind == OperandSource::Operand && read.index >= op.operands.size())
        read = OperandSource();
      std::string start = where + " operand " + std::to_string(i) + ": expected " + name(v) + ", ";
      switch (read.kind) {
      case OperandSource::SlotRead: {
        std::string message = start + "read from a slot holding " + describeContents(get_contents(read));
        for (const std::string &line : traceSlot(*read.slot, *op.parent, v))
          message += "\n    " + line;
        errors.push_back(std::move(message));
        break;
      }
      case OperandSource::None:
        errors.push_back(start + "not read");
        break;
      case OperandSource::ConstantRead:
        errors.push_back(start + "read from constant memory holding " + describeContents(get_contents(read)));
        break;
      case OperandSource::Operand:
        mismatch(where + " operand " + std::to_string(i), v, op.operands[read.index]->get());
        break;
      }
    }
  }

  // Report that actual does not hold expected, with how it lost it: once per
  // wrong value, counting the other reads of it.
  void mismatch(const std::string &where, Value *expected, Value *actual, const Contents *holding = nullptr) {
    if (reported.count(actual)) {
      ++repeats[actual];
      return;
    }
    Contents c = holding ? *holding : get(*current, actual);
    reported[actual] = errors.size();
    Value *representative = leader(expected);
    std::string message = where + ": expected " + name(expected);
    if (representative != expected)
      message += " (equal to " + name(representative) + ")";
    message += ", got " + name(actual);
    if (auto it = origins.find(actual); it != origins.end())
      message += " (" + it->second + ")";
    message += " holding " + describeContents(c);
    for (const std::string &line : trace(actual, expected))
      message += "\n    " + line;
    errors.push_back(std::move(message));
  }

  // Where v should have received expected and did not.
  std::vector<std::string> trace(Value *v, Value *expected) {
    expected = leader(expected);
    std::vector<std::string> lines;
    for (unsigned step = 0; step != trace_limit; ++step) {
      if (!traced.insert(v).second) {
        lines.push_back(name(v) + ": traced above");
        break;
      }
      auto it = sources.find(v);
      if (it == sources.end())
        break;
      const Source &from = it->second;
      if (from.kind == Source::Moved) {
        v = from.from;
        continue;
      }
      if (from.kind == Source::Loaded) {
        lines.push_back((name(v) + " is reloaded in " + std::to_string(from.b->number)));
        append_range(lines, traceSlot(*from.slot, *from.b, expected));
        break;
      }
      std::vector<std::string> parts;
      Value *lost = nullptr;
      for (BlockEdge *edge : from.b->ins) {
        Value *incoming = edge->operands[from.index]->get();
        auto exit = exit_states.find(edge->source);
        Contents c = exit == exit_states.end() ? Contents() : get(exit->second, incoming);
        parts.push_back(
            ("from " + std::to_string(edge->source->number) + " " + name(incoming) + " " + describeContents(c)));
        if (!lost && !contains(c, {expected}))
          lost = incoming;
      }
      lines.push_back((name(v) + " joins at " + std::to_string(from.b->number) + ": " + joinParts(parts, ", ")));
      if (!lost || lost == v)
        break;
      v = lost;
    }
    return lines;
  }

  Block *definitionBlock(Value *v) {
    if (isa<Block>(v->owner))
      return s.argument_blocks.lookup(v);
    const Operation *definition = s.definitions.lookup(v);
    return definition ? definition->parent : nullptr;
  }

  // A path on which the slot read in b does not receive Expected: back from b
  // over predecessors that do not supply it, to where expected is defined or
  // the function is entered.
  std::vector<std::string> traceSlot(StackObject &slot, Block &b, Value *expected) {
    expected = leader(expected);
    if (contains(get(entryState(b), &slot), {expected}))
      return {("the slot holds it at the top of " + std::to_string(b.number) + " and is overwritten before the read")};
    Block *definition = definitionBlock(expected);
    DenseMap<Block *, Block *> previous;
    previous[&b] = nullptr;
    std::deque<Block *> worklist{&b};
    Block *start = nullptr;
    while (!worklist.empty()) {
      Block *current = worklist.front();
      worklist.pop_front();
      if (current == definition || current->ins.empty()) {
        start = current;
        break;
      }
      for (BlockEdge *edge : current->ins) {
        Block *from = edge->source;
        auto exit = exit_states.find(from);
        if (previous.count(from) || exit == exit_states.end() || contains(get(exit->second, &slot), {expected}))
          continue;
        previous[from] = current;
        worklist.push_back(from);
      }
    }
    if (!start)
      return {"the slot loses it around a cycle"};
    std::vector<std::string> names;
    for (Block *on = start; on; on = previous.lookup(on))
      names.push_back(std::to_string(on->number));
    std::string where = (start == definition ? "from its definition in " : "from function entry ") + names[0];
    if (names.size() > 8) {
      names.erase(names.begin() + 4, names.end() - 3);
      names.insert(names.begin() + 4, "...");
    }
    return {"no store to the slot on the path " + where + ": " + joinParts(names, " -> ")};
  }

  // Each original argument receives its original incoming value.
  void checkEdges(Block &b, FlowState &state) {
    for (BlockEdge *edge : b.outs) {
      auto expected = s.incoming.find(edge);
      Block &dest = *edge->dest;
      auto arguments = s.arguments.find(&dest);
      if (arguments == s.arguments.end())
        continue;
      std::string where = ("edge " + std::to_string(b.number) + " -> " + std::to_string(dest.number));
      for (Value *argument : arguments->second) {
        // The uses of a removed argument are checked instead.
        if (argument->number >= dest.arguments.size() || dest.arguments[argument->number] != argument)
          continue;
        if (expected == s.incoming.end()) {
          errors.push_back(where + " is new and feeds original argument " + name(argument));
          continue;
        }
        auto it = expected->second.find(argument);
        if (it == expected->second.end())
          continue;
        Value *v = edge->operands[argument->number]->get();
        const Contents &c = get(state, v);
        if (!finds(c, it->second, target.getValueBits(*argument)))
          mismatch(where + " argument " + name(argument), it->second, v, &c);
      }
    }
  }

  void run() {
    for (Block *b : f.blocks)
      for (Operation *op : b->operations) {
        ValueTransfer transfer;
        if (!s.operands.count(op) && target.classify(*op, transfer) && transfer.kind != ValueTransfer::Move)
          slots.insert(transfer.slot);
      }
    std::vector<Block *> order = reversePostOrder(f);
    std::deque<Block *> worklist(order.begin(), order.end());
    DenseSet<Block *> queued;
    insert_range(queued, order);
    while (!worklist.empty()) {
      Block *b = worklist.front();
      worklist.pop_front();
      queued.erase(b);
      FlowState state = entryState(*b);
      transfer(*b, state, false);
      auto exit = exit_states.find(b);
      if (exit != exit_states.end() && exit->second == state)
        continue;
      exit_states[b] = std::move(state);
      for (Block *successor : b->successors())
        if (queued.insert(successor).second)
          worklist.push_back(successor);
    }
    for (Block *b : order) {
      FlowState state = entryState(*b);
      current = &state;
      transfer(*b, state, true);
      checkEdges(*b, state);
    }
    current = nullptr;
    for (auto [v, count] : repeats) {
      std::string &message = errors[reported[v]];
      message.insert(std::min(message.find('\n'), message.size()),
                     "  (" + std::to_string(count) + " more read" + (count > 1 ? "s" : "") + " of it)");
    }
    for (auto &entry : s.operands) {
      const Operation *op = entry.first;
      if (!op->parent && !s.removable.count(op) && !replaced.count(op))
        errors.push_back(
            (str(s.operation_names.lookup(op)->name) + ", reading registers or ordered by state, was removed"));
    }
  }
};
} // namespace

std::vector<std::string> ValueFlowCheck::check() {
  Checker c(f, *before, target);
  c.run();
  return std::move(c.errors);
}
