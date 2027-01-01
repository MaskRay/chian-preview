//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Instruction scheduling: order the operations within each block.
//
// The order aims at low register pressure. It is libfirm's "normal" scheduler:
// evaluate an expression tree by computing the operand that needs the most
// registers first, and it needs as few registers as possible (Sethi-Ullman).
// Extra rules read the old value of a loop-carried block argument before its
// next value is computed, and keep chains of flags together.
//
// Afterwards no unspillable register such as EFLAGS is written while one of
// its values is live. Where reordering cannot achieve that, the value is
// computed again in front of its reader, by a hook of the target where it has
// something cheaper than a copy of the producer.
//
//===----------------------------------------------------------------------===//

#include "Machine/IdMap.h"
#include "Machine/Passes.h"
#include <numeric>
#include <set>

namespace lamvil::mir {
namespace {
// Registers of each of which at most one value may be live: the allocator
// cannot save an unspillable one, and does not assign the others.
class RegisterSet {
  SmallVector<PhysReg, 2> list;
  RegUnits units;

public:
  RegisterSet(ArrayRef<PhysReg> regs) : list(regs.begin(), regs.end()) {
    for (PhysReg reg : list)
      units |= getUnits(reg);
  }
  ArrayRef<PhysReg> members() const { return list; }
  bool empty() const { return list.empty(); }

  // Whether a value of this type is in one of the registers.
  bool holds(const Constraint &type) const {
    return type.kind == Constraint::FixedReg && getUnits(type.reg).intersects(units);
  }
  // The members that share a unit with other, one bit each.
  unsigned overlapping(const RegUnits &other) const {
    unsigned mask = 0;
    for (unsigned i = 0, e = list.size(); i != e; ++i)
      if (getUnits(list[i]).intersects(other))
        mask |= 1u << i;
    return mask;
  }
  unsigned defined(const Operation &op) const {
    RegUnits defined;
    for (const Value *r : op.results)
      if (r->type.kind == Constraint::FixedReg)
        defined |= getUnits(r->type.reg);
    return overlapping(defined);
  }
  unsigned clobbered(const Operation &op) const { return overlapping(getClobberedUnits(op)); }
};

// Where the operations of the block last looked at are in it.
class Positions {
  IdMap<unsigned> index;

public:
  explicit Positions(const MIFunction &f) : index(f.getNumOperationIds()) {}
  void setBlock(const Block &b) {
    for (unsigned i = 0, e = b.operations.size(); i != e; ++i)
      index[b.operations[i]] = i;
  }
  void set(const Operation &op, unsigned i) { index[&op] = i; }
  unsigned operator[](const Operation &op) const { return index.lookup(&op); }
};
} // namespace

static std::string describeFailure(const Block &b, const std::string &message) {
  return "cannot schedule block " + std::to_string(b.number) + ": " + message;
}

[[noreturn]] static void fail(const Block &b, const std::string &message) {
  unreachable(describeFailure(b, message).c_str());
}

static std::string describe(const Operation &op) { return op.name->name + (" #" + std::to_string(op.id)); }

// The terminator of b, which need not be in last place yet.
static Operation &terminator(const Block &b) {
  for (Operation *op : reverse(b.operations))
    if (op->hasTrait(Trait::Terminator))
      return *op;
  fail(b, "a block with edges has no terminator");
}

// The operation that reads Use: an edge is read by the terminator.
static Operation &reader(const Operand &use) {
  if (Operation *op = use.getOperation())
    return *op;
  return terminator(*use.getEdge()->source);
}

static unsigned indexOf(const Block &b, const Operation &op) { return find(b.operations, &op) - b.operations.begin(); }

static void moveWithin(Block &b, unsigned from, unsigned to) {
  Operation *op = b.operations[from];
  b.operations.erase(from);
  b.operations.insert(b.getFunction().alloc, to, op);
}

// Where in b the results of op are read; with in_set, only those that are in a
// register of set, or only those that are not.
static SmallVector<unsigned, 8> usePositions(const Block &b, const Operation &op, const Positions &index,
                                             const RegisterSet &set, std::optional<bool> in_set) {
  SmallVector<unsigned, 8> result;
  for (const Value *r : op.results) {
    if (in_set && set.holds(r->type) != *in_set)
      continue;
    for (Operand &use : r->uses()) {
      Operation &user = reader(use);
      if (user.parent == &b)
        result.push_back(index[user]);
    }
  }
  return result;
}

// Move an operation down, behind after, if nothing in between reads it.
static bool moveAfter(Block &b, unsigned index, unsigned after, const Positions &pos, const RegisterSet &set) {
  Operation *op = b.operations[index];
  if (op->hasTrait(Trait::Terminator) || b.operations[after]->hasTrait(Trait::Terminator))
    return false;
  for (unsigned use : usePositions(b, *op, pos, set, std::nullopt))
    if (use <= after)
      return false;
  moveWithin(b, index, after);
  return true;
}

// Move an operation up, in front of before, if what it reads is there.
static bool moveEarlier(Block &b, unsigned index, unsigned before, const Positions &pos) {
  Operation *op = b.operations[index];
  if (op->hasTrait(Trait::Terminator))
    return false;
  for (Operand *o : op->operands) {
    Operation *def = o->get()->getDefiningOperation();
    if (def && def->parent == &b && pos[*def] >= before)
      return false;
  }
  moveWithin(b, index, before);
  return true;
}

// Move the operations at the ascending readers down, in front of before, if nothing in between reads them.
static bool delayReaders(Block &b, ArrayRef<unsigned> readers, unsigned before, const Positions &pos,
                         const RegisterSet &set) {
  for (unsigned index : readers) {
    const Operation &op = *b.operations[index];
    if (set.defined(op) || set.clobbered(op) || op.hasTrait(Trait::Terminator))
      return false;
    for (unsigned use : usePositions(b, op, pos, set, std::nullopt))
      if (use < before && !is_contained(readers, use))
        return false;
  }
  for (unsigned i = readers.size(); i--;)
    moveWithin(b, readers[i], --before);
  return true;
}

// Move the writes of a register of set out of the live ranges of its values.
// The dependencies of the scheduler are those of SSA values; a definition of a
// physical register also must not come before the last use of the value
// before it.
static void fixRanges(Block &b, const RegisterSet &set, Positions &pos) {
  if (set.empty())
    return;
  std::set<std::vector<Operation *>> seen_orders;
  bool moved = true;
  while (moved) {
    moved = false;
    pos.setBlock(b);
    for (unsigned index = 0, e = b.operations.size(); index != e && !moved; ++index) {
      Operation &op = *b.operations[index];
      unsigned fixed = set.defined(op);
      if (!fixed)
        continue;
      SmallVector<unsigned, 8> users = usePositions(b, op, pos, set, true);
      if (users.empty())
        continue;
      unsigned first_use = *min_element(users), last_use = *max_element(users);
      unsigned clobber = index + 1;
      while (clobber < last_use && !(set.clobbered(*b.operations[clobber]) & fixed))
        ++clobber;
      if (clobber >= last_use)
        continue;
      // Preferably the definition goes right in front of its first use, which
      // also works where that is the terminator.
      if (clobber < first_use && !op.hasTrait(Trait::Terminator) &&
          none_of(usePositions(b, op, pos, set, false), [&](unsigned use) { return use < first_use; })) {
        moveWithin(b, index, first_use - 1);
        moved = true;
        break;
      }
      // Where another result keeps the definition in its place, the clobber
      // waits until the value is dead.
      moved = moveAfter(b, clobber, last_use, pos, set);
      if (moved)
        break;
      // Two live values can also be put in a row by reading the older one
      // before the newer one is defined.
      sort(users);
      const unsigned *use = find_if(users, [&](unsigned u) { return u > clobber; });
      if (use != users.end())
        moved = moveEarlier(b, *use, clobber, pos) || delayReaders(b, {users.begin(), use}, *use, pos, set);
    }
    // The moves of one value may undo those of another.
    if (moved && !seen_orders.insert(std::vector<Operation *>(b.operations.begin(), b.operations.end())).second)
      break;
  }
}

// Whether op can be computed again where the flags it reads, if any, are
// still there: it has no effect, no state, and properties that are plain.
static bool isRepeatableLink(const Operation &op) {
  if (op.hasTrait(Trait::Terminator | Trait::Keep | Trait::Clobbers))
    return false;
  ArrayRef<PropertyField> fields = op.name->fields;
  for (unsigned i = 0, e = fields.size(); i != e; ++i) {
    const Property &p = op.props[i];
    switch (fields[i].kind) {
    case PropertyKind::Int:
    case PropertyKind::ConditionCode:
    case PropertyKind::Clobbers:
      break;
    case PropertyKind::IntOrConstantAddress:
      if (p.is_address && p.address.address.table_block)
        return false;
      break;
    case PropertyKind::ConstantAddress:
    case PropertyKind::Address:
    case PropertyKind::RegClass:
      return false;
    }
  }
  return none_of(op.operands, [](const Operand *o) { return !o->get() || o->get()->type.isState(); }) &&
         none_of(op.results, [](const Value *r) { return r->type.isState(); });
}

// Whether the definition of result can be repeated for its flags. Its other
// results may be live on the original.
static bool isRepeatable(const Value &result, const RegisterSet &set) {
  const Operation *op = result.getDefiningOperation();
  return op && isRepeatableLink(*op) &&
         all_of(op->results, [&](const Value *r) { return r == &result || !set.holds(r->type); });
}

// Whether that takes no other operation: flag inputs would need a repair of the
// copy in turn.
static bool isClonableDefinition(const Value &result, const RegisterSet &set) {
  return isRepeatable(result, set) &&
         none_of(result.getDefiningOperation()->operands, [&](const Operand *o) { return set.holds(o->get()->type); });
}

static Operation &cloneBefore(const Operation &op, Operation &before) {
  Operation &clone = op.getFunction().cloneOperation(op);
  insertBefore(before, clone);
  return clone;
}

namespace {
// Computes the flags again where a write of the register falls between a
// value and one of its readers.
class FlagRepair {
  MIFunction &f;
  const RegisterSet &set;
  const ScheduleOptions &options;
  Positions &pos;
  const DomTree &dt;
  // Producers and their copies; those nothing reads any more go.
  MapVector<Operation *, Value *> cleanup;
  // Readers that reach the start of their block with the producer in its
  // only predecessor.
  SmallVector<std::pair<Block *, SmallVector<Operand *, 8>>, 2> deferred;
  // The first value that could not be computed again.
  std::string problem;

  bool inputsAvailable(const Operation &op, const Block &b, unsigned index) const;
  void restore(ArrayRef<Operand *> uses, Block &b, Operation *after);
  void repair(Block &b, PhysReg reg);

public:
  FlagRepair(MIFunction &f, const DomTree &dt, const RegisterSet &set, const ScheduleOptions &options, Positions &pos)
      : f(f), set(set), options(options), pos(pos), dt(dt) {}
  // Return what could not be repaired, if anything.
  std::string run();
};
} // namespace

bool FlagRepair::inputsAvailable(const Operation &op, const Block &b, unsigned index) const {
  for (Operand *o : op.operands) {
    Value *v = o->get();
    Operation *def = v->getDefiningOperation();
    if (def && def->parent == &b) {
      if (indexOf(b, *def) >= index)
        return false;
      continue;
    }
    if (!dt.dominates(v->getBlock(), &b))
      return false;
  }
  return true;
}

// Whether v is defined in the source of the only edge into b, which is
// another block.
static bool isFromOnlyPredecessor(const Value &v, const Block &b) {
  const Operation *def = v.getDefiningOperation();
  if (b.ins.size() != 1 || !def)
    return false;
  const Block *source = b.ins[0]->source;
  return source != &b && def->parent == source;
}

static bool writesUnits(const Operation &op, const RegUnits &units, const RegisterSet &set) {
  if (getClobberedUnits(op).intersects(units))
    return true;
  return any_of(op.results,
                [&](const Value *r) { return set.holds(r->type) && getUnits(r->type.reg).intersects(units); });
}

// Whether the unspillable v may stay live into B: defined in the source of
// the only edge into b, with nothing behind it there and nothing in b before
// its last use that writes the register.
static bool survivesEdge(const Value &v, const Block &b, const RegisterSet &set) {
  if (!isFromOnlyPredecessor(v, b))
    return false;
  const Operation &producer = *v.getDefiningOperation();
  const RegUnits &units = getUnits(v.type.reg);
  const Block &source = *producer.parent;
  if (any_of(v.uses(), [](const Operand &use) { return !use.getOperation(); }))
    return false;
  unsigned last_use = 0;
  bool used = false;
  for (unsigned i = 0, e = b.operations.size(); i != e; ++i)
    if (any_of(b.operations[i]->operands, [&](const Operand *o) { return o->get() == &v; })) {
      last_use = i;
      used = true;
    }
  if (!used)
    return false;
  for (unsigned i = indexOf(source, producer) + 1, e = source.operations.size(); i != e; ++i)
    if (writesUnits(*source.operations[i], units, set))
      return false;
  for (unsigned i = 0; i != last_use; ++i)
    if (writesUnits(*b.operations[i], units, set))
      return false;
  return true;
}

// Give uses, which read one value, that value again behind after, the write
// that destroys it, or at the start of b.
void FlagRepair::restore(ArrayRef<Operand *> uses, Block &b, Operation *after) {
  Value *result = uses[0]->get();
  auto fail = [&](const std::string &reason) {
    if (problem.empty())
      problem = describeFailure(b, "cannot restore " + describe(*result->getDefiningOperation()) + " for " +
                                       describe(*uses[0]->getOperation()) + " after " +
                                       (after ? describe(*after) : "block entry") + ": " + reason);
  };
  if (after && after->hasTrait(Trait::Terminator))
    return fail("clobber at terminator");

  // Move the producer behind the write, unless it reads the flags itself.
  auto try_move = [&] {
    Operation &op = *result->getDefiningOperation();
    if (op.parent != &b || !after || op.hasTrait(Trait::Terminator) ||
        any_of(op.operands, [&](const Operand *o) { return o->get() && set.holds(o->get()->type); }))
      return false;
    pos.setBlock(b);
    unsigned index = pos[op], after_index = pos[*after];
    return index < after_index && moveAfter(b, index, after_index, pos, set);
  };
  if (try_move())
    return;
  auto restoration_index = [&] { return after ? indexOf(b, *after) + 1 : 0; };
  auto redirect = [&](Value &fresh) {
    for (Operand *use : uses)
      use->set(&fresh);
  };
  const RegUnits &required = getUnits(result->type.reg);
  auto is_required = [&](const Value &v) {
    return v.type.kind == Constraint::FixedReg && getUnits(v.type.reg).intersects(required);
  };
  if (options.recompute) {
    unsigned index = restoration_index();
    Operation &original = *result->getDefiningOperation();
    // A replacement defines one register of the set.
    if (count_if(original.results, [&](const Value *r) { return set.holds(r->type); }) == 1) {
      if (Operation *cheaper = options.recompute(original, *b.operations[index])) {
        Value &replacement = *cheaper->results[0];
        if (is_required(replacement) && isRepeatable(replacement, set) &&
            inputsAvailable(*cheaper, b, indexOf(b, *cheaper))) {
          redirect(replacement);
          cleanup[&original] = result;
          cleanup[cheaper] = &replacement;
          return;
        }
        // A test of a result may be unavailable where repeating the original
        // operands works.
        removeOperation(*cheaper);
      }
    }
  }
  if (!isClonableDefinition(*result, set)) {
    Value *replacement = options.prepare ? options.prepare(*result) : nullptr;
    if (!replacement)
      return fail("clobber requires an unsupported rematerialization");
    result = replacement;
    if (!is_required(*result))
      return fail("rematerialization hook returned the wrong register family");
    if (any_of(uses, [&](const Operand *use) { return use->get() != result; }))
      return fail("rematerialization hook did not redirect existing uses");
    if (!isClonableDefinition(*result, set))
      return fail("rematerialization hook returned a nonrepeatable producer");
    if (try_move())
      return;
  }
  unsigned index = restoration_index();
  Operation &producer = *result->getDefiningOperation();
  if (!inputsAvailable(producer, b, index))
    return fail("producer operands do not dominate the restoration point");
  Operation &clone = cloneBefore(producer, *b.operations[index]);
  Value &clone_result = *clone.results[result->number];
  cleanup[&producer] = result;
  cleanup[&clone] = &clone_result;
  redirect(clone_result);
}

// Walk b from its end, restoring the value of reg at each write that falls
// between it and readers below. Insertions go behind the cursor and read no
// flags. A hook may replace an earlier producer, so the cursor follows the
// identity of the current operation.
void FlagRepair::repair(Block &b, PhysReg reg) {
  const RegUnits &units = getUnits(reg);
  SmallVector<Operand *, 8> pending;
  for (int index = int(b.operations.size()) - 1; index >= 0;) {
    Operation &op = *b.operations[index];
    if (!pending.empty()) {
      if (pending[0]->get()->getDefiningOperation() == &op) {
        pending.clear();
      } else if (getClobberedUnits(op).intersects(units)) {
        restore(pending, b, &op);
        pending.clear();
      }
    }
    SmallVector<Operand *, 2> inputs;
    for (Operand *o : op.operands)
      if (o->get() && o->get()->type.kind == Constraint::FixedReg && getUnits(o->get()->type.reg).intersects(units))
        inputs.push_back(o);
    if (!inputs.empty()) {
      Value *v = inputs[0]->get();
      if (!v->getDefiningOperation())
        fail(b, "a block argument uses an unspillable register");
      if (any_of(inputs, [&](const Operand *o) { return o->get() != v; }))
        fail(b, describe(op) + " requires different values of " + f.register_names[reg]);
      if (!pending.empty() && pending[0]->get() != v) {
        restore(pending, b, &op);
        pending.clear();
      }
      append_range(pending, inputs);
    }
    index = int(indexOf(b, op)) - 1;
  }
  if (pending.empty())
    return;
  if (isFromOnlyPredecessor(*pending[0]->get(), b))
    deferred.push_back({&b, std::move(pending)});
  else
    restore(pending, b, nullptr);
}

std::string FlagRepair::run() {
  for (Block *b : f.blocks)
    for (PhysReg reg : set.members())
      repair(*b, reg);
  // Keep each deferred group reading the flags of the predecessor where they
  // survive the edge.
  for (auto &[b, pending] : deferred)
    if (!survivesEdge(*pending[0]->get(), *b, set))
      restore(pending, *b, nullptr);
  for (bool changed = true; changed;) {
    changed = false;
    SmallVector<Value *, 8> results;
    for (auto &entry : cleanup)
      results.push_back(entry.second);
    for (Value *result : results) {
      Operation *op = result->getDefiningOperation();
      // A hook may have replaced the producer.
      if (!op->parent) {
        cleanup.erase(op);
        continue;
      }
      if (any_of(op->results, [](const Value *r) { return r->hasUses(); }) || !isRepeatable(*result, set))
        continue;
      cleanup.erase(op);
      // What computed its flag inputs may have no other reader.
      for (Operand *o : op->operands)
        if (set.holds(o->get()->type) && o->get()->getDefiningOperation())
          cleanup.insert({o->get()->getDefiningOperation(), o->get()});
      removeOperation(*op);
      changed = true;
    }
  }
  return problem;
}

namespace {
// The order of the block looked at. Its operations go by their place in it when
// the scheduler starts.
class BlockScheduler {
  Temp &temp;
  Block *b = nullptr;
  const RegisterSet &set;
  Positions &pos;
  Vec<Operation *> operations;
  // What each operation waits for, in the order to compute it. Lists beyond
  // the operations of the block are left from others.
  std::vector<SmallVector<unsigned, 4>> before;
  // Per operation, the registers needed to compute it.
  Vec<unsigned> need;
  Vec<unsigned> roots, order;
  // The operations that a walk has met.
  BitVector seen;
  // The same of values, for addLoopCarriedOrder().
  IdSet seen_values;

  // Whether v takes an allocatable register while it lives.
  bool holdsRegister(const Value &v) const { return !v.type.isState() && !set.holds(v.type); }
  // Whether op is null or not of the block.
  bool isOutside(const Operation *op) const { return !op || op->parent != b; }
  void findLocalDefinitions(const Operation &op, SmallVectorImpl<unsigned> &result) const;
  unsigned registerNeed(const Operation &op) const;
  void orderDefinitions(unsigned op);
  bool reaches(unsigned op, unsigned target);
  SmallVector<unsigned, 4> readers(const Value &v) const;
  bool readsFirst(unsigned reader, unsigned definition);
  void putFirst(const Value &old, unsigned definition);
  void addTiedChainOrder(unsigned definition, const Value &argument);
  void addLoopCarriedOrder();
  Operation *flagInput(const Operation &op) const;
  void addFlagChainOrder();
  void addPostOrder(unsigned root);

public:
  BlockScheduler(const RegisterSet &set, Positions &pos, Temp &temp) : temp(temp), set(set), pos(pos) {}
  void run(Block &current);
};
} // namespace

// The operations of the block whose results op reads. The terminator also
// reads what its block passes along its edges: those have to exist when it
// branches.
void BlockScheduler::findLocalDefinitions(const Operation &op, SmallVectorImpl<unsigned> &result) const {
  result.clear();
  auto add = [&](ArrayRef<Operand *> operands) {
    for (Operand *o : operands) {
      Operation *def = o->get() ? o->get()->getDefiningOperation() : nullptr;
      if (!isOutside(def) && def != &op && !is_contained(result, pos[*def]))
        result.push_back(pos[*def]);
    }
  };
  add(op.operands);
  if (op.hasTrait(Trait::Terminator))
    for (BlockEdge *edge : b->outs)
      add(edge->operands);
}

// The registers needed to compute op with its operands of the block, by
// Sethi-Ullman: with the operands in descending order of their needs, the
// i-th is computed while i earlier results wait. Operands from other blocks
// are there already and count one. On a graph this is an estimate.
unsigned BlockScheduler::registerNeed(const Operation &op) const {
  SmallVector<unsigned, 8> costs;
  SmallVector<const Value *, 8> seen;
  for (Operand *o : op.operands) {
    const Value *v = o->get();
    if (!v || !holdsRegister(*v) || is_contained(seen, v))
      continue;
    seen.push_back(v);
    Operation *def = v->getDefiningOperation();
    costs.push_back(isOutside(def) || def == &op ? 1 : need[pos[*def]]);
  }
  sort(costs, std::greater<unsigned>());
  unsigned result = 0;
  for (unsigned i = 0, e = costs.size(); i != e; ++i)
    result = std::max(result, costs[i] + i);
  if (any_of(op.results, [&](const Value *r) { return holdsRegister(*r); }))
    result = std::max(result, 1u);
  return result;
}

// Whether op has to come behind target already.
bool BlockScheduler::reaches(unsigned op, unsigned target) {
  seen.assign(operations.size());
  SmallVector<unsigned, 16> stack(before[op].begin(), before[op].end());
  while (!stack.empty()) {
    unsigned current = stack.pop_back_val();
    if (current == target)
      return true;
    if (!seen.test(current)) {
      seen.set(current);
      append_range(stack, before[current]);
    }
  }
  return false;
}

// The operations of the block that read v, by their place in it: a use list
// holds the order its uses were made in, which says nothing.
SmallVector<unsigned, 4> BlockScheduler::readers(const Value &v) const {
  SmallVector<unsigned, 4> result;
  for (Operand &use : v.uses())
    if (!isOutside(use.getOperation()))
      result.push_back(pos[*use.getOperation()]);
  sort(result);
  result.erase(std::unique(result.begin(), result.end()), result.end());
  return result;
}

// Whether reader of an old value may go in front of definition of the new.
bool BlockScheduler::readsFirst(unsigned reader, unsigned definition) {
  return reader != definition && !operations[reader]->hasTrait(Trait::Terminator) &&
         !is_contained(before[definition], reader) && !reaches(reader, definition);
}

// Put the readers of old in front of definition, which computes its next
// value, where that makes no cycle.
void BlockScheduler::putFirst(const Value &old, unsigned definition) {
  for (unsigned reader : readers(old))
    if (readsFirst(reader, definition))
      before[definition].insert(before[definition].begin(), reader);
}

// The value that the result of op overwrites in place: the first operand
// that is tied to a result.
static Value *tiedInput(const Operation &op) {
  for (Operand *o : op.operands)
    if (o->c.kind == Constraint::RegClass && o->c.tied_to >= 0)
      return o->get();
  return nullptr;
}

// The next value of argument comes out of a chain of two-address operations,
// each overwriting the result of the one before. Where another operation
// reads the input of a link and overwrites it as well, it goes before the
// link: behind it, the input lives on, the link takes a copy, and the chain
// moves to another register. at most 64 links are followed.
void BlockScheduler::addTiedChainOrder(unsigned definition, const Value &argument) {
  unsigned link = definition;
  for (unsigned i = 0; i != 64; ++i) {
    Value *v = tiedInput(*operations[link]);
    if (!v || v == &argument)
      return;
    for (unsigned reader : readers(*v))
      if (tiedInput(*operations[reader]) == v && readsFirst(reader, link))
        before[link].insert(before[link].begin(), reader);
    Operation *def = v->getDefiningOperation();
    if (isOutside(def))
      return;
    link = pos[*def];
  }
}

// Read the old value of a block argument before computing its next one. A
// block that passes the next value of argument `a` back along an edge while
// operations still read `a` holds both at once, in two registers, and the
// edge needs a copy. Critical edge splitting leaves the operands of a split
// edge on the edge out of its new block, so the edges of a successor that
// only this block reaches count as well.
void BlockScheduler::addLoopCarriedOrder() {
  SmallVector<BlockEdge *, 4> edges(b->outs.begin(), b->outs.end());
  for (BlockEdge *edge : b->outs)
    if (edge->dest->ins.size() == 1 && edge->dest != b)
      append_range(edges, edge->dest->outs);
  for (BlockEdge *edge : edges)
    for (Operand *o : edge->operands) {
      Operation *definition = o->get()->getDefiningOperation();
      if (isOutside(definition))
        continue;
      const Value &argument = *edge->dest->arguments[o->number];
      putFirst(argument, pos[*definition]);
      addTiedChainOrder(pos[*definition], argument);
    }

  // An update may reach the argument it reads through several joins: follow
  // the results along edges into arguments, at most 64 values.
  for (Operation *definition : operations) {
    SmallVector<const Value *, 4> arguments;
    for (Operand *o : definition->operands)
      if (o->get() && o->get()->owner == b)
        arguments.push_back(o->get());
    if (arguments.empty())
      continue;
    SmallVector<const Value *, 8> work(definition->results.begin(), definition->results.end());
    seen_values.clear();
    for (const Value *v : work)
      seen_values.insert(v);
    unsigned num_seen = work.size();
    while (!work.empty() && num_seen <= 64) {
      const Value *v = work.pop_back_val();
      for (Operand &use : v->uses()) {
        BlockEdge *edge = use.getEdge();
        if (!edge)
          continue;
        const Value *argument = edge->dest->arguments[use.number];
        if (is_contained(arguments, argument))
          putFirst(*argument, pos[*definition]);
        if (seen_values.insert(argument)) {
          ++num_seen;
          work.push_back(argument);
        }
      }
    }
  }
}

// The operation of the block whose unspillable result op reads.
Operation *BlockScheduler::flagInput(const Operation &op) const {
  for (Operand *o : op.operands) {
    Operation *def = o->get() ? o->get()->getDefiningOperation() : nullptr;
    if (!isOutside(def) && set.holds(o->get()->type))
      return def;
  }
  return nullptr;
}

// Keep a chain of flags together where a link reads them and defines them
// again, as `adc` does: such a link cannot be repeated, so nothing that
// writes the flags may come between the links. A reader of another result of
// a link would reach the link first and start the chain early; it waits for
// the whole chain instead, so that the walk reaches the chain from its end.
void BlockScheduler::addFlagChainOrder() {
  MapVector<Operation *, SmallVector<Operation *, 2>> readers;
  SmallVector<Operation *, 8> carrying;
  for (Operation *op : operations) {
    Operation *producer = flagInput(*op);
    if (!producer)
      continue;
    readers[producer].push_back(op);
    if (any_of(op->results, [&](const Value *r) { return set.holds(r->type); }))
      carrying.push_back(op);
  }
  DenseSet<const Operation *> chained;
  for (Operation *link : carrying) {
    if (chained.count(link))
      continue;
    Operation *head = link;
    while (Operation *producer = flagInput(*head))
      head = producer;
    SmallVector<Operation *, 8> members, work = {head};
    while (!work.empty()) {
      Operation *member = work.pop_back_val();
      if (!chained.insert(member).second)
        continue;
      members.push_back(member);
      auto it = readers.find(member);
      if (it != readers.end())
        append_range(work, it->second);
    }
    SmallVector<Operation *, 4> ends;
    for (Operation *member : members)
      if (!readers.count(member))
        ends.push_back(member);
    for (Operation *member : members)
      for (Value *r : member->results) {
        if (set.holds(r->type))
          continue;
        for (Operand &use : r->uses()) {
          Operation *reader = use.getOperation();
          if (isOutside(reader) || is_contained(members, reader) || reader->hasTrait(Trait::Terminator))
            continue;
          for (Operation *end : ends) {
            SmallVector<unsigned, 4> &list = before[pos[*reader]];
            if (!is_contained(list, pos[*end]) && !reaches(pos[*end], pos[*reader]))
              list.insert(list.begin(), pos[*end]);
          }
        }
      }
  }
}

// Add root and what it waits for to order, each behind what it waits for.
void BlockScheduler::addPostOrder(unsigned root) {
  if (seen.test(root))
    return;
  seen.set(root);
  SmallVector<std::pair<unsigned, unsigned>, 16> stack = {{root, 0}};
  while (!stack.empty()) {
    auto &[op, next] = stack.back();
    if (next == before[op].size()) {
      order.push(temp, op);
      stack.pop_back();
      continue;
    }
    unsigned found = before[op][next++];
    if (!seen.test(found)) {
      seen.set(found);
      stack.push_back({found, 0});
    }
  }
}

// Put what the operation at index reads into the order to compute it in: what
// needs the most registers first.
void BlockScheduler::orderDefinitions(unsigned index) {
  SmallVector<unsigned, 4> &definitions = before[index];
  if (definitions.size() < 2)
    return;
  const Operation &op = *operations[index];
  bool is_call = op.hasTrait(Trait::Call);
  struct Entry {
    unsigned definition;
    // The definition of an unspillable register goes last, right in front of
    // its reader, so that nothing writes the register in between.
    bool is_unspillable;
    // Ties go by the place in the block. For a call, definitions that feed
    // fixed-register operands follow the operand order first, which puts
    // independently computed arguments directly into their registers.
    unsigned tie;
  };
  SmallVector<Entry, 8> entries;
  for (unsigned definition : definitions) {
    Entry fresh = {definition, false, (is_call ? op.operands.size() : 0) + definition};
    for (Operand *o : op.operands) {
      if (!o->get() || o->get()->getDefiningOperation() != operations[definition])
        continue;
      fresh.is_unspillable |= set.holds(o->get()->type);
      if (is_call && o->c.kind == Constraint::FixedReg)
        fresh.tie = std::min(fresh.tie, o->number);
    }
    entries.push_back(fresh);
  }
  sort(entries, [&](const Entry &a, const Entry &c) {
    return std::make_tuple(a.is_unspillable, need[c.definition], a.tie) <
           std::make_tuple(c.is_unspillable, need[a.definition], c.tie);
  });
  for (unsigned i = 0, e = entries.size(); i != e; ++i)
    definitions[i] = entries[i].definition;
}

void BlockScheduler::run(Block &current) {
  b = &current;
  if (b->operations.empty())
    return;
  if (any_of(b->outs, [](const BlockEdge *e) { return !e->operands.empty(); }))
    terminator(*b);
  operations.clear();
  operations.append(temp, std::span<Operation *const>(b->operations.begin(), b->operations.size()));
  pos.setBlock(*b);
  const unsigned size = operations.size();
  if (before.size() < size)
    before.resize(size);
  for (unsigned i = 0; i != size; ++i)
    findLocalDefinitions(*operations[i], before[i]);
  seen.assign(size);
  order.clear();
  for (unsigned i = 0; i != size; ++i)
    addPostOrder(i);
  need.assign(temp, size, 0);
  for (unsigned op : order)
    need[op] = registerNeed(*operations[op]);
  for (unsigned i = 0; i != size; ++i)
    orderDefinitions(i);
  addLoopCarriedOrder();
  if (!set.empty())
    addFlagChainOrder();

  // The roots are the operations nothing waits for: the terminator last, and
  // those whose results leave the block behind those without any.
  seen.assign(size);
  for (ArrayRef<unsigned> list : ArrayRef(before).take_front(size))
    for (unsigned op : list)
      seen.set(op);
  roots.clear();
  for (unsigned i = 0; i != size; ++i)
    if (!seen.test(i))
      roots.push(temp, i);
  auto root_rank = [&](unsigned op) {
    return (operations[op]->hasTrait(Trait::Terminator) ? 2 : 0) +
           any_of(operations[op]->results, [&](const Value *r) { return holdsRegister(*r); });
  };
  sort(roots, [&](unsigned a, unsigned c) { return std::pair(root_rank(a), a) < std::pair(root_rank(c), c); });
  seen.assign(size);
  order.clear();
  for (unsigned op : roots)
    addPostOrder(op);
  // What is on a cycle has no root.
  for (unsigned i = 0; i != size; ++i)
    addPostOrder(i);
  assert(order.size() == size);

  // Values that live through the block need not lead to the terminator.
  Operation *last = nullptr;
  unsigned next = 0;
  for (bool is_unscheduled : {true, false})
    for (unsigned i : order) {
      Operation *op = operations[i];
      if (op->hasTrait(Trait::Unscheduled) != is_unscheduled)
        continue;
      if (!last && op->hasTrait(Trait::Terminator))
        last = op;
      else
        b->operations[next++] = op;
    }
  if (last)
    b->operations[next] = last;
}

std::string scheduleFunction(MIFunction &f, const DomTree &dt, const ScheduleOptions &options) {
  RegisterSet unspillable(options.unspillable);
  RegisterSet single(options.single_registers);
  // Ties go by the place in the definition order of the function: where a
  // pass left an operation in its block says nothing.
  sortIntoDefinitionOrder(f);
  Positions pos(f);
  BlockScheduler scheduler(unspillable, pos, f.alloc.temp);
  for (Block *b : f.blocks) {
    scheduler.run(*b);
    fixRanges(*b, unspillable, pos);
    fixRanges(*b, single, pos);
  }
  f.alloc.temp.reset();
  if (!unspillable.empty() && !f.blocks.empty()) {
    if (std::string problem = FlagRepair(f, dt, unspillable, options, pos).run(); !problem.empty())
      return problem;
  }
  f.properties |= FunctionProperty::Scheduled;
  return std::string();
}

static bool hasState(const Operation &op) {
  return any_of(op.results, [](const Value *r) { return r->type.isState(); }) ||
         any_of(op.operands, [](const Operand *o) { return o->get()->type.isState(); });
}

// Whether v, a register value that op reads, lives across the call at index
// only for op.
static bool crossesOnlyFor(const Value &v, const Operation &op, unsigned index, const Liveness &live,
                           const Positions &pos) {
  const Block &b = *op.parent;
  const Operation *def = v.getDefiningOperation();
  if ((def && def->hasTrait(Trait::Rematerializable)) || live.isLiveOut(b, v))
    return false;
  return all_of(v.uses(), [&](const Operand &use) {
    const Operation *user = use.getOperation();
    return user == &op || (user && (user->parent != &b || pos[*user] <= index));
  });
}

void hoistCallReaders(MIFunction &f, const Liveness &live, ArrayRef<PressureBank> banks) {
  Positions pos(f);
  auto bank_of = [&](const Value &v) {
    return find_if(banks, [&](const PressureBank &bank) { return bank.domain(v.type) != 0; }) - banks.begin();
  };
  auto is_better_in_front = [&](const Operation &op, unsigned index) {
    SmallVector<int, 4> saved(banks.size() + 1, 0);
    bool saves_copy = false;
    DenseSet<const Value *> seen;
    for (const Operand *o : op.operands) {
      const Value &v = *o->get();
      if (!v.type.isRegister() || isArbitrary(&v) || !seen.insert(&v).second ||
          !crossesOnlyFor(v, op, index, live, pos))
        continue;
      ++saved[bank_of(v)];
      const Operation *def = v.getDefiningOperation();
      saves_copy |= def && def->hasTrait(Trait::Call);
    }
    for (const Value *r : op.results)
      if (r->type.isRegister() && r->hasUses())
        --saved[bank_of(*r)];
    if (any_of(saved, [](int n) { return n < 0; }))
      return false;
    return saves_copy || any_of(saved, [](int n) { return n > 0; });
  };
  SmallVector<unsigned, 8> calls;
  for (Block *b : f.blocks) {
    calls.clear();
    pos.setBlock(*b);
    ArenaVector<Operation *> &ops = b->operations;
    for (unsigned index = 0; index != ops.size(); ++index) {
      Operation &op = *ops[index];
      if (op.hasTrait(Trait::Call)) {
        calls.push_back(index);
        continue;
      }
      if (calls.empty() || op.hasTrait(Trait::Terminator | Trait::Clobbers | Trait::Unscheduled | Trait::NoCode) ||
          any_of(op.results, [](const Value *r) { return r->type.kind == Constraint::FixedReg && r->hasUses(); }))
        continue;
      // The first place that op can have.
      unsigned start = 0;
      for (const Operand *o : op.operands)
        if (const Operation *def = o->get()->getDefiningOperation(); def && def->parent == b)
          start = std::max(start, pos[*def] + 1);
      // No flags are live next to a call.
      unsigned to = index;
      for (unsigned call : reverse(calls)) {
        if (start > call || !is_better_in_front(op, call))
          break;
        to = call;
      }
      if (to == index)
        continue;
      auto previous = lower_bound(calls, to);
      if (previous != calls.begin() && start <= previous[-1] + 1)
        to = previous[-1] + 1;
      moveWithin(*b, index, to);
      for (unsigned &call : calls)
        call += call >= to;
      for (unsigned i = to; i <= index; ++i)
        pos.set(*ops[i], i);
    }
  }
}

void hoistFlagProducers(MIFunction &f, ArrayRef<PhysReg> registers, ShouldScheduleAdjacent policy) {
  RegUnits units;
  for (PhysReg reg : registers)
    units |= getUnits(reg);
  auto is_flags = [&](const Value &v) {
    return v.type.kind == Constraint::FixedReg && getUnits(v.type.reg).intersects(units);
  };
  auto reads_flags = [&](const Operation &op) {
    return any_of(op.operands, [&](const Operand *o) { return is_flags(*o->get()); });
  };
  auto touches = [&](const Operation &op) {
    return (op.hasTrait(Trait::Clobbers) && getClobberedUnits(op).intersects(units)) ||
           any_of(op.results, [&](const Value *r) { return is_flags(*r); }) || reads_flags(op);
  };
  auto is_fixed = [&](const Operation &op) {
    return op.hasTrait(Trait::Terminator | Trait::Clobbers) || hasState(op) || reads_flags(op);
  };
  for (Block *b : f.blocks) {
    ArenaVector<Operation *> &ops = b->operations;
    for (unsigned index = 0; index < ops.size(); ++index) {
      Operation &producer = *ops[index];
      // It defines the flags and has no other register result in use.
      if (is_fixed(producer) || none_of(producer.results, [&](const Value *r) { return is_flags(*r); }) ||
          any_of(producer.results, [&](const Value *r) { return !is_flags(*r) && r->hasUses(); }))
        continue;
      // The first reader of its flags in the block.
      DenseSet<const Operation *> readers;
      for (const Value *r : producer.results)
        if (is_flags(*r))
          for (Operand &use : r->uses())
            if (use.getOperation() && use.getOperation()->parent == b)
              readers.insert(use.getOperation());
      if (readers.empty())
        continue;
      unsigned reader_position = index + 1;
      while (!readers.count(ops[reader_position]))
        ++reader_position;
      Operation &reader = *ops[reader_position];
      if (policy && policy(producer, reader))
        continue;
      // The operations right in front of the producer that only feed it, as
      // the `andn` whose result an `or` that sets the flags reads, travel
      // with it: what they compute is read in the group or nowhere.
      unsigned start = index;
      SmallVector<Operation *, 4> group = {&producer};
      auto feeds_only = [&](const Operation &op) {
        if (is_fixed(op))
          return false;
        for (const Value *r : op.results)
          for (Operand &use : r->uses())
            if (is_flags(*r) || !is_contained(group, use.getOperation()))
              return false;
        return true;
      };
      while (start > 0 && feeds_only(*ops[start - 1]))
        group.insert(group.begin(), ops[--start]);
      DenseSet<const Operation *> inputs;
      for (Operation *member : group)
        for (Operand *o : member->operands)
          if (Operation *def = o->get()->getDefiningOperation())
            inputs.insert(def);
      // Up to the last operation that computes an input or touches the flags
      // or memory.
      unsigned passable = start;
      while (passable > 0 && !inputs.count(ops[passable - 1]) && !touches(*ops[passable - 1]) &&
             !hasState(*ops[passable - 1]))
        --passable;
      if (passable == start)
        continue;
      // What the reader depends on, other than through the producer, from
      // there on.
      DenseSet<const Operation *> window, cone;
      for (unsigned i = passable; i != reader_position; ++i)
        window.insert(ops[i]);
      SmallVector<const Operation *, 8> stack = {&reader};
      while (!stack.empty())
        for (Operand *o : stack.pop_back_val()->operands) {
          Operation *def = o->get()->getDefiningOperation();
          if (def && window.count(def) && def != &producer && cone.insert(def).second)
            stack.push_back(def);
        }
      unsigned position = start;
      while (position > passable && cone.count(ops[position - 1]))
        --position;
      if (position == start)
        continue;
      // The group goes in front of what stood between.
      std::rotate(ops.begin() + position, ops.begin() + start, ops.begin() + index + 1);
    }
  }
}
} // namespace lamvil::mir
