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

#include "Machine/IdMap.h"
#include "Machine/RegAllocParts.h"
#include <deque>

namespace lamvil::mir {
namespace {
// Finds the definition of one variable that reaches a block, where every
// definition is written before the first read: a new block argument where a
// block has none, which goes again if its edges all pass one value. Only the
// blocks between the reads and the definitions are looked at.
class Reconstruction {
  const Value &variable;
  Constraint type;
  DenseMap<Block *, Value *> values;
  std::deque<Value *> pending, trivial;
  // The arguments made that are still there.
  DenseSet<Value *> made;
  DenseMap<Value *, Value *> replacements;

  Value *canonical(Value *v);
  Value *readLocal(Block &b);
  void fill(Value &argument);
  void simplify(Value &argument);

public:
  // Type is that of the arguments made.
  Reconstruction(const Value &variable, Constraint type) : variable(variable), type(type) {}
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
  b.getFunction().addTwin(argument, variable);
  for (BlockEdge *edge : b.ins)
    while (edge->operands.size() < b.arguments.size())
      edge->addOperand();
  // Known before the predecessors are read, which may lead back here.
  known = &argument;
  pending.push_back(&argument);
  return &argument;
}

void Reconstruction::fill(Value &argument) {
  for (BlockEdge *edge : cast<Block>(argument.owner)->ins)
    edge->operands[argument.number]->set(readLocal(*edge->source));
  made.insert(&argument);
  trivial.push_back(&argument);
}

// Replace argument by the one value its edges pass besides itself, if that is
// so. The arguments it feeds may then be passed one value as well.
void Reconstruction::simplify(Value &argument) {
  if (!made.contains(&argument))
    return;
  Value *same = nullptr;
  for (BlockEdge *edge : cast<Block>(argument.owner)->ins) {
    Value *v = edge->operands[argument.number]->get();
    if (v == &argument || v == same)
      continue;
    if (same)
      return;
    same = v;
  }
  if (!same)
    return;
  for (Operand &use : argument.uses())
    if (BlockEdge *edge = use.getEdge())
      if (Value *user = edge->dest->arguments[use.number]; user != &argument && made.contains(user))
        trivial.push_back(user);
  argument.replaceAllUsesWith(*same);
  removeBlockArgument(argument);
  replacements[&argument] = same;
  made.erase(&argument);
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

// The reads of v inside l, those of edges out of it included.
static SmallVector<Operand *, 8> getReads(const Value &v, const LoopTree &loops, const Loop &l) {
  SmallVector<Operand *, 8> reads;
  for (Operand &use : v.uses())
    if (loops.contains(l, *use.getReaderBlock()))
      reads.push_back(&use);
  return reads;
}

// Whether the read wants one particular register.
static bool isFixed(const Operand &use) {
  if (BlockEdge *edge = use.getEdge())
    return edge->dest->arguments[use.number]->type.kind == Constraint::FixedReg;
  return use.c.kind == Constraint::FixedReg;
}

// Have l read a copy of the definition of v made on the way in.
static void rebuild(Value &v, const LoopTree &loops, const Loop &l, BlockEdge &entry, RegAllocTarget &target) {
  Value &clone = target.rematerialize(*entry.source->getTerminator(), v);
  entry.source->getFunction().addTwin(clone, v);
  for (Operand *use : getReads(v, loops, l))
    use->set(&clone);
  if (!v.hasUses())
    removeOperation(*v.getDefiningOperation());
}

// Give v a new definition at the header of each of carriers and let every read
// take the nearest definition: after a loop its argument carries on where the
// loop is left, joined with the value by a new argument where a path around
// the loop meets it.
static void splitAtHeaders(Value &v, const LoopTree &loops, ArrayRef<const Loop *> carriers, RegAllocTarget &target,
                           MapVector<Value *, CarriedValue> &carried) {
  unsigned reg_class = target.getCopyClass(v);
  assert(reg_class != no_class);
  Constraint type = target.getStandInType(v, reg_class);
  SmallVector<Operand *, 16> uses;
  for (Operand &use : v.uses())
    uses.push_back(&use);
  Reconstruction ssa(v, type);
  ssa.write(*v.getBlock(), v);
  SmallVector<std::pair<const Loop *, Value *>, 4> arguments;
  for (const Loop *l : carriers) {
    Block &header = *l->getHeader();
    Value &argument = header.addArgument(type);
    header.getFunction().addTwin(argument, v);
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
    Value *entering = nullptr;
    for (BlockEdge *edge : cast<Block>(argument->owner)->ins) {
      Value &incoming = ssa.read(*edge->source);
      edge->operands[argument->number]->set(&incoming);
      if (&incoming != argument && !loops.contains(*l, *edge->source))
        entering = &incoming;
    }
    assert(entering && "nothing enters the loop");
    carried[argument] = {entering, l};
  }
}

// Read v from memory in each instruction of l that reads it and has a memory
// form for it; whether any did.
static bool foldReads(Value &v, const LoopTree &loops, const Loop &l, RegAllocTarget &target) {
  SmallVector<Operand *, 8> uses;
  for (Operand &use : v.uses())
    uses.push_back(&use);
  bool folded = false;
  for (Operand *use : uses) {
    Operation *reader = use->getOperation();
    if (!reader || use->get() != &v || !loops.contains(l, *reader->parent))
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
  if (loops.getNumLoops() == 1)
    return false;
  ArrayRef<PressureBank> banks = pressure.banks;
  IdMap<unsigned> order(f.getNumValueIds());
  unsigned num_ordered = 0;
  for (const Block *b : f.blocks) {
    for (const Value *argument : b->arguments)
      order[argument] = num_ordered++;
    for (const Operation *op : b->operations)
      for (const Value *result : op->results)
        order[result] = num_ordered++;
  }

  struct Choice {
    const Loop *l;
    Value *v;
    bool recipe;
    BlockEdge *entry;
  };
  SmallVector<Choice, 8> chosen, left_out;
  // The values that each loop or a loop around it carries.
  DenseMap<const Loop *, DenseSet<const Value *>> carried_in;
  DenseMap<const Loop *, RegUnits> loop_clobbers;
  // How often a loop reads each value that is live into it, in fixed registers and otherwise.
  struct Reads {
    double fixed = 0, other = 0;
  };
  IdMap<Reads> reads(f.getNumValueIds());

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
    ArrayRef<Block *> members = loops.getBlocks(*l);
    Block *header = l->getHeader();
    DenseSet<const Value *> outer = carried_in.lookup(l->parent);
    carried_in[l] = outer;
    BlockEdge *entry = nullptr;
    unsigned num_entries = 0;
    for (const Block *member : members)
      for (BlockEdge *edge : member->ins)
        if (!loops.contains(*l, *edge->source)) {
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
        live_through.push_back(v), reads[v] = {};
    for (const Block *member : members) {
      const double member_weight = getWeight(frequencies, *member);
      auto add = [&](const Operand *use) {
        if (const Value *v = use->get()) {
          Reads &r = reads[v];
          (isFixed(*use) ? r.fixed : r.other) += member_weight;
        }
      };
      for (const Operation *op : member->operations)
        for (const Operand *use : op->operands)
          add(use);
      for (const BlockEdge *edge : member->outs)
        for (const Operand *use : edge->operands)
          add(use);
    }
    RegUnits clobbered;
    for (const Block *member : members)
      for (const Operation *op : member->operations)
        if (op->hasTrait(Trait::Clobbers))
          clobbered |= getClobberedUnits(*op);
    loop_clobbers[l] = clobbered;
    // The loop around l, if it passed the checks above and so carries values.
    auto around = loop_clobbers.find(l->parent);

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
      if (recipe && around != loop_clobbers.end() && def && !loops.contains(*l->parent, *def->parent) &&
          target.isConstantPoolLoad(*def) && !class_units.intersects(around->second))
        continue;
      // A read in a fixed register of a value with a recipe gets a copy or
      // a definition of its own either way.
      const double weight = reads[v].other + (recipe ? 0 : reads[v].fixed);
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
      rebuild(*c.v, loops, *c.l, *c.entry, target);
    else
      by_value[c.v].push_back(c.l);
  }
  for (auto &[v, value_loops] : by_value)
    splitAtHeaders(*v, loops, value_loops, target, carried);
  bool folded = false;
  for (const Choice &c : left_out)
    folded |= foldReads(*c.v, loops, *c.l, target);
  return !chosen.empty() || folded;
}
} // namespace lamvil::mir
