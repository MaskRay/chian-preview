//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Carrying loop invariants in a register of their own through hot loops.
//
// Runs on scheduled MIR right before allocation. For each chosen value that a
// loop with one entering edge reads, the header gets a new argument that the
// entering edge passes the value and every other edge the argument itself,
// and the reads from the header on take the argument. Allocation places the
// argument like any other of a loop header, so the value is restored once on
// the way in and not at every read. The register demand of the loop bounds
// how many values it takes.
//
//===----------------------------------------------------------------------===//

#include "Machine/RegAllocParts.h"
#include <deque>

namespace lamvil::mir {
namespace {
using BlockSet = DenseSet<const Block *>;
using MemberCache = DenseMap<const Loop *, std::unique_ptr<BlockSet>>;

// Finds the definition of one variable that reaches a block, where every
// definition is written before the first read: a new block argument where a
// block has none, which goes again if its edges all pass one value. Only the
// blocks between the reads and the definitions are looked at.
class Reconstruction {
  Constraint type;
  DenseMap<Block *, Value *> values;
  std::deque<Value *> pending, trivial;
  // Per argument made, the values its edges pass other than itself, with the
  // number of edges passing each.
  DenseMap<Value *, DenseMap<Value *, unsigned>> incoming;
  // Per value, the arguments its uses on edges feed, with the number of
  // such uses, in the order of the first of them.
  DenseMap<Value *, MapVector<Value *, unsigned>> feeds;
  DenseMap<Value *, Value *> replacements;

  Value *canonical(Value *v);
  Value *readLocal(Block &b);
  void fill(Value &argument);
  void simplify(Value &argument);

public:
  // Type is that of the arguments made.
  explicit Reconstruction(Constraint type) : type(type) {}
  void write(Block &b, Value &v) { values[&b] = canonical(&v); }
  Value &read(Block &b);
};
} // namespace

Value *Reconstruction::canonical(Value *v) {
  SmallVector<Value *, 4> path;
  for (auto it = replacements.find(v); it != replacements.end(); it = replacements.find(v)) {
    path.push_back(v);
    v = it->second;
  }
  for (Value *previous : path)
    replacements[previous] = v;
  return v;
}

Value *Reconstruction::readLocal(Block &b) {
  Value *&known = values[&b];
  if (known)
    return known = canonical(known);
  Value &argument = b.addArgument(type);
  for (BlockEdge *edge : b.ins)
    while (edge->operands.size() < b.arguments.size())
      edge->addOperand();
  // Known before the predecessors are read, which may lead back here.
  known = &argument;
  pending.push_back(&argument);
  return &argument;
}

void Reconstruction::fill(Value &argument) {
  DenseMap<Value *, unsigned> counts;
  for (BlockEdge *edge : cast<Block>(argument.owner)->ins) {
    Value *v = readLocal(*edge->source);
    edge->operands[argument.number]->set(v);
    ++feeds[v][&argument];
    if (v != &argument)
      ++counts[v];
  }
  incoming[&argument] = std::move(counts);
  trivial.push_back(&argument);
}

// Replace argument by the one value its edges pass besides itself, if that is
// so. The arguments it feeds may then be passed one value as well.
void Reconstruction::simplify(Value &argument) {
  auto it = incoming.find(&argument);
  if (it == incoming.end() || it->second.size() != 1)
    return;
  Value *same = it->second.begin()->first;
  MapVector<Value *, unsigned> fed;
  if (auto fed_it = feeds.find(&argument); fed_it != feeds.end()) {
    fed = std::move(fed_it->second);
    feeds.erase(fed_it);
  }
  SmallVector<std::pair<Value *, unsigned>, 4> users;
  for (auto &[user, count] : fed)
    if (user != &argument && incoming.count(user))
      users.push_back({user, count});
  MapVector<Value *, unsigned> &into = feeds[same];
  for (auto [user, count] : users) {
    DenseMap<Value *, unsigned> &counts = incoming.find(user)->second;
    assert(counts.lookup(&argument) == count);
    counts.erase(&argument);
    if (user != same)
      counts[same] += count;
    into[user] += count;
  }
  argument.replaceAllUsesWith(*same);
  removeBlockArgument(argument);
  replacements[&argument] = same;
  incoming.erase(&argument);
  for (auto &user : users)
    trivial.push_back(user.first);
}

Value &Reconstruction::read(Block &b) {
  Value *v = readLocal(b);
  while (!pending.empty()) {
    Value *argument = pending.front();
    pending.pop_front();
    fill(*argument);
  }
  while (!trivial.empty()) {
    Value *argument = trivial.front();
    trivial.pop_front();
    simplify(*argument);
  }
  return *canonical(v);
}

static double getWeight(const BlockFrequencies &frequencies, const Block &b) {
  return std::min(frequencies.get(b), 1000000.0);
}

// The blocks of l, those of the loops inside it included.
static const BlockSet &getBlocks(const Loop &l, MemberCache &cache) {
  auto it = cache.find(&l);
  if (it != cache.end())
    return *it->second;
  auto members = std::make_unique<BlockSet>();
  for (Loop::Member m : l.members) {
    if (Block *b = m.b) {
      members->insert(b);
      continue;
    }
    const BlockSet &inner = getBlocks(*m.l, cache);
    insert_range(*members, inner);
  }
  return *(cache[&l] = std::move(members));
}

// The reads of v inside the loop, those of edges out of it included.
static SmallVector<Operand *, 8> getReads(const Value &v, const BlockSet &members) {
  SmallVector<Operand *, 8> reads;
  for (Operand &use : v.uses())
    if (members.count(use.getReaderBlock()))
      reads.push_back(&use);
  return reads;
}

// Whether the read wants one particular register.
static bool isFixed(const Operand &use) {
  if (BlockEdge *edge = use.getEdge())
    return edge->dest->arguments[use.number]->type.kind == Constraint::FixedReg;
  return use.c.kind == Constraint::FixedReg;
}

// Have the loop read a copy of the definition of v made on the way in.
static void rebuild(Value &v, const BlockSet &members, BlockEdge &entry, RegAllocTarget &target) {
  Value &clone = target.rematerialize(*entry.source->getTerminator(), v);
  for (Operand *use : getReads(v, members))
    use->set(&clone);
  if (!v.hasUses())
    removeOperation(*v.getDefiningOperation());
}

// Give v a new definition at the header of each of loops and let every read
// take the nearest definition: after a loop its argument carries on where the
// loop is left, joined with the value by a new argument where a path around
// the loop meets it.
static void splitAtHeaders(Value &v, ArrayRef<const Loop *> loops, RegAllocTarget &target, MemberCache &cache,
                           MapVector<Value *, CarriedValue> &carried) {
  unsigned reg_class = target.getCopyClass(v);
  assert(reg_class != no_class);
  Constraint type = target.getStandInType(v, reg_class);
  SmallVector<Operand *, 16> uses;
  for (Operand &use : v.uses())
    uses.push_back(&use);
  Reconstruction ssa(type);
  ssa.write(*v.getBlock(), v);
  SmallVector<std::pair<const Loop *, Value *>, 4> arguments;
  for (const Loop *l : loops) {
    Block &header = *l->getHeader();
    Value &argument = header.addArgument(type);
    for (BlockEdge *edge : header.ins) {
      assert(edge->operands.size() == argument.number);
      edge->addOperand();
    }
    ssa.write(header, argument);
    arguments.push_back({l, &argument});
  }
  for (Operand *use : uses)
    use->set(&ssa.read(*use->getReaderBlock()));
  for (auto [l, argument] : arguments) {
    const BlockSet &members = getBlocks(*l, cache);
    Value *entering = nullptr;
    for (BlockEdge *edge : cast<Block>(argument->owner)->ins) {
      Value &incoming = ssa.read(*edge->source);
      edge->operands[argument->number]->set(&incoming);
      if (&incoming != argument && !members.count(edge->source))
        entering = &incoming;
    }
    assert(entering && "nothing enters the loop");
    carried[argument] = {entering, l};
  }
}

// Read v from memory in each instruction of members that reads it and has a
// memory form for it; whether any did.
static bool foldReads(Value &v, const BlockSet &members, RegAllocTarget &target) {
  SmallVector<Operand *, 8> uses;
  for (Operand &use : v.uses())
    uses.push_back(&use);
  bool folded = false;
  for (Operand *use : uses) {
    Operation *reader = use->getOperation();
    if (!reader || use->get() != &v || !members.count(reader->parent))
      continue;
    DenseMap<unsigned, unsigned> moved;
    folded |= target.foldConstant(*reader, use->number, v, moved) != nullptr;
  }
  return folded;
}

bool carryLoopInvariants(MIFunction &f, const Liveness &live, const RegisterPressure &pressure, const LoopTree &loops,
                         const BlockFrequencies &frequencies, RegAllocTarget &target,
                         function_ref<bool(const Value &)> is_rematerializable,
                         MapVector<Value *, CarriedValue> &carried) {
  ArrayRef<PressureBank> banks = pressure.banks;
  MemberCache cache;
  DenseMap<const Value *, unsigned> order;
  for (const Block *b : f.blocks) {
    for (const Value *argument : b->arguments)
      order.try_emplace(argument, order.size());
    for (const Operation *op : b->operations)
      for (const Value *result : op->results)
        order.try_emplace(result, order.size());
  }

  struct Choice {
    const Loop *l;
    Value *v;
    bool recipe;
    BlockEdge *entry;
  };
  std::vector<Choice> chosen, left_out;
  // The values that each loop or a loop around it carries.
  DenseMap<const Loop *, DenseSet<const Value *>> carried_in;
  DenseMap<const Loop *, RegUnits> loop_clobbers;

  // Outer loops choose first, of loops side by side the one nearest the
  // entry.
  SmallVector<const Loop *, 8> stack;
  auto push_inner = [&](const Loop &l) {
    unsigned size = stack.size();
    for (Loop::Member m : l.members)
      if (Loop *inner = m.l)
        stack.push_back(inner);
    std::reverse(stack.begin() + size, stack.end());
  };
  push_inner(loops.getRoot());
  while (!stack.empty()) {
    const Loop *l = stack.pop_back_val();
    push_inner(*l);
    const BlockSet &members = getBlocks(*l, cache);
    Block *header = l->getHeader();
    DenseSet<const Value *> outer = carried_in.lookup(l->parent);
    carried_in[l] = outer;
    BlockEdge *entry = nullptr;
    unsigned num_entries = 0;
    for (const Block *member : members)
      for (BlockEdge *edge : member->ins)
        if (!members.count(edge->source)) {
          entry = edge;
          ++num_entries;
        }
    if (num_entries != 1 || entry->dest != header)
      continue;
    double entry_weight = getWeight(frequencies, *entry->source);
    if (getWeight(frequencies, *header) <= entry_weight)
      continue;
    SmallVector<Value *, 16> live_through;
    for (Value *v : live.getLiveIn(*header))
      if (v->type.isRegister())
        live_through.push_back(v);
    RegUnits clobbered;
    for (const Block *member : members)
      for (const Operation *op : member->operations)
        if (op->hasTrait(Trait::Clobbers))
          clobbered |= getClobberedUnits(*op);
    loop_clobbers[l] = clobbered;
    // The loop around l, if it passed the checks above and so carries values.
    auto around = loop_clobbers.find(l->parent);
    const BlockSet *enclosing = around != loop_clobbers.end() ? &getBlocks(*l->parent, cache) : nullptr;

    struct Candidate {
      double weight;
      unsigned order;
      Value *v;
      bool recipe;
    };
    SmallVector<Candidate, 8> candidates;
    for (Value *v : live_through) {
      if (outer.count(v) || isArbitrary(v))
        continue;
      bool recipe = is_rematerializable(*v);
      unsigned reg_class = target.getCopyClass(*v);
      if (reg_class == no_class)
        continue;
      // Allocation keeps the constants of a loop in registers that its calls
      // leave already. A copy made on the way in would get one they clobber
      // and be recreated on every round.
      const RegUnits &class_units = getClassUnits(reg_class);
      if (recipe && class_units.intersects(clobbered))
        continue;
      // An inner loop leaves a load from the constant pool in front of the
      // loop around it there, unless that loop clobbers its class: entering
      // the inner loop would repeat the load on every round of the outer one.
      const Operation *def = v->getDefiningOperation();
      if (recipe && enclosing && def && !enclosing->count(def->parent) && target.isConstantPoolLoad(*def) &&
          !class_units.intersects(around->second))
        continue;
      double weight = 0;
      for (Operand *use : getReads(*v, members))
        // A read in a fixed register of a value with a recipe gets a copy or
        // a definition of its own either way.
        if (!recipe || !isFixed(*use))
          weight += getWeight(frequencies, *use->getReaderBlock());
      if (weight > entry_weight)
        candidates.push_back({weight, order.lookup(v), v, recipe});
    }
    sort(candidates, [](const Candidate &a, const Candidate &b) {
      return a.weight != b.weight ? a.weight > b.weight : a.order < b.order;
    });
    // The room of a loop is the size of the bank less the demand of what the
    // loop computes itself: its peak less the values living through it, of
    // which those that a loop around it carries keep their registers.
    for (unsigned bank = 0, e = banks.size(); bank != e; ++bank) {
      auto in_bank = [&](const Value *v) { return banks[bank].domain(v->type) != 0; };
      int through = count_if(live_through, in_bank);
      int peak = 0;
      for (const Block *member : members)
        peak = std::max(peak, int(pressure.blocks[member->number][bank]));
      int room = int(banks[bank].getCapacity()) - (peak - through);
      for (const Value *v : live_through)
        room -= in_bank(v) && outer.count(v);
      for (const Candidate &c : candidates) {
        if (!in_bank(c.v))
          continue;
        if (room <= 0) {
          if (c.recipe)
            left_out.push_back({l, c.v, c.recipe, entry});
          continue;
        }
        chosen.push_back({l, c.v, c.recipe, entry});
        carried_in[l].insert(c.v);
        --room;
      }
    }
  }

  MapVector<Value *, SmallVector<const Loop *, 2>> by_value;
  for (const Choice &c : chosen) {
    if (c.recipe)
      rebuild(*c.v, getBlocks(*c.l, cache), *c.entry, target);
    else
      by_value[c.v].push_back(c.l);
  }
  for (auto &[v, value_loops] : by_value)
    splitAtHeaders(*v, value_loops, target, cache, carried);
  bool folded = false;
  for (const Choice &c : left_out)
    folded |= foldReads(*c.v, getBlocks(*c.l, cache), target);
  return !chosen.empty() || folded;
}
} // namespace lamvil::mir
