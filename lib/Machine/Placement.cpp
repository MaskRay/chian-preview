//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Code placement: decide which block each operation belongs in.
//
// Where an operation may go is a matter of the values it reads and of who
// reads its own: anywhere on the path of the dominator tree from the deepest
// definition among its operands down to the nearest common dominator of its
// uses. This is the global code motion of Click's "Global Code Motion / Global
// Value Numbering": hoist everything as far as it goes, then sink it to the
// best block that is still above all uses. Between the two, operations with
// equal operands share a block, which is when common subexpressions are
// found.
//
//===----------------------------------------------------------------------===//

#include "Machine/IdMap.h"
#include "Machine/Passes.h"
#include "Support/TreeMap.h"
#include <cmath>

namespace lamvil::mir {
namespace {
// How much less often than the definitions below it a block has to run to
// hold one definition for them: sums of estimated frequencies that describe
// the same paths differ by rounding.
constexpr double site_tolerance = 1e-9;
// Blocks that the searches for a path past the definitions may visit in one
// placement. Beyond this the estimated frequencies decide alone.
constexpr int search_budget = 1000000;
// How often a block runs at most, compared with another, to compute a function
// of one register again.
constexpr double cold_ratio = 0.01;
// An operation that shortensOperands() is only sunk to a block whose frequency
// is at most this fraction of the frequency of its own block.
constexpr double min_gain = 0.5;

struct Placement {
  MIFunction &f;
  RegUnits unspillable;
  const DomTree &dt;
  ArrayRef<Block *> preorder;
  // The index of each block in preorder, by number.
  OwnedVec<unsigned> pre;
  BlockFrequencies frequencies;
  // Uncommitted arbitrary values, kept in the entry block while their readers
  // move.
  IdSet parked;
  // The block whose code Operation::loc of each operation is from.
  IdMap<Block *> loc_blocks;

  Placement(MIFunction &f, const CFGInfo &cfg, const RegUnits &unspillable)
      : f(f), unspillable(unspillable), dt(cfg.dominators), frequencies(cfg.frequencies),
        loc_blocks(f.getNumOperationIds()) {}

  unsigned depth(const Block *b) const { return dt.getNode(b)->getLevel(); }
  Block *idom(const Block *b) const {
    auto *i_dom = dt.getNode(b)->getIDom();
    return i_dom ? i_dom->getBlock() : nullptr;
  }
  double frequency(const Block *b) const { return frequencies.get(*b); }

  bool isUnspillable(const Constraint &type) const {
    return type.kind == Constraint::FixedReg && getUnits(type.reg).intersects(unspillable);
  }
  bool isPinned(const Operation &op) const;
  bool isUnary(const Operation &op) const;
  bool shortensOperands(const Operation &op) const;
  Block *commonDominator(ArrayRef<Block *> blocks) const {
    Block *late = blocks.front();
    for (Block *b : blocks.drop_front())
      late = dt.findNearestCommonDominator(late, b);
    return late;
  }
  // Whether a path from top, which dominates sites, reaches none of them
  // before top again or the end of the function.
  bool avoids(Block *top, ArrayRef<Block *> sites, int &budget) const;

  void hoist();
};
} // namespace

// Whether op has to stay in its block. Anything that takes part in the state
// chain does: every block has a state argument of its own, and what orders
// against memory, may trap or has an effect must not run on paths it was not
// on. The arbitrary state and a state result nobody reads order nothing, nor
// does the frame-ready state, which holds everywhere. A reader of an
// unspillable register stays because that value cannot follow it across a
// block boundary; its definition is brought to it instead.
bool Placement::isPinned(const Operation &op) const {
  if (op.hasTrait(Trait::Terminator | Trait::Unscheduled | Trait::Extension) || parked.contains(&op))
    return true;
  for (Operand *o : op.operands) {
    Value *v = o->get();
    if (!v)
      return true;
    if (v->type.isState()) {
      if (!isArbitrary(v) && !isFrameReady(v))
        return true;
    } else if (isUnspillable(v->type)) {
      return true;
    }
  }
  return any_of(op.results, [](const Value *r) { return r->type.isState() && r->hasUses(); });
}

// Return whether `op` has no operands and may be duplicated. Register allocation
// rematerializes its results instead of spilling them.
static bool isConstant(const Operation &op) {
  return op.operands.empty() && !op.hasTrait(Trait::Keep | Trait::Distinct | Trait::Clobbers) &&
         all_of(op.results, [](const Value *r) { return !r->hasUses() || r->type.kind == Constraint::RegClass; });
}

// Whether op computes a function of one register, such as an address.
bool Placement::isUnary(const Operation &op) const {
  if (op.operands.size() != 1 || op.results[0]->type.kind != Constraint::RegClass ||
      op.hasTrait(Trait::Distinct | Trait::Clobbers))
    return false;
  const Constraint &type = op.operands[0]->get()->type;
  return !type.isState() && !isUnspillable(type) &&
         none_of(op.results, [&](const Value *r) { return r != op.results[0] && r->hasUses(); });
}

// Return whether `op` is the last use of more values than it defines, for
// example c = or a, b. Sinking it would then extend more live ranges than it
// shortens.
bool Placement::shortensOperands(const Operation &op) const {
  unsigned num_ended = 0;
  for (const Operand *o : op.operands) {
    const Value &v = *o->get();
    const Operation *def = v.getDefiningOperation();
    num_ended += v.getSingleUse() && !v.type.isState() && !isUnspillable(v.type) && !(def && isConstant(*def));
  }
  return num_ended > count_if(op.results, [](const Value *r) { return r->hasUses(); });
}

bool Placement::avoids(Block *top, ArrayRef<Block *> sites, int &budget) const {
  // A path that leaves the blocks top dominates can only come back through
  // top, so leaving already decides.
  DenseSet<Block *> seen;
  insert_range(seen, sites);
  seen.insert(top);
  SmallVector<Block *, 16> stack = {top};
  while (!stack.empty()) {
    Block *b = stack.pop_back_val();
    if (b->outs.empty())
      return true;
    for (Block *succ : b->successors()) {
      if (succ == top || !dt.dominates(top, succ))
        return true;
      if (seen.count(succ))
        continue;
      if (--budget < 0)
        return false;
      seen.insert(succ);
      stack.push_back(succ);
    }
  }
  return false;
}

// The operations that define the operands of op.
static SmallVector<Operation *, 8> definitions(const Operation &op) {
  SmallVector<Operation *, 8> result;
  for (Operand *o : op.operands)
    if (Operation *def = o->get() ? o->get()->getDefiningOperation() : nullptr)
      result.push_back(def);
  return result;
}

// The operations that read the results of op.
static SmallVector<Operation *, 8> readers(const Operation &op) {
  SmallVector<Operation *, 8> result;
  for (Value *r : op.results)
    for (Operand &use : r->uses())
      if (Operation *reader = use.getOperation())
        result.push_back(reader);
  return result;
}

namespace {
// A depth-first walk that hands out every operation behind its neighbours.
struct WalkFrame {
  Operation *op;
  SmallVector<Operation *, 8> neighbours;
  unsigned next = 0;
};
} // namespace

// Visit start and what neighbours leads to from it, each operation once and
// behind its neighbours.
template <typename NeighboursT, typename VisitT>
static void walkBehindNeighbours(Operation *start, IdSet &visited, NeighboursT neighbours, VisitT visit) {
  if (!visited.insert(start))
    return;
  SmallVector<WalkFrame, 16> stack;
  stack.push_back({start, neighbours(*start)});
  while (!stack.empty()) {
    WalkFrame &top = stack.back();
    if (top.next != top.neighbours.size()) {
      Operation *next = top.neighbours[top.next++];
      if (visited.insert(next))
        stack.push_back({next, neighbours(*next)});
      continue;
    }
    Operation *op = top.op;
    stack.pop_back();
    visit(*op);
  }
}

// Move every operation up to the deepest definition among its operands. They
// all dominate the operation, so they lie on one path of the tree. An
// operation without operands goes to the entry.
void Placement::hoist() {
  Block *entry = &f.getEntry();
  IdSet visited(f.getNumOperationIds());
  for (Block *start_block : preorder) {
    SmallVector<Operation *, 32> starts(start_block->operations.begin(), start_block->operations.end());
    for (Operation *start : starts)
      walkBehindNeighbours(start, visited, definitions, [&](Operation &op) {
        if (isPinned(op))
          return;
        Block *early = entry;
        for (Operand *o : op.operands) {
          Block *b = o->get()->getBlock();
          // The result of an invoke is only available in its normal destination.
          if (const Operation *def = o->get()->getDefiningOperation(); def && def->name->shape == ControlFlow::Invoke)
            b = b->outs[0]->dest;
          if (depth(b) > depth(early))
            early = b;
        }
        if (early != op.parent)
          moveToEnd(op, *early);
      });
  }
}

namespace {
// Finds the least frequent block on a path of the dominator tree, the
// nearest to the lower end on a tie. Short paths are walked. Once long walks
// have covered a tree's worth of blocks, segments of power-of-two lengths are
// tabulated, each keeping the minimum nearest its start, as the walk does.
class PathMinimum {
  const Placement &p;
  int walk_budget;
  bool has_levels = false;
  // By index in the preorder.
  OwnedVec<double> weights;
  struct Level {
    // The block this many steps up, and the least frequent on the way.
    OwnedVec<unsigned> up, minimum;
  };
  std::vector<Level> levels;
  // By block number: the nearest block above that runs less often.
  OwnedVec<Block *> rarer;

  void buildLevels() {
    has_levels = true;
    unsigned size = p.preorder.size(), max_depth = 0;
    Level first;
    for (unsigned i = 0; i != size; ++i) {
      Block *b = p.preorder[i];
      weights.push(p.frequency(b));
      if (std::isnan(weights.back()))
        return;
      Block *i_dom = p.idom(b);
      // The root points to itself; no query takes a segment beyond it.
      first.up.push(i_dom ? p.pre[i_dom->number] : i);
      first.minimum.push(i);
      max_depth = std::max(max_depth, p.depth(b));
    }
    levels.push_back(std::move(first));
    for (unsigned steps = 2; steps <= max_depth + 1; steps *= 2) {
      const Level &last = levels.back();
      Level wider;
      for (unsigned i = 0; i != size; ++i) {
        unsigned near = last.minimum[i], far = last.minimum[last.up[i]];
        wider.minimum.push(weights[far] < weights[near] ? far : near);
        wider.up.push(last.up[last.up[i]]);
      }
      levels.push_back(std::move(wider));
    }
  }

public:
  explicit PathMinimum(const Placement &p) : p(p), walk_budget(p.preorder.size()) {}

  // Return the block to sink `op` to: a block on the dominator tree path from its
  // own block to `late`. `unspillable`: a result is in an unspillable register
  // and must be defined in the block of its readers, which is `late`.
  Block *sinkBelow(const Operation &op, Block *late, bool unspillable) {
    Block *early = op.parent, *best = leastFrequent(early, late, unspillable);
    if (best == early || unspillable || p.frequency(best) <= min_gain * p.frequency(early) || !p.shortensOperands(op))
      return best;
    // hoist() may have moved it up past a branch that it was behind.
    Block *from = p.loc_blocks.lookup(&op);
    return from && p.frequency(from) <= p.frequency(early) && p.dt.dominates(early, from) && p.dt.dominates(from, late)
               ? from
               : early;
  }

private:
  Block *leastFrequent(Block *early, Block *late, bool unspillable) {
    unsigned steps = p.depth(late) - p.depth(early);
    if (!steps || unspillable)
      return late;
    if (steps >= 32) {
      if (!has_levels && (walk_budget -= steps) <= 0)
        buildLevels();
      if (!levels.empty()) {
        unsigned at = p.pre[late->number], best = at;
        for (unsigned count = steps + 1, i = 0; count; count >>= 1, ++i) {
          if (!(count & 1))
            continue;
          unsigned candidate = levels[i].minimum[at];
          if (weights[candidate] < weights[best])
            best = candidate;
          at = levels[i].up[at];
        }
        return p.preorder[best];
      }
    }
    Block *best = late;
    double best_weight = p.frequency(late);
    for (Block *b = late; b != early;) {
      b = p.idom(b);
      double weight = p.frequency(b);
      if (weight < best_weight) {
        best_weight = weight;
        best = b;
      }
    }
    return best;
  }

public:
  // Move definitions that cost cost together up from b towards top, both
  // exclusive: each block that runs less often than what is below takes the
  // definition. Returns the last to do so, if any, and updates cost.
  Block *climb(Block *b, Block *top, double &cost) {
    if (rarer.empty()) {
      rarer.assign(p.f.getNumBlockNumbers(), nullptr);
      for (Block *x : p.preorder) {
        double own = p.frequency(x);
        Block *above = p.idom(x);
        while (above && p.frequency(above) >= own)
          above = rarer[above->number];
        rarer[x->number] = above;
      }
    }
    unsigned last = p.depth(top);
    Block *site = nullptr;
    Block *above = p.idom(b);
    while (above && p.depth(above) > last) {
      double own = p.frequency(above);
      if (own < cost * (1.0 - site_tolerance)) {
        site = above;
        cost = own;
        above = p.idom(above);
      } else {
        // Those between run at least as often as above.
        above = rarer[above->number];
      }
    }
    return site;
  }
};

// Prices merges with a preview of where sinking would put the operations:
// that follows the readers to the blocks they will end up in, not those they
// were hoisted to. A merge changes where its survivor and the definitions of
// its operands go, so that part of the preview is dropped.
class PlacementCSE : public CSEPolicy {
  Placement &p;
  CSEPolicy &policy;
  PathMinimum &paths;
  struct Preview {
    bool known = false;
    // Whether a use needs an unspillable register.
    bool unspillable = false;
    // Where the operation would sink to; null if nothing needs it.
    Block *target = nullptr;
    // For one that sinks, the nearest common dominator of the blocks of its
    // uses.
    Block *late = nullptr;
  };
  IdMap<Preview> previews;
  int budget = search_budget;

  Block *predict(Operation &start);
  void invalidate(SmallVectorImpl<Operation *> &operations);
  bool carriesPastReads(Operation &existing, Operation &fresh, Block *merged);
  Operation *mergeWithLoc(Operation &existing, Operation &fresh);

public:
  PlacementCSE(Placement &p, CSEPolicy &policy, PathMinimum &paths)
      : p(p), policy(policy), paths(paths), previews(p.f.getNumOperationIds()) {}
  bool getKey(const Operation &op, CSEKey &key) const override { return policy.getKey(op, key); }
  Operation *merge(Operation &existing, Operation &fresh) override;
};
} // namespace

Block *PlacementCSE::predict(Operation &start) {
  SmallVector<std::pair<Operation *, bool>, 16> stack = {{&start, false}};
  while (!stack.empty()) {
    auto [op, ready] = stack.pop_back_val();
    if (previews.lookup(op).known)
      continue;
    Preview fresh;
    fresh.known = true;
    if (p.isPinned(*op)) {
      fresh.target = op->parent;
    } else if (!ready) {
      stack.push_back({op, true});
      for (Operation *reader : readers(*op))
        stack.push_back({reader, false});
      continue;
    } else {
      SmallVector<Block *, 8> uses;
      for (Value *r : op->results)
        for (Operand &use : r->uses()) {
          Block *b = use.getEdge() ? use.getEdge()->source : previews.lookup(use.getOperation()).target;
          if (!b)
            continue;
          uses.push_back(b);
          fresh.unspillable |= p.isUnspillable(r->type);
        }
      if (!uses.empty()) {
        fresh.late = p.commonDominator(uses);
        fresh.target = paths.sinkBelow(*op, fresh.late, fresh.unspillable);
      }
    }
    previews[op] = fresh;
  }
  return previews.lookup(&start).target;
}

void PlacementCSE::invalidate(SmallVectorImpl<Operation *> &operations) {
  while (!operations.empty()) {
    Operation *op = operations.pop_back_val();
    // A previewed operation has had its readers previewed too, so one that
    // was not ends this branch.
    if (!previews.lookup(op).known)
      continue;
    previews[op] = Preview();
    append_range(operations, definitions(*op));
  }
}

// Whether merging into merged makes a loop-carried value overlap the block
// argument it replaces: the pair computes the next value of an argument it
// reads, `i + 1` passed back for `i`, and the argument is still read below
// merged. Apart, each computation sat behind those reads on its own path and
// could take the argument's register; merged, both are live at once and the
// edge that passes the value back needs a copy on every iteration.
bool PlacementCSE::carriesPastReads(Operation &existing, Operation &fresh, Block *merged) {
  DenseSet<const Value *> carried;
  for (Operation *op : {&existing, &fresh})
    for (Value *r : op->results)
      for (Operand &use : r->uses())
        if (BlockEdge *edge = use.getEdge())
          carried.insert(edge->dest->arguments[use.number]);
  for (Operand *o : existing.operands) {
    Value *argument = o->get();
    if (!carried.count(argument))
      continue;
    for (Operand &use : argument->uses()) {
      Block *b;
      if (BlockEdge *edge = use.getEdge()) {
        b = edge->source;
      } else {
        Operation *reader = use.getOperation();
        if (reader == &existing || reader == &fresh)
          continue;
        b = predict(*reader);
      }
      if (b && b != merged && p.dt.dominates(merged, b))
        return true;
    }
  }
  return false;
}

// The survivor gets the location of the operation whose block dominates that of the other.
Operation *PlacementCSE::mergeWithLoc(Operation &existing, Operation &fresh) {
  Operation *survivor = policy.merge(existing, fresh);
  if (!survivor)
    return nullptr;
  const Operation &dropped = survivor == &existing ? fresh : existing;
  Block *&from = p.loc_blocks[survivor], *other = p.loc_blocks.lookup(&dropped);
  if (from != other && p.dt.dominates(other, from))
    from = other, survivor->loc = dropped.loc;
  return survivor;
}

Operation *PlacementCSE::merge(Operation &existing, Operation &fresh) {
  // Sinking chooses the definitions of a constant for all its uses together,
  // which must not depend on how many definitions it came as.
  if (isConstant(existing) && isConstant(fresh))
    return mergeWithLoc(existing, fresh);
  Block *first = predict(existing), *second = predict(fresh);
  double separate = 0.0;
  if (first)
    separate += p.frequency(first);
  if (second)
    separate += p.frequency(second);
  Block *merged = nullptr, *late = nullptr;
  bool unspillable = false;
  if (p.isPinned(existing) || p.isPinned(fresh)) {
    merged = existing.parent;
  } else {
    for (Operation *op : {&existing, &fresh}) {
      const Preview &its = previews.lookup(op);
      if (!its.late)
        continue;
      late = late ? p.dt.findNearestCommonDominator(late, its.late) : its.late;
      unspillable |= its.unspillable;
    }
    if (late)
      merged = paths.sinkBelow(existing, late, unspillable);
  }
  // Equal cost is a gain in size. The tolerance keeps differently rounded
  // probabilities from rejecting it.
  if ((merged ? p.frequency(merged) : 0.0) > separate * (1.0 + 1e-9))
    return nullptr;
  // Estimated probabilities make cold paths look likely: two assertion
  // failures of 0.6 each outweigh the entry. So the merged computation must
  // not run on a path where neither of the two would. That needs looking at
  // only when both lie below the merged one: one at or above it runs on every
  // path through it.
  if (merged && first && second && !p.dt.dominates(first, merged) && !p.dt.dominates(second, merged) &&
      (p.avoids(merged, {first, second}, budget) || carriesPastReads(existing, fresh, merged)))
    return nullptr;
  // The policy takes the operands of one of them away.
  SmallVector<Operation *, 16> stale = {&existing, &fresh};
  append_range(stale, definitions(existing));
  append_range(stale, definitions(fresh));
  Operation *survivor = mergeWithLoc(existing, fresh);
  if (survivor) {
    invalidate(stale);
    // predict() would walk all uses for `late`. Where it sinks to depends on the other readers of its operands, of
    // which the dropped operation was one.
    if (late)
      merged = paths.sinkBelow(*survivor, late, unspillable);
    previews[survivor] = {.known = true, .unspillable = unspillable, .target = merged, .late = late};
  }
  return survivor;
}

namespace {
// Sinks every operation towards its uses and out of loops.
class Sinker {
  Placement &p;
  PathMinimum &paths;
  IdSet visited;
  int budget = search_budget;

  // A list in `uses`, by the indices there.
  struct UseList {
    uint32_t first = ~0u, last = ~0u;
  };
  struct ListedUse {
    Operand *use;
    uint32_t next;
  };
  struct Site {
    Block *block;
    UseList uses;
  };
  // Of the operation that is being sunk.
  OwnedVec<ListedUse> uses;
  OwnedVec<Site> sites;

  void append(UseList &to, UseList from);
  void add(UseList &to, Operand &use) {
    const uint32_t i = uses.push({&use, ~0u});
    append(to, {i, i});
  }
  void findConstantSites(Operation &op);
  void findUnarySites(Operation &op, Block *best);
  void copyToSites(Operation &op);
  void sink(Operation &op);

public:
  Sinker(Placement &p, PathMinimum &paths) : p(p), paths(paths), visited(p.f.getNumOperationIds()) {}
  void run();
};
} // namespace

void Sinker::append(UseList &to, UseList from) {
  if (from.first == ~0u)
    return;
  (to.first == ~0u ? to.first : uses[to.last].next) = from.first;
  to.last = from.last;
}

// Sets `sites` to the blocks to define the constant op in, each with the uses
// its definition serves, in preorder.
//
// Only the blocks on the paths of the dominator tree down to the uses matter.
// From the uses up, each either holds a definition for everything below it or
// leaves the definitions below where they are: a block that uses the constant
// holds it; a block with one path below it holds the definition if it runs
// less often; and a block where the paths to several definitions part holds
// one for all of them if it runs less often than they do together and no path
// from it avoids them all. A definition then runs on no path that needs none,
// whatever the branch probabilities.
void Sinker::findConstantSites(Operation &op) {
  uses.clear(), sites.clear();
  Block *early = op.parent;
  DenseMap<Block *, UseList> own;
  for (Value *r : op.results)
    for (Operand &use : r->uses())
      add(own[use.getReaderBlock()], use);
  // The paths as a tree of early, the blocks with uses and those where paths
  // part: in preorder, each with the next one above.
  SmallVector<Block *, 16> ends;
  for (auto &entry : own)
    if (entry.first != early)
      ends.push_back(entry.first);
  auto by_preorder = [&](Block *a, Block *b) { return p.pre[a->number] < p.pre[b->number]; };
  sort(ends, by_preorder);
  DenseMap<Block *, Block *> parents;
  parents[early] = nullptr;
  SmallVector<Block *, 16> path = {early};
  for (Block *b : ends) {
    Block *join = p.dt.findNearestCommonDominator(path.back(), b);
    Block *below = nullptr;
    while (p.depth(path.back()) > p.depth(join))
      below = path.pop_back_val();
    if (path.back() != join) {
      parents[join] = path.back();
      parents[below] = join;
      path.push_back(join);
    }
    parents[b] = join;
    path.push_back(b);
  }
  SmallVector<Block *, 16> order;
  for (auto &entry : parents)
    order.push_back(entry.first);
  sort(order, by_preorder);
  // The children of each, the last in preorder first.
  DenseMap<Block *, SmallVector<Block *, 2>> children;
  for (Block *b : reverse(order))
    if (Block *parent = parents[b])
      children[parent].push_back(b);

  DenseMap<Block *, double> cost;
  // The highest block with a definition on the path from each block up to the
  // next in Order, itself included; null if its definitions are below.
  DenseMap<Block *, Block *> holder;
  SmallVector<Block *, 8> holders, stack;
  for (Block *b : reverse(order)) {
    ArrayRef<Block *> below = children[b];
    double copies = 0.0;
    for (Block *child : below)
      copies += cost[child];
    bool held = own.count(b);
    if (!held && p.frequency(b) < copies * (1.0 - site_tolerance)) {
      held = below.size() == 1;
      if (!held) {
        // The highest blocks below b that hold a definition.
        holders.clear();
        stack.assign(below.begin(), below.end());
        while (!stack.empty()) {
          Block *x = stack.pop_back_val();
          if (Block *site = holder[x])
            holders.push_back(site);
          else
            append_range(stack, children[x]);
        }
        held = !p.avoids(b, holders, budget);
      }
    }
    Block *site = held ? b : nullptr;
    double total = held ? p.frequency(b) : copies;
    if (Block *parent = parents[b])
      if (Block *higher = paths.climb(b, parent, total))
        site = higher;
    cost[b] = total;
    holder[b] = site;
  }
  for (Block *b : order) {
    const UseList list = own.lookup(b);
    // in preorder, what a site serves follows it directly.
    if (!sites.empty() && p.dt.dominates(sites.back().block, b))
      append(sites.back().uses, list);
    else if (Block *site = holder[b])
      sites.push({site, list});
  }
}

// The same for a function of one register, which would be computed in best for
// all uses. A block that runs much less often than that computes it again, so
// that addresses of members do not stay in registers for the cleanups of
// exceptions. The operand is live there instead, so the other uses must not
// need both: they are in one block, and none passes the result on, maybe as
// the next value of the operand. Otherwise `sites` is empty.
void Sinker::findUnarySites(Operation &op, Block *best) {
  uses.clear(), sites.clear();
  sites.push({nullptr, {}});
  DenseMap<Block *, unsigned> index;
  const double limit = p.frequency(best) * cold_ratio;
  for (Operand &use : op.results[0]->uses()) {
    Block *b = use.getReaderBlock();
    if (p.frequency(b) < limit) {
      auto [it, is_new] = index.try_emplace(b, sites.size());
      if (is_new)
        sites.push({b, {}});
      add(sites[it->second].uses, use);
    } else if (use.getEdge() || (sites[0].block && sites[0].block != b)) {
      return sites.clear();
    } else {
      sites[0] = {b, {}};
    }
  }
  if (!sites[0].block) {
    std::copy(sites.begin() + 1, sites.end(), sites.begin());
    sites.pop();
  }
}

// Move op to the first of `sites` and make a copy for each of the others. Each
// dominates its uses, so no block argument joins them, and each copy of a
// constant stays a definition that register allocation can recreate.
void Sinker::copyToSites(Operation &op) {
  if (sites[0].block != op.parent)
    moveToEnd(op, *sites[0].block);
  for (const Site &s : sites.slice(1, sites.size() - 1)) {
    Operation &copy = p.f.cloneOperation(op);
    insertAtEnd(*s.block, copy);
    visited.insert(&copy);
    for (uint32_t i = s.uses.first; i != ~0u; i = uses[i].next)
      uses[i].use->set(copy.results[uses[i].use->get()->number]);
    for (unsigned i = 0, e = op.results.size(); i != e; ++i)
      p.f.addTwin(*copy.results[i], *op.results[i]);
  }
}

void Sinker::sink(Operation &op) {
  // Whatever is not pinned has no effect but its results.
  if (!op.parent || p.isPinned(op))
    return;
  if (none_of(op.results, [](const Value *r) { return r->hasUses(); })) {
    removeOperation(op);
    return;
  }
  SmallVector<Block *, 8> use_blocks;
  bool unspillable = false;
  for (Value *r : op.results) {
    unspillable |= r->hasUses() && p.isUnspillable(r->type);
    for (Operand &use : r->uses())
      use_blocks.push_back(use.getReaderBlock());
  }
  Block *early = op.parent;
  Block *late = p.commonDominator(use_blocks);
  Block *best = paths.sinkBelow(op, late, unspillable);
  if (!unspillable && isConstant(op)) {
    findConstantSites(op);
    if (sites.size() > 1)
      return copyToSites(op);
    best = sites[0].block;
  } else if (use_blocks.size() > 1 && p.isUnary(op)) {
    findUnarySites(op, best);
    if (sites.size() > 1)
      return copyToSites(op);
  }
  if (best != early)
    moveToEnd(op, *best);
}

void Sinker::run() {
  // Readers first, since where they end up is what counts.
  for (Block *start_block : reverse(p.preorder)) {
    SmallVector<Operation *, 32> starts(start_block->operations.begin(), start_block->operations.end());
    for (Operation *start : reverse(starts))
      walkBehindNeighbours(start, visited, readers, [&](Operation &op) { sink(op); });
  }
}

// Whether two values are the same bits of registers of one class, so that one
// holding what the other holds holds all of it.
static bool sameRegisterKind(const Value &a, const Value &b) {
  return a.type.kind == Constraint::RegClass && b.type.kind == Constraint::RegClass &&
         a.type.reg_class == b.type.reg_class && a.type.sub_reg == b.type.sub_reg;
}

// An argument that every edge passes the same value is that value, and two
// arguments of a block that receive the same on every edge are one. "The
// same" counts the arguments found equal so far: the numbering is optimistic,
// so the relation follows cycles of them.
//
// Only arguments in a register class take part, each with a leader of the
// same class and bits; not those an edge passes an uncommitted arbitrary
// value, nor those of a block that skip names.
OwnedVec<EqualArgument> equalArguments(MIFunction &f, function_ref<Value *(const Value &)> get_moved,
                                       function_ref<bool(const Block &)> skip, bool any_bits) {
  auto same_kind = [&](const Value &a, const Value &b) {
    return any_bits ? a.type.kind == Constraint::RegClass && b.type.kind == Constraint::RegClass &&
                          a.type.reg_class == b.type.reg_class
                    : sameRegisterKind(a, b);
  };
  OwnedVec<Block *> order = reversePostOrder(f);
  std::vector<std::pair<Block *, SmallVector<Value *, 4>>> joined;
  IdSet tracked(f.getNumValueIds());
  for (Block *b : order) {
    if (b->ins.empty() || (skip && skip(*b)))
      continue;
    SmallVector<Value *, 4> arguments;
    for (Value *argument : b->arguments)
      if (argument->type.kind == Constraint::RegClass &&
          none_of(b->ins, [&](BlockEdge *edge) { return isArbitrary(edge->operands[argument->number]->get()); }))
        arguments.push_back(argument);
    for (Value *argument : arguments)
      tracked.insert(argument);
    if (!arguments.empty())
      joined.push_back({b, std::move(arguments)});
  }
  // The leader of each argument so far, in the order they were first numbered.
  MapVector<Value *, Value *> numbers;
  std::vector<Value *> incoming;
  // A numbering that does not settle in this many walks proves nothing.
  for (unsigned walk = 0, e = f.blocks.size() + 16; walk != e; ++walk) {
    bool changed = false;
    for (auto &[b, arguments] : joined) {
      // The arguments that receive the same on every edge; null stands for an
      // edge whose source no walk has numbered yet.
      TreeMap<std::vector<Value *>, SmallVector<Value *, 2>> joins;
      for (Value *argument : arguments) {
        incoming.clear();
        Value *first = nullptr;
        bool agree = true;
        for (BlockEdge *edge : b->ins) {
          Value *v = edge->operands[argument->number]->get();
          while (Value *moved = get_moved(*v))
            v = moved;
          Value *number = tracked.contains(v) ? numbers.lookup(v) : v;
          incoming.push_back(number);
          if (!number)
            continue;
          if (!first)
            first = number;
          else if (number != first)
            agree = false;
        }
        Value *leader = argument;
        if (first && agree && same_kind(*first, *argument)) {
          leader = first;
        } else if (arguments.size() != 1) {
          SmallVector<Value *, 2> &same = joins[incoming];
          auto it = find_if(same, [&](Value *other) { return same_kind(*other, *argument); });
          if (it != same.end())
            leader = *it;
          else
            same.push_back(argument);
        }
        Value *&number = numbers[argument];
        changed |= number != leader;
        number = leader;
      }
    }
    if (changed)
      continue;
    OwnedVec<EqualArgument> result;
    for (auto &[argument, leader] : numbers)
      if (leader != argument)
        result.push({argument, leader});
    return result;
  }
  return {};
}

// Whether b takes the results of the function, or what the unwinder passes.
static bool hasFixedArguments(const Block &b) { return &b == &b.getFunction().getExit() || b.props.landing_pad; }

// Whether two arguments of a block can be one: every edge passes both the same
// value or one of them an arbitrary value, and some edge the same.
static bool agreeButForArbitrary(const Value &a, const Value &b) {
  if (!sameRegisterKind(a, b))
    return false;
  bool same = false;
  for (BlockEdge *edge : cast<Block>(a.owner)->ins) {
    const Value *in_a = edge->operands[a.number]->get();
    const Value *in_b = edge->operands[b.number]->get();
    if (in_a == in_b)
      same = true;
    else if (!isArbitrary(in_a) && !isArbitrary(in_b))
      return false;
  }
  return same;
}

// The unrolled loop and its remainder pass the values of the last iteration
// both to the code after the loop and to the next loop. An edge around the
// first loop has a value for only one of the two, and an arbitrary one takes
// what the other argument gets, so that one register serves both.
static void joinArbitraryArguments(Block &b) {
  SmallVector<Value *, 8> partial;
  for (Value *argument : b.arguments)
    if (argument->type.kind == Constraint::RegClass &&
        any_of(b.ins, [&](BlockEdge *edge) { return isArbitrary(edge->operands[argument->number]->get()); }))
      partial.push_back(argument);
  for (Value *argument : partial) {
    auto it = find_if(b.arguments,
                      [&](Value *other) { return other != argument && agreeButForArbitrary(*argument, *other); });
    if (it == b.arguments.end())
      continue;
    Value &leader = **it;
    // Each arbitrary value has one reader, an edge into b.
    SmallVector<Operation *, 4> unread;
    for (BlockEdge *edge : b.ins) {
      Operand &into = *edge->operands[leader.number];
      Operand &from = *edge->operands[argument->number];
      if (into.get() == from.get())
        continue;
      if (isArbitrary(into.get())) {
        unread.push_back(into.get()->getDefiningOperation());
        into.set(from.get());
      } else {
        unread.push_back(from.get()->getDefiningOperation());
      }
    }
    argument->replaceAllUsesWith(leader);
    b.getFunction().addTwin(*argument, leader);
    removeBlockArgument(*argument);
    for (Operation *op : unread)
      removeOperation(*op);
  }
}

// Replace every block argument that equals another value by that value and
// remove it; whether any went. What only fed a removed argument is left
// without a use.
static bool mergeEqualArguments(MIFunction &f, const CSEPolicy &policy) {
  OwnedVec<EqualArgument> leaders =
      equalArguments(f, [&](const Value &v) { return policy.getMoved(v); }, hasFixedArguments);
  for (auto [argument, leader] : leaders) {
    argument->replaceAllUsesWith(*leader);
    f.addTwin(*argument, *leader);
  }
  for (auto [argument, leader] : leaders)
    removeBlockArgument(*argument);
  return !leaders.empty();
}

void placeOperations(MIFunction &f, const CFGInfo &cfg, const RegUnits &unspillable, CSEPolicy &policy) {
  for (Block *b : f.blocks)
    if (!hasFixedArguments(*b))
      joinArbitraryArguments(*b);

  Placement p(f, cfg, unspillable);
  Block &entry = f.getEntry();
  // Where each operation is now: its block and the place there.
  IdMap<std::pair<Block *, unsigned>> original(f.getNumOperationIds());
  for (Block *b : f.blocks)
    for (unsigned i = 0, e = b->operations.size(); i != e; ++i)
      original[b->operations[i]] = {b, i}, p.loc_blocks[b->operations[i]] = b;

  // An uncommitted arbitrary value is read once, in its block, and is never
  // live. Park each in the entry block, pinned, so that its reader moves as if
  // it read nothing.
  OwnedVec<Operation *> parked_order;
  for (Block *b : f.blocks)
    for (Operation *op : b->operations)
      if (op->name == &GenericOp::arbitrary && !op->results.empty() && op->results[0]->getNumUses() == 1 &&
          isArbitrary(op->results[0]))
        parked_order.push(op);
  for (Operation *op : parked_order) {
    ArenaVector<Operation *> &ops = op->parent->operations;
    ops.erase(find(ops, op) - ops.begin());
    entry.operations.insert(f.alloc, 0, op);
    op->parent = &entry;
    p.parked.insert(op);
  }

  p.preorder = p.dt.getPreorder();
  p.pre.assign(f.getNumBlockNumbers(), 0);
  for (unsigned i = 0, e = p.preorder.size(); i != e; ++i)
    p.pre[p.preorder[i]->number] = i;
  p.hoist();
  // Code in a block that only passes on a critical edge runs its jump too,
  // which costs nothing while the block stays empty. Not for the one way into
  // a loop from outside, which layout puts in front of the loop.
  for (Block *b : f.blocks) {
    if (b->operations.size() != 1 || b->getTerminator()->name->shape != ControlFlow::Jump || b->ins.size() != 1 ||
        b->ins[0]->source->outs.size() == 1)
      continue;
    Block *dest = b->outs[0]->dest;
    if (any_of(dest->ins, [&](BlockEdge *in) { return in->source != b && !p.dt.dominates(dest, in->source); }))
      p.frequencies.set(*b, 2 * p.frequency(b));
  }
  PathMinimum paths(p);
  auto merge = [&] {
    PlacementCSE cse(p, policy, paths);
    eliminateCommonSubexpressions(p.dt, p.preorder, cse);
  };
  merge();
  // Operations merged into one make the arguments they were passed to equal,
  // and an argument replaced by what it holds lets its readers go further up
  // and meet others.
  if (mergeEqualArguments(f, policy)) {
    p.hoist();
    merge();
  }
  Sinker(p, paths).run();

  // Each parked value joins its reader, wherever that went, and so stays
  // uncommitted; one whose reader is gone goes as well.
  for (Operation *op : parked_order) {
    Value &result = *op->results[0];
    if (!result.hasUses())
      removeOperation(*op);
    else if (Operand *use = result.getSingleUse())
      moveToEnd(*op, *use->getReaderBlock());
  }

  // The scheduler keeps the order it finds where it has a choice, so what
  // stayed in its block gets its order back; what arrived follows.
  for (Block *b : f.blocks) {
    auto rank = [&](const Operation *op) -> std::pair<unsigned, unsigned> {
      if (op->hasTrait(Trait::Terminator))
        return {2, 0};
      auto [home, place] = original.lookup(op);
      return home == b ? std::pair(0u, place) : std::pair(1u, 0u);
    };
    stable_sort(b->operations, [&](const Operation *a, const Operation *c) { return rank(a) < rank(c); });
    // `b` can run without the block that the location is from: a breakpoint there would stop for code that is not
    // reached, maybe in an inlined call that is not made.
    for (Operation *op : b->operations)
      if (const Block *from = p.loc_blocks.lookup(op); from && !p.dt.dominates(from, b))
        op->loc = 0;
  }
}
} // namespace lamvil::mir
