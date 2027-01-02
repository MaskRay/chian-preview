//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Critical edge splitting gives an edge from a conditional branch a block of
// its own, and register allocation puts the moves of the edge there, so the
// block has to jump to the join. Moved in front of the branch, they leave the
// block empty for block layout to forward; the other successor then executes
// them too, so only blocks that run often enough qualify, and of blocks with
// the same moves none, as the emitter merges them. Nor may the moves widen what
// shrink-wrapping saves. A reload from a spill slot goes along where it is the
// only one on the back edge of a loop.
//
// first, a copy on an edge of a value that nothing else reads takes the
// operation that computes the value in its place, where that runs no more often
// there and finds what it reads.
//
// The copies on a back edge that stay go to the top of the loop where that is
// cheaper: the loop takes each value in the register that the back edge has it
// in and copies it itself. The edges into the loop, which run less often, then
// provide the values in those registers.
//
// Liveness is of register units, with a cached transfer per block; a hoist
// refreshes the transfers of the blocks it changed and solves again the units
// that can depend on them.
//
//===----------------------------------------------------------------------===//

#include "Machine/Passes.h"
#include <cmath>
#include <deque>
#include <queue>

namespace lamvil::mir {
// An edge block has to run at least this share of what the other successor
// of its predecessor runs: the moves cost that path less than the jump costs
// the edge.
constexpr double min_share = 1.0 / 3;
// The weight of a block in a cycle without a way out, and the largest weight.
constexpr double max_weight = 1000000.0;

static bool emitsInstruction(const Operation &op) { return !op.hasTrait(Trait::NoCode | Trait::Unscheduled); }

// The block that b is entered from only, where that ends in a conditional
// branch.
static Block *getConditionalSource(const Block &b) {
  if (b.ins.size() != 1)
    return nullptr;
  Block *p = b.ins[0]->source;
  Operation *branch = p->getTerminator();
  return branch && branch->name->shape == ControlFlow::Conditional ? p : nullptr;
}

// Whether everything in b but its jump reads registers or, as is_reload says, a
// spill slot, and writes registers only.
static bool isMovable(const Block &b, function_ref<bool(const Operation &)> is_reload) {
  if (b.operations.size() < 2 || b.getTerminator()->name->shape != ControlFlow::Jump)
    return false;
  for (Operation *op : ArrayRef<Operation *>(b.operations).drop_back()) {
    if (op->hasTrait(Trait::Unscheduled | Trait::Clobbers))
      return false;
    if (is_reload && is_reload(*op))
      continue;
    if (any_of(op->operands, [](const Operand *o) { return o->get()->type.isState(); }))
      return false;
    // An uncommitted arbitrary value has no register; it goes with its reader.
    for (Value *r : op->results)
      if (r->type.isState() || (!r->type.assignedReg() && !isArbitrary(r)))
        return false;
  }
  return true;
}

// An uncommitted arbitrary value that the edge out of its block reads, which
// stays in that block.
static bool isReadByEdge(const Operation &op) {
  return op.results.size() == 1 && isArbitrary(op.results[0]) &&
         any_of(op.results[0]->uses(), [](const Operand &o) { return !o.getOperation(); });
}

static unsigned countInstructions(const Block &b) {
  return count_if(b.operations, [](const Operation *op) { return emitsInstruction(*op); });
}

// Whether another block of one predecessor jumps to the join of b with the
// same instructions: the emitter merges the two, so the jump is shared.
static bool hasTwin(const Block &b) {
  CSEKey key, other_key;
  auto is_same = [&](const Operation *op, const Operation *other) {
    auto same_regs = [](ArrayRef<Value *> a, ArrayRef<Value *> b) {
      return equal(a, b, [](const Value *x, const Value *y) { return x->type.assignedReg() == y->type.assignedReg(); });
    };
    SmallVector<Value *, 4> reads, other_reads;
    for (const Operand *o : op->operands)
      reads.push_back(o->get());
    for (const Operand *o : other->operands)
      other_reads.push_back(o->get());
    key.clear();
    other_key.clear();
    key.addOpcodeAndProperties(*op);
    other_key.addOpcodeAndProperties(*other);
    return key == other_key && same_regs(reads, other_reads) && same_regs(op->results, other->results);
  };
  for (const BlockEdge *in : b.outs[0]->dest->ins) {
    const Block &other = *in->source;
    if (&other != &b && other.ins.size() == 1 && other.getTerminator()->name->shape == ControlFlow::Jump &&
        equal(b.operations, other.operations, is_same))
      return true;
  }
  return false;
}

namespace {
class EdgeMoveMotion {
  // A block's backward transfer: generated | (live_out & preserved).
  struct Transfer {
    RegUnits generated, preserved;
  };

  MIFunction &f;
  ShouldScheduleAdjacent policy;
  RegUnits callee_saved;
  const RegisterCopies &copying;
  const LoopTree &loops;
  const BlockFrequencies &frequencies;
  const DomTree &dt;
  double largest = 0;
  // By block number: whether the block uses the frame or a callee-saved
  // register, which shrink-wrapping saves around.
  OwnedVec<bool> uses_frame;
  // Whether any block does, and where shrink-wrapping saves: null for the
  // entry, or where it cannot.
  Block *save = nullptr;
  // By block number.
  OwnedVec<Transfer> transfers;
  OwnedVec<RegUnits> live_in;
  // Of solve(), all false outside of it.
  OwnedVec<bool> in_queue;

  // The blocks that may be hoisted, by index, and for each block the
  // candidates it judges: a candidate that failed can only succeed once its
  // block, its predecessor or a successor of that changed. The first that
  // succeeds in function order goes first.
  OwnedVec<Block *> candidates;
  DenseMap<const Block *, SmallVector<unsigned, 4>> dependents;
  std::priority_queue<unsigned, std::vector<unsigned>, std::greater<unsigned>> queue;
  OwnedVec<bool> queued;

  RegUnits units(const Value *v) const {
    unsigned reg = v ? v->type.assignedReg() : 0;
    return reg ? getUnits(reg) : RegUnits();
  }
  double getWeight(const Block &b) const;
  bool usesFrame(const Block &b) const;
  void updateSave();
  void stepBackward(const Operation &op, RegUnits &live) const;
  Transfer getTransfer(const Block &b) const;
  void solve(std::deque<Block *> pending);
  void refresh(ArrayRef<Block *> changed, SmallVectorImpl<Block *> &dirty);
  void touch(const Block &b);
  Operation &getInsertionPoint(Block &p, Operation &branch, ArrayRef<Value *> reads, const RegUnits &written) const;
  bool endsFusedPair(const Block &p, const Operation &branch) const;
  void mergeDuplicates(ArrayRef<Operation *> moves, const Block &p, ArrayRef<BlockEdge *> others,
                       SmallVectorImpl<Block *> &changed);
  bool hoist(Block &b, SmallVectorImpl<Block *> &changed);
  void update(ArrayRef<Block *> changed);

  // A copy that a back edge makes: argument index of the loop takes the value
  // of register From in register To.
  struct CarriedCopy {
    unsigned index;
    unsigned from, to;
    Constraint type;
  };
  // What an edge into the loop does for a copy instead of passing its value in
  // To: pass what its own copy reads, have the value defined in From, or copy
  // it there.
  enum class Provision { Source, Retarget, Copy };
  bool getCarriedCopies(const Block &b, const Block &header, SmallVectorImpl<CarriedCopy> &copies) const;
  bool isWrittenBehind(const Operation &op, const RegUnits &units, bool or_read) const;
  Provision getProvision(const BlockEdge &in, const CarriedCopy &copy, const RegUnits &targets) const;
  bool keepsUnits(const Operation &def, const Operation &at, const RegUnits &units) const;
  bool sinkIntoCopy(Operation &copy, SmallVectorImpl<Block *> &changed);
  bool fallsIntoLoop(const Block &b, const Block &header) const;
  bool sink(Block &header, const Block &latch, SmallVectorImpl<Block *> &changed);

public:
  EdgeMoveMotion(MIFunction &f, const CFGInfo &cfg, ShouldScheduleAdjacent policy, const RegUnits &callee_saved,
                 const RegisterCopies &copying)
      : f(f), policy(policy), callee_saved(callee_saved), copying(copying), loops(cfg.loops),
        frequencies(cfg.frequencies), dt(cfg.dominators) {}
  OwnedVec<RegUnits> run();
};
} // namespace

// The frequency, scaled down with all others where the largest is above
// max_weight, so that a profiled hot loop keeps its ratios.
double EdgeMoveMotion::getWeight(const Block &b) const {
  double frequency = frequencies.get(b);
  if (largest > max_weight)
    return frequency * (max_weight / largest);
  return frequency;
}

bool EdgeMoveMotion::usesFrame(const Block &b) const {
  for (const Operation *op : b.operations) {
    for (const Operand *o : op->operands)
      if (isFrameReady(o->get()) || units(o->get()).intersects(callee_saved))
        return true;
    for (const Value *r : op->results)
      if (units(r).intersects(callee_saved))
        return true;
  }
  return false;
}

// Shrink-wrapping saves in the nearest common dominator of the blocks that use
// the frame, where control leaves what that dominates through one block, which
// restores.
void EdgeMoveMotion::updateSave() {
  save = nullptr;
  for (Block *b : f.blocks)
    if (uses_frame[b->number])
      save = save ? dt.findNearestCommonDominator(save, b) : b;
  if (save == &f.getEntry()) {
    save = nullptr;
    return;
  }
  Block *restore = nullptr;
  for (Block *b : f.blocks)
    if (save && dt.dominates(save, b) && any_of(b->successors(), [&](Block *s) { return !dt.dominates(save, s); })) {
      if (restore)
        save = nullptr;
      restore = b;
    }
}

// Writes kill, clobbers too, before reads add: tied sources and call
// arguments stay live in front of op. Whole assigned registers count.
void EdgeMoveMotion::stepBackward(const Operation &op, RegUnits &live) const {
  for (const Value *r : op.results)
    live &= ~units(r);
  if (op.hasTrait(Trait::Clobbers))
    live &= ~getClobberMask(op);
  for (const Operand *o : op.operands)
    live |= units(o->get());
}

// The transfer distributes over union, so it is that of the empty and of the
// full set. Edge operands are read behind the terminator; block arguments are
// written at the top.
EdgeMoveMotion::Transfer EdgeMoveMotion::getTransfer(const Block &b) const {
  Transfer t;
  for (const BlockEdge *edge : b.outs)
    for (const Operand *o : edge->operands)
      if (!isArbitrary(o->get()))
        t.generated |= units(o->get());
  t.preserved = ~RegUnits();
  for (const Operation *op : reverse(b.operations)) {
    stepBackward(*op, t.generated);
    stepBackward(*op, t.preserved);
  }
  for (const Value *arg : b.arguments) {
    RegUnits kept = ~units(arg);
    t.generated &= kept;
    t.preserved &= kept;
  }
  return t;
}

void EdgeMoveMotion::solve(std::deque<Block *> pending) {
  for (Block *b : pending)
    in_queue[b->number] = true;
  while (!pending.empty()) {
    Block *b = pending.front();
    pending.pop_front();
    in_queue[b->number] = false;
    RegUnits live;
    for (Block *s : b->successors())
      live |= live_in[s->number];
    const Transfer &t = transfers[b->number];
    live = t.generated | (live & t.preserved);
    if (live == live_in[b->number])
      continue;
    live_in[b->number] = live;
    for (Block *p : b->predecessors())
      if (!in_queue[p->number]) {
        in_queue[p->number] = true;
        pending.push_back(p);
      }
  }
}

// Clear the units of the live-in sets that can depend on a changed transfer
// and solve them again; a cycle would otherwise keep a unit live after its
// last read went. Dirty gets the blocks whose live-in units may have changed.
void EdgeMoveMotion::refresh(ArrayRef<Block *> changed, SmallVectorImpl<Block *> &dirty) {
  std::deque<std::pair<Block *, RegUnits>> pending;
  for (Block *b : changed) {
    Transfer fresh = getTransfer(*b);
    Transfer &old = transfers[b->number];
    RegUnits units = (old.generated & ~fresh.generated) | (fresh.generated & ~old.generated) |
                     (old.preserved & ~fresh.preserved) | (fresh.preserved & ~old.preserved);
    old = fresh;
    if (units.any())
      pending.push_back({b, units});
  }
  DenseMap<const Block *, RegUnits> cleared;
  while (!pending.empty()) {
    auto [b, units] = pending.front();
    pending.pop_front();
    RegUnits &previous = cleared[b];
    units &= ~previous;
    if (!units.any())
      continue;
    if (!previous.any())
      dirty.push_back(b);
    previous |= units;
    live_in[b->number] &= ~units;
    for (Block *p : b->predecessors()) {
      const Transfer &t = transfers[p->number];
      RegUnits affected = units & t.preserved & ~t.generated;
      if (affected.any())
        pending.push_back({p, affected});
    }
  }
  solve(std::deque<Block *>(dirty.begin(), dirty.end()));
}

void EdgeMoveMotion::touch(const Block &b) {
  auto it = dependents.find(&b);
  if (it == dependents.end())
    return;
  for (unsigned index : it->second)
    if (!queued[index]) {
      queued[index] = true;
      queue.push(index);
    }
}

// in front of what sets the flags of the branch, so that the two stay
// adjacent for macro-fusion, where the moves neither read its other results
// nor write what it reads or writes; in front of the branch otherwise. A
// result nothing reads counts: a move in front would be overwritten.
Operation &EdgeMoveMotion::getInsertionPoint(Block &p, Operation &branch, ArrayRef<Value *> reads,
                                             const RegUnits &written) const {
  Value *flags = branch.operands.empty() ? nullptr : branch.operands[0]->get();
  Operation *producer = flags ? flags->getDefiningOperation() : nullptr;
  if (!producer || producer->parent != &p)
    return branch;
  ArrayRef<Operation *> ops = p.operations;
  auto start = find(ops, producer), end = find(ops, &branch);
  for (Operation *op : make_range(std::next(start), end))
    if (!op->hasTrait(Trait::NoCode))
      return branch;
  for (Value *v : reads)
    if (std::find(start, end, v->getDefiningOperation()) != end)
      return branch;
  for (const Operand *o : producer->operands)
    if (units(o->get()).intersects(written))
      return branch;
  for (const Value *r : producer->results)
    if (units(r).intersects(written))
      return branch;
  // The result of a call may be what the branch tests.
  if (getClobberMask(*producer).intersects(written))
    return branch;
  // It could store what a move loads.
  if (producer->hasTrait(Trait::MayStore) && any_of(reads, [](const Value *v) { return v->type.isState(); }))
    return branch;
  return *producer;
}

// Whether policy wants the branch fused with the instruction right in front of
// it that computes its flags.
bool EdgeMoveMotion::endsFusedPair(const Block &p, const Operation &branch) const {
  if (!emitsInstruction(branch))
    return false;
  for (const Operand *o : branch.operands) {
    Operation *first = o->get()->getDefiningOperation();
    if (!first || first->parent != &p || !emitsInstruction(*first) || !policy(*first, branch))
      continue;
    ArrayRef<Operation *> ops = p.operations;
    auto start = find(ops, first), end = find(ops, &branch);
    return start < end &&
           none_of(make_range(std::next(start), end), [](const Operation *op) { return emitsInstruction(*op); });
  }
  return false;
}

// Drop what repeats a hoisted move at the top of another successor that has
// no other predecessor: its register was not live into that successor, or the
// hoist would not have happened, and its operands are the same values. A
// hoisted move that a later one overwrites no longer holds its value at the
// branch.
void EdgeMoveMotion::mergeDuplicates(ArrayRef<Operation *> moves, const Block &p, ArrayRef<BlockEdge *> others,
                                     SmallVectorImpl<Block *> &changed) {
  SmallVector<Operation *, 8> kept;
  RegUnits later;
  for (Operation *move : reverse(moves)) {
    RegUnits written;
    for (const Value *r : move->results)
      written |= units(r);
    if (!written.intersects(later))
      kept.push_back(move);
    later |= written | getClobberedUnits(*move);
  }
  CSEKey move_key, op_key;
  auto is_twin = [&](const Operation &move, const Operation &op) {
    if (move.name != op.name || move.hasTrait(Trait::Distinct) || move.results.size() != 1 ||
        !move.results[0]->type.assignedReg() ||
        move.results[0]->type.assignedReg() != op.results[0]->type.assignedReg())
      return false;
    move_key.clear();
    op_key.clear();
    move_key.addOpcodeAndProperties(move);
    op_key.addOpcodeAndProperties(op);
    return move_key == op_key &&
           equal(move.operands, op.operands, [](const Operand *a, const Operand *b) { return a->get() == b->get(); });
  };
  for (BlockEdge *edge : others) {
    Block &s = *edge->dest;
    if (s.ins.size() != 1 || &s == &p)
      continue;
    RegUnits written;
    SmallVector<Operation *, 8> ops(s.operations.begin(), s.operations.end());
    ops.pop_back();
    for (Operation *op : ops) {
      Operation *twin = nullptr;
      if (op->results.size() == 1)
        for (Operation *move : kept)
          if (is_twin(*move, *op)) {
            twin = move;
            break;
          }
      if (twin && !written.intersects(units(op->results[0]))) {
        replaceOperation(*op, *twin);
        if (!is_contained(changed, &s))
          changed.push_back(&s);
        continue;
      }
      for (const Value *r : op->results)
        written |= units(r);
      written |= getClobberedUnits(*op);
    }
  }
}

// Whether the branch tests the number of the label that an asm goto jumped to. The emitter folds the comparison into
// the assembly if nothing is between them.
static bool testsAssembly(const Operation &branch) {
  return any_of(branch.operands, [](const Operand *flags) {
    const Operation *compare = flags->get()->getDefiningOperation();
    return compare && any_of(compare->operands, [](const Operand *o) {
             const Operation *def = o->get()->getDefiningOperation();
             return def && def->name->opcode == MOpcode::INLINE_ASM;
           });
  });
}

// Hoist the moves of b if it qualifies; changed gets the blocks this changed.
bool EdgeMoveMotion::hoist(Block &b, SmallVectorImpl<Block *> &changed) {
  Block *p = getConditionalSource(b);
  if (!p || !isMovable(b, copying.is_reload))
    return false;
  BlockEdge &edge = *b.ins[0];
  Operation &branch = *p->getTerminator();
  SmallVector<BlockEdge *, 2> others;
  double other_weight = 0;
  for (BlockEdge *other : p->outs) {
    if (other == &edge)
      continue;
    if (other->dest == &b)
      return false;
    others.push_back(other);
    other_weight += getWeight(*other->dest);
  }
  const bool is_for_size = f.hasProperty(FunctionProperty::OptimizesSize);
  // Outside of loops, one move more on the other path costs less than the size of the jump.
  const bool is_short = others.size() == 1 && b.operations.size() == 2 && loops.getLoopFor(*p)->depth == 0;
  if (others.empty() || testsAssembly(branch) ||
      (!is_for_size && !is_short && getWeight(b) < min_share * other_weight))
    return false;
  if (unsigned reloads = count_if(b.operations, [&](const Operation *op) { return copying.is_reload(*op); })) {
    // A reload costs the other path as much as the jump costs this one. One on
    // the back edge of a loop pays from the second iteration on, and the
    // estimated frequency does not tell how many there are. Another block may
    // fall through into the join.
    const Block &join = *b.outs[0]->dest;
    const Loop *l = loops.getLoopFor(join);
    if (reloads > 1 || l->getHeader() != &join || !loops.contains(*l, b) || getWeight(b) < other_weight ||
        fallsIntoLoop(b, join))
      return false;
  }

  // What the other paths still need at the end of p.
  RegUnits blocked;
  for (const Operand *o : branch.operands)
    blocked |= units(o->get());
  for (BlockEdge *other : others) {
    blocked |= live_in[other->dest->number];
    for (const Operand *o : other->operands)
      if (!isArbitrary(o->get()))
        blocked |= units(o->get());
  }
  SmallVector<Operation *, 8> moves;
  for (Operation *op : ArrayRef<Operation *>(b.operations).drop_back())
    if (!isReadByEdge(*op))
      moves.push_back(op);
  if (moves.empty())
    return false;
  RegUnits written;
  for (Operation *op : moves)
    for (const Value *r : op->results)
      written |= units(r);
  if (written.intersects(blocked))
    return false;

  // Operands naming the arguments of b take what the edge passes.
  auto passed = [&](Value *v) { return v->owner == &b ? edge.operands[v->number]->get() : v; };
  SmallVector<Value *, 8> reads;
  for (Operation *op : moves)
    for (Operand *o : op->operands)
      reads.push_back(passed(o->get()));
  Operation &before = getInsertionPoint(*p, branch, reads, written);
  // Moves that cannot go in front of the flags producer stay out of its pair
  // with the branch. Splitting the pair saves the jump, which counts for size.
  if (!is_for_size && &before == &branch && policy && endsFusedPair(*p, branch))
    return false;
  // Keep b where the emitter merges it, or where the moves would widen the saves
  // of shrink-wrapping.
  if (hasTwin(b) || (written.intersects(callee_saved) && save && !dt.dominates(save, p)))
    return false;

  for (Operation *op : moves) {
    for (Operand *o : op->operands)
      if (o->get()->owner == &b)
        o->set(passed(o->get()));
    b.operations.erase(find(b.operations, op) - b.operations.begin());
    op->parent = nullptr;
    insertBefore(before, *op);
  }
  // Arguments only the moves read are dead now, and so is what the edge
  // passes them, which would otherwise stay live across the moves.
  for (unsigned i = b.arguments.size(); i-- != 0;)
    if (!b.arguments[i]->hasUses())
      removeBlockArgument(*b.arguments[i]);
  changed.push_back(p);
  changed.push_back(&b);
  mergeDuplicates(moves, *p, others, changed);
  return true;
}

// Whether nothing on the way from def to at, which it dominates, writes units.
bool EdgeMoveMotion::keepsUnits(const Operation &def, const Operation &at, const RegUnits &range) const {
  constexpr unsigned max_blocks = 16;
  SmallVector<const Block *, 8> pending;
  DenseSet<const Block *> seen;
  // Scan the operations from the last of ops up to def or the block's top.
  auto scan = [&](const Block &b, ArrayRef<Operation *> ops) {
    for (const Operation *op : reverse(ops)) {
      if (op == &def)
        return true;
      if (getClobberedUnits(*op).intersects(range) ||
          any_of(op->results, [&](const Value *r) { return units(r).intersects(range); }))
        return false;
    }
    if (any_of(b.arguments, [&](const Value *a) { return units(a).intersects(range); }))
      return false;
    for (const Block *p : b.predecessors())
      if (seen.insert(p).second)
        pending.push_back(p);
    return true;
  };
  ArrayRef<Operation *> ops = at.parent->operations;
  if (!scan(*at.parent, ops.take_front(find(ops, &at) - ops.begin())))
    return false;
  while (!pending.empty()) {
    if (seen.size() > max_blocks)
      return false;
    const Block &b = *pending.pop_back_val();
    if (!scan(b, b.operations))
      return false;
  }
  return true;
}

// Compute the value that only copy reads in the place of copy, which an edge
// passes on. An operation that overwrites a copy of what it reads takes that
// copy along, or does without it where the register is the same. Changed gets
// the blocks this changed.
bool EdgeMoveMotion::sinkIntoCopy(Operation &copy, SmallVectorImpl<Block *> &changed) {
  constexpr unsigned immovable = Trait::Keep | Trait::Clobbers | Trait::Unscheduled | Trait::Distinct |
                                 Trait::SideEffects | Trait::MayLoad | Trait::MayStore;
  Value &v = *copy.operands[0]->get(), &result = *copy.results[0];
  Operation *def = v.getDefiningOperation();
  const Operand *use = result.getSingleUse();
  if (!def || !v.getSingleUse() || !use || !use->getEdge() || copying.is(*def) || !emitsInstruction(*def) ||
      isArbitrary(&v) || def->hasTrait(immovable))
    return false;
  // Equal frequencies differ by rounding.
  Block &from = *def->parent, &to = *copy.parent;
  if (getWeight(to) > 1.0001 * getWeight(from))
    return false;
  unsigned reg = result.type.assignedReg();
  if (v.type.kind != Constraint::RegClass || !reg || v.type.sub_reg != result.type.sub_reg ||
      !contains(v.type.reg_class, reg))
    return false;

  Operation *input = nullptr;
  RegUnits read;
  for (const Operand *o : def->operands) {
    const Value *source = o->get();
    if (o->c.kind != Constraint::RegClass || !source->type.assignedReg())
      return false;
    if (v.type.tied_to == int(o->number)) {
      input = source->getDefiningOperation();
      if (!input || input->parent != &from || !copying.is(*input) || !source->getSingleUse() ||
          !contains(o->c.reg_class, reg) || source->type.kind != Constraint::RegClass ||
          !contains(source->type.reg_class, reg))
        return false;
      source = input->operands[0]->get();
      if (!source->type.assignedReg())
        return false;
    } else if (v.type.tied_to >= 0 && units(source).intersects(getUnits(reg))) {
      return false;
    }
    read |= units(source);
  }
  // What it writes besides, the flags, must be free there.
  RegUnits written;
  for (const Value *r : def->results) {
    if (r == &v)
      continue;
    if (r->hasUses())
      return false;
    written |= units(r);
  }
  if (written.any()) {
    const BlockEdge &out = *to.outs[0];
    RegUnits live = live_in[out.dest->number];
    for (const Operand *o : out.operands)
      live |= units(o->get());
    for (const Operation *op : reverse(to.operations)) {
      if (op == &copy)
        break;
      stepBackward(*op, live);
    }
    if (live.intersects(written))
      return false;
  }
  if (!keepsUnits(input ? *input : *def, copy, read))
    return false;

  auto move_here = [&](Operation &op) {
    from.operations.erase(find(from.operations, &op) - from.operations.begin());
    op.parent = nullptr;
    insertBefore(copy, op);
  };
  if (input) {
    Value &source = *input->operands[0]->get();
    if (source.type.assignedReg() == reg) {
      def->operands[v.type.tied_to]->set(&source);
      removeOperation(*input);
    } else {
      input->results[0]->type.reg = reg;
      move_here(*input);
    }
  }
  move_here(*def);
  v.type.reg = reg;
  result.replaceAllUsesWith(v);
  removeOperation(copy);
  changed.push_back(&from);
  if (&from != &to)
    changed.push_back(&to);
  return true;
}

// Bring the liveness, the use of the frame and the queue up to date.
void EdgeMoveMotion::update(ArrayRef<Block *> changed) {
  bool frame_moved = false;
  for (Block *b : changed) {
    bool uses = usesFrame(*b);
    frame_moved |= uses != uses_frame[b->number];
    uses_frame[b->number] = uses;
    touch(*b);
  }
  if (frame_moved)
    updateSave();
  SmallVector<Block *, 8> dirty;
  refresh(changed, dirty);
  for (Block *b : dirty)
    touch(*b);
}

// Whether b consists of plain copies into arguments of header, and which.
bool EdgeMoveMotion::getCarriedCopies(const Block &b, const Block &header, SmallVectorImpl<CarriedCopy> &copies) const {
  for (Operation *op : ArrayRef<Operation *>(b.operations).drop_back()) {
    if (op->hasTrait(Trait::NoCode))
      continue;
    if (!copying.is(*op))
      return false;
    const Operand *use = op->results[0]->getSingleUse();
    const Value &source = *op->operands[0]->get();
    if (!use || use->getEdge() != b.outs[0] || !source.type.assignedReg())
      return false;
    const Constraint &type = header.arguments[use->number]->type;
    if (type.kind != Constraint::RegClass || type.reg != op->results[0]->type.assignedReg())
      return false;
    Constraint fresh = type;
    fresh.reg = source.type.assignedReg();
    if (!contains(fresh.reg_class, fresh.reg))
      return false;
    copies.push_back({use->number, fresh.reg, type.reg, fresh});
  }
  return !copies.empty();
}

// Whether an operation behind op in its block writes any of units, or with
// or_read also reads one.
bool EdgeMoveMotion::isWrittenBehind(const Operation &op, const RegUnits &range, bool or_read) const {
  for (const Operation *later : reverse(op.parent->operations)) {
    if (later == &op)
      return false;
    if (getClobberedUnits(*later).intersects(range))
      return true;
    for (const Value *r : later->results)
      if (units(r).intersects(range))
        return true;
    if (or_read)
      for (const Operand *o : later->operands)
        if (units(o->get()).intersects(range))
          return true;
  }
  unreachable("the operation is not in its block");
}

// Targets has the registers of all copies that the loop will write.
EdgeMoveMotion::Provision EdgeMoveMotion::getProvision(const BlockEdge &in, const CarriedCopy &copy,
                                                       const RegUnits &targets) const {
  const Value &v = *in.operands[copy.index]->get();
  const Operation *def = v.getDefiningOperation();
  if (!def || def->parent != in.source || !v.getSingleUse())
    return Provision::Copy;
  const RegUnits &from = getUnits(copy.from);
  if (copying.is(*def) && def->operands[0]->get()->type.assignedReg() == copy.from &&
      !isWrittenBehind(*def, from, /*or_read=*/false))
    return Provision::Source;
  // Another value that the edge still passes in From, or copies out of it,
  // keeps this one from being there early.
  if (v.type.kind != Constraint::RegClass || v.type.tied_to >= 0 || !contains(v.type.reg_class, copy.from) ||
      targets.intersects(from) || isWrittenBehind(*def, from, /*or_read=*/true))
    return Provision::Copy;
  for (const Value *r : def->results)
    if (r != &v && units(r).intersects(from))
      return Provision::Copy;
  return Provision::Retarget;
}

// Whether layout spares the jump of b, the block of a back edge to header. It
// puts b in front of the loop, where it falls through, unless that takes b from
// behind a branch whose other way leaves the loop, or takes header from behind
// a block that falls into the loop.
bool EdgeMoveMotion::fallsIntoLoop(const Block &b, const Block &header) const {
  const Loop &l = *loops.getLoopFor(header);
  for (const BlockEdge *out : b.ins[0]->source->outs)
    if (out->dest != &b && loops.contains(l, *out->dest))
      return true;
  return none_of(header.predecessors(), [&](const Block *p) {
    // Where a branch enters the loop, its other way may as well fall through.
    return !loops.contains(l, *p) && (!getConditionalSource(*p) || countInstructions(*p) > 1);
  });
}

// Have header copy what latch copies on its back edge, if that is cheaper.
bool EdgeMoveMotion::sink(Block &header, const Block &latch, SmallVectorImpl<Block *> &changed) {
  if (!isMovable(latch, nullptr))
    return false;
  SmallVector<CarriedCopy, 4> copies;
  if (!getCarriedCopies(latch, header, copies))
    return false;

  // The registers the loop takes the values in must be free at its top, and
  // so on every edge into it.
  RegUnits occupied = live_in[header.number], sources, targets;
  for (const Value *arg : header.arguments)
    if (none_of(copies, [&](const CarriedCopy &c) { return c.index == arg->number; }))
      occupied |= units(arg);
  for (const CarriedCopy &c : copies) {
    const RegUnits &from = getUnits(c.from);
    if (from.intersects(occupied) || from.intersects(sources))
      return false;
    sources |= from;
    targets |= getUnits(c.to);
  }

  struct Entry {
    BlockEdge *in;
    SmallVector<Provision, 4> provisions;
    // Of copies, in an order in which none overwrites what a later one reads.
    SmallVector<unsigned, 4> order;
  };
  SmallVector<Entry, 4> entries;
  // The copies move from the edges to the top of the loop; what changes is the
  // number of those and of the jumps.
  double gain = 0, heaviest = 0;
  const Block *last = nullptr;
  for (BlockEdge *in : header.ins) {
    const Block &p = *in->source;
    double weight = getWeight(p);
    if (p.getTerminator()->name->shape != ControlFlow::Jump)
      return false;
    Entry &e = entries.emplace_back();
    e.in = in;
    SmallVector<CarriedCopy, 4> own;
    bool is_same = &p == &latch;
    if (!is_same && getConditionalSource(p) && isMovable(p, nullptr) && getCarriedCopies(p, header, own))
      is_same = equal(own, copies, [](const CarriedCopy &a, const CarriedCopy &b) {
        return a.index == b.index && a.from == b.from;
      });
    if (is_same) {
      e.provisions.assign(copies.size(), Provision::Source);
      // Without its copies the block is empty, and its jump goes too.
      gain += weight;
      if (weight > heaviest) {
        heaviest = weight;
        last = &p;
      }
      continue;
    }
    SmallVector<unsigned, 4> pending;
    for (const CarriedCopy &c : copies) {
      const Value &v = *in->operands[c.index]->get();
      // Only a value that has no register needs nothing.
      if (!v.type.assignedReg())
        return false;
      e.provisions.push_back(getProvision(*in, c, targets));
      if (e.provisions.back() != Provision::Source)
        gain -= weight;
      if (e.provisions.back() == Provision::Copy)
        pending.push_back(&c - copies.data());
    }
    while (!pending.empty()) {
      auto *next = find_if(pending, [&](unsigned i) {
        return none_of(
            pending, [&](unsigned j) { return i != j && getUnits(copies[i].from).intersects(getUnits(copies[j].to)); });
      });
      if (next == pending.end())
        return false;
      e.order.push_back(*next);
      pending.erase(next);
    }
    if (sources.intersects(callee_saved) && save && !dt.dominates(save, &p) &&
        any_of(e.provisions, [](Provision k) { return k != Provision::Source; }))
      return false;
  }
  if (last && fallsIntoLoop(*last, header))
    gain -= heaviest;
  if (gain <= 0)
    return false;

  for (Entry &e : entries) {
    Block &p = *e.in->source;
    for (unsigned i = 0; i != copies.size(); ++i) {
      const CarriedCopy &c = copies[i];
      Provision how = e.provisions[i];
      Operand &passed = *e.in->operands[c.index];
      Operation *def = passed.get()->getDefiningOperation();
      if (how == Provision::Source) {
        passed.set(def->operands[0]->get());
        removeOperation(*def);
      } else if (how == Provision::Retarget) {
        passed.get()->type.reg = c.from;
      }
    }
    for (unsigned i : e.order) {
      Operand &passed = *e.in->operands[copies[i].index];
      Value &fresh = copying.make(*p.getTerminator(), *passed.get(), copies[i].from);
      passed.set(&fresh);
    }
    changed.push_back(&p);
  }
  Operation &top = *header.operations[0];
  for (const CarriedCopy &c : copies) {
    Value &arg = *header.arguments[c.index];
    arg.type = c.type;
    if (!arg.hasUses())
      continue;
    Value &fresh = copying.make(top, arg, c.to);
    Operation &copy = *fresh.getDefiningOperation();
    arg.replaceAllUsesWith(fresh);
    copy.operands[0]->set(&arg);
  }
  if (!is_contained(changed, &header))
    changed.push_back(&header);
  return true;
}

OwnedVec<RegUnits> EdgeMoveMotion::run() {
  for (Block *b : f.blocks)
    largest = std::max(largest, frequencies.get(*b));
  transfers.assign(f.getNumBlockNumbers(), {});
  live_in.assign(f.getNumBlockNumbers(), {});
  uses_frame.assign(f.getNumBlockNumbers(), false);
  in_queue.assign(f.getNumBlockNumbers(), false);
  for (Block *b : f.blocks) {
    transfers[b->number] = getTransfer(*b);
    uses_frame[b->number] = usesFrame(*b);
  }
  updateSave();
  const auto backwards = reverse(f.blocks);
  solve(std::deque<Block *>(backwards.begin(), backwards.end()));

  SmallVector<Block *, 8> changed;
  for (Block *b : f.blocks) {
    if (b->operations.empty() || b->getTerminator()->name->shape != ControlFlow::Jump)
      continue;
    SmallVector<Operation *, 16> ops(b->operations.begin(), b->operations.end());
    for (Operation *op : ops) {
      changed.clear();
      if (copying.is(*op) && sinkIntoCopy(*op, changed))
        update(changed);
    }
  }

  for (Block *b : f.blocks) {
    Block *p = getConditionalSource(*b);
    if (!p || !isMovable(*b, copying.is_reload))
      continue;
    unsigned index = candidates.size();
    candidates.push(b);
    SmallVector<const Block *, 4> judged_by = {b, p};
    for (Block *s : p->successors())
      judged_by.push_back(s);
    for (unsigned i = 0, e = judged_by.size(); i != e; ++i)
      if (!is_contained(ArrayRef<const Block *>(judged_by).take_front(i), judged_by[i]))
        dependents[judged_by[i]].push_back(index);
  }
  queued.assign(candidates.size(), true);
  for (unsigned i = 0, e = candidates.size(); i != e; ++i)
    queue.push(i);

  while (!queue.empty()) {
    unsigned index = queue.top();
    queue.pop();
    queued[index] = false;
    changed.clear();
    if (!hoist(*candidates[index], changed))
      continue;
    update(changed);
  }

  // Inner loops run more often than those around them, but take their values
  // from those: the order does not matter much.
  for (Block *header : f.blocks) {
    const Loop *l = loops.getLoopFor(*header);
    if (header->ins.size() < 2 || !l->parent || l->getHeader() != header)
      continue;
    SmallVector<Block *, 4> latches;
    for (Block *p : header->predecessors())
      if (loops.contains(*l, *p) && getConditionalSource(*p))
        latches.push_back(p);
    stable_sort(latches, [&](const Block *a, const Block *b) { return getWeight(*a) > getWeight(*b); });
    for (Block *latch : latches) {
      changed.clear();
      if (sink(*header, *latch, changed)) {
        update(changed);
        break;
      }
    }
  }
  return std::move(live_in);
}

OwnedVec<RegUnits> hoistEdgeMoves(MIFunction &f, const CFGInfo &cfg, ShouldScheduleAdjacent policy,
                                  const RegUnits &callee_saved, const RegisterCopies &copying) {
  return EdgeMoveMotion(f, cfg, policy, callee_saved, copying).run();
}
} // namespace lamvil::mir
