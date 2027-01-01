//===- Layout.cpp - The order of blocks -----------------------------------===//
// blocks are linked into chains, the most frequent edges first, and the chains
// are placed behind each other. Then each loop is made contiguous and rotated,
// so that the fewest branches within it are taken.
#include "Machine/Layout.h"
#include "Machine/Passes.h"
#include <functional>
#include <queue>

namespace lamvil::mir {
// How much more frequent than the other edges into a block an edge has to be
// to move the blocks between its ends out of the way.
constexpr double join_odds = 4;
// Of the frequency of the entry or a loop: what is less is cold.
constexpr double cold = 0.2;
// A loop with this many iterations per entry is worth falling through padding.
constexpr double padded_iterations = 8;
// How many blocks in front of a block are looked at, for the time of compilation.
constexpr size_t max_run = 100;
// What a loop of 32 bytes has room for.
constexpr size_t small_loop_size = 8;

namespace {
// An edge that can fall through.
struct LayoutEdge {
  Block *from, *to;
  double frequency;
  // Negative if the edge leaves a loop, the more so the hotter the loop is.
  double exit_penalty = 0;
  // The next edge into `to`.
  uint32_t next_in;
  bool is_hottest_in = false, is_diamond = false, is_rejected = false;
};
constexpr uint32_t none = ~0u;

class BlockLayout {
  using Order = std::vector<Block *>;

  MIFunction &f;
  Temp &temp;
  const CFGInfo &cfg;
  const LoopTree &loops;
  const std::vector<Block *> &forwards;
  uint32_t symbol;

  // By source, in reverse postorder, and the last of a block first: the one
  // not taken wins a tie.
  Vec<LayoutEdge> edges;
  // By Block::Number.
  Vec<uint32_t> first_out, first_in, position;
  Vec<Block *> next, prev;
  // By Loop::Number: whether the function calls itself in it.
  Vec<bool> is_recursive;

  Block *target(const BlockEdge &e) const { return forwards[e.dest->number]; }
  double weight(const Block &b) const { return cfg.frequencies.get(b); }
  double weight(const Block &b, unsigned out) const { return weight(b) * cfg.probabilities.get(b)[out]; }
  const Loop &loopOf(const Block &b) const { return *loops.getLoopFor(b); }
  Block *headerOf(const Loop &l) const { return forwards[l.getHeader()->number]; }
  static bool canFallThrough(const Block &b, unsigned out);
  bool hasEdge(const Block &from, const Block &to) const {
    return std::any_of(from.outs.begin(), from.outs.end(), [&](BlockEdge *e) { return target(*e) == &to; });
  }
  // How often `from` falls into `to` if that is next, negative if it cannot.
  double fallFrequency(const Block *from, const Block &to) const;
  ArrayRef<LayoutEdge> outs(const Block &b) const {
    return {edges.begin() + first_out[b.number], edges.begin() + first_out[b.number + 1]};
  }

  void findEdges(ArrayRef<Block *> blocks);
  void keepDiamond(const Block &b);
  const LayoutEdge *edgeBlock(const Block &b) const;
  bool keepsJoinOrder(const LayoutEdge &e) const;
  bool wantsTop(const Block &b, const Loop &l) const;
  bool closesRing(const LayoutEdge &e) const;
  bool latchYields(const Block &b, Block &header, const Vec<bool> &is_placed) const;
  void link();
  Order place(size_t num_blocks);
  Order compactLoops(const Order &placed);
  const Block *runInto(const Block &b, const std::function<bool(const Block &)> &is_pending) const;
  struct BranchCost {
    double inside = 0, outside = 0, not_taken = 0;
  };
  BranchCost branchCost(const Block &b, const Block *following, const Loop &l) const;
  void rotate(Order &order, ArrayRef<uint32_t> ends, const Loop &l);
  void align(Layout &layout) const;

public:
  BlockLayout(MIFunction &f, const CFGInfo &cfg, const std::vector<Block *> &forwards, uint32_t symbol)
      : f(f), temp(f.alloc.temp), cfg(cfg), loops(cfg.loops), forwards(forwards), symbol(symbol) {}
  Layout run();
};
} // namespace

bool BlockLayout::canFallThrough(const Block &b, unsigned out) {
  switch (b.operations.back()->name->shape) {
  case ControlFlow::Jump:
  case ControlFlow::Conditional:
    return true;
  case ControlFlow::Invoke:
    return out == 0;
  default:
    return false;
  }
}

double BlockLayout::fallFrequency(const Block *from, const Block &to) const {
  double result = -1;
  if (from)
    for (unsigned i = 0; i != from->outs.size(); ++i)
      if (target(*from->outs[i]) == &to && canFallThrough(*from, i))
        result = std::max(result, weight(*from, i));
  return result;
}

//===----------------------------------------------------------------------===//
// Chains
//===----------------------------------------------------------------------===//

void BlockLayout::findEdges(ArrayRef<Block *> blocks) {
  unsigned num_numbers = f.getNumBlockNumbers();
  first_in.assign(temp, num_numbers, none);
  // Of consecutive numbers, for outs().
  first_out.assign(temp, num_numbers + 1, 0);
  for (Block *b : f.blocks)
    if (forwards[b->number] == b && position[b->number] != none)
      for (unsigned i = b->outs.size(); i--;) {
        Block *to = target(*b->outs[i]);
        if (canFallThrough(*b, i) && to != &f.getExit() && to != b && to != &f.getEntry())
          ++first_out[b->number + 1];
      }
  for (unsigned i = 0; i != num_numbers; ++i)
    first_out[i + 1] += first_out[i];
  edges.extend(temp, first_out[num_numbers]);
  for (Block *b : blocks) {
    uint32_t at = first_out[b->number];
    for (unsigned i = b->outs.size(); i--;) {
      Block *to = target(*b->outs[i]);
      if (!canFallThrough(*b, i) || to == &f.getExit() || to == b || to == &f.getEntry())
        continue;
      LayoutEdge &e = edges[at];
      e = {.from = b, .to = to, .frequency = weight(*b, i), .next_in = first_in[to->number]};
      if (loopOf(*b).depth > loopOf(*to).depth)
        e.exit_penalty = e.frequency - weight(*b);
      first_in[to->number] = at++;
    }
  }
  // An edge into a loop does not compete with those from its latches.
  for (Block *b : blocks) {
    LayoutEdge *hottest = nullptr;
    for (uint32_t i = first_in[b->number]; i != none; i = edges[i].next_in)
      if (LayoutEdge &e = edges[i];
          loopOf(*e.from).depth >= loopOf(*b).depth && (!hottest || e.frequency >= hottest->frequency))
        hottest = &e;
    if (hottest)
      hottest->is_hottest_in = true;
  }
}

// Of the arms of a simple diamond, the more frequent one goes next to the join.
void BlockLayout::keepDiamond(const Block &b) {
  if (b.outs.size() != 2 || outs(b).size() != 2)
    return;
  uint32_t second = first_out[b.number], first = second + 1;
  auto arm = [&](uint32_t i) {
    const Block &x = *edges[i].to;
    return x.outs.size() == 1 && outs(x).size() == 1 && edges[first_in[x.number]].next_in == none &&
                   &loopOf(x) == &loopOf(b)
               ? first_out[x.number]
               : none;
  };
  uint32_t arms[] = {arm(first), arm(second)};
  if (arms[0] == none || arms[1] == none || edges[first].to == edges[second].to)
    return;
  const Block &join = *edges[arms[0]].to;
  uint32_t in = first_in[join.number];
  if (edges[arms[1]].to != &join || &join == &b || &loopOf(join) != &loopOf(b) ||
      edges[edges[in].next_in].next_in != none)
    return;
  bool is_first = edges[first].frequency > edges[second].frequency;
  LayoutEdge &likely = edges[is_first ? first : second], &other = edges[is_first ? second : first];
  if (likely.frequency > join_odds * other.frequency)
    return;
  edges[arms[!is_first]].is_diamond = true;
  edges[arms[is_first]].is_rejected = likely.is_rejected = true;
}

// The edge out of `b` if `b` is only there for an edge into it: a branch to
// it is one to where it jumps.
const LayoutEdge *BlockLayout::edgeBlock(const Block &b) const {
  uint32_t in = first_in[b.number];
  if (in == none || edges[in].next_in != none || b.outs.size() != 1 || outs(b).size() != 1)
    return nullptr;
  for (const Operation *op : ArrayRef<Operation *>(b.operations).drop_back())
    if (op->results.size() != 1 || op->operands.size() > 1 || op->hasTrait(Trait::Clobbers) ||
        op->results[0]->type.isState() || (op->operands.size() && op->operands[0]->get()->type.isState()))
      return nullptr;
  return &outs(b)[0];
}

// Whether `e` may put its target, a join, in front of the other blocks that
// lead to it. They would have to jump back.
bool BlockLayout::keepsJoinOrder(const LayoutEdge &e) const {
  const Block *from = e.from;
  const LayoutEdge *bypass = &e;
  double frequency = e.frequency;
  if (from->outs.size() == 1) {
    if (edgeBlock(*from) != &e)
      return true;
    const LayoutEdge &in = edges[first_in[from->number]];
    if (in.from->outs.size() == 1)
      return true;
    from = in.from;
    frequency = in.frequency;
  } else if (const LayoutEdge *through = edgeBlock(*e.to)) {
    bypass = through;
  }
  const Block &join = *bypass->to;
  const Loop &loop = loopOf(*from), &join_loop = loopOf(join);
  if (&join_loop != &loop && !(join_loop.parent == &loop && join_loop.getHeader() == &join))
    return true;
  uint32_t begin = position[from->number], end = position[join.number], count = 0;
  for (uint32_t i = first_in[join.number]; i != none && count != 1000; i = edges[i].next_in, ++count) {
    const LayoutEdge &other = edges[i];
    uint32_t p = position[other.from->number];
    if (&other != bypass && begin < p && p < end && &loopOf(*other.from) == &loop &&
        frequency <= join_odds * other.frequency)
      return false;
  }
  return true;
}

// Whether `b` is a latch of `l` that competes with another block of the loop
// for falling out of the header. Above the header it need not.
bool BlockLayout::wantsTop(const Block &b, const Loop &l) const {
  Block *header = headerOf(l);
  return &b != header && hasEdge(b, *header) && hasEdge(*header, b) &&
         std::any_of(header->outs.begin(), header->outs.end(), [&](BlockEdge *e) {
           Block *to = target(*e);
           return to != &b && to != &f.getExit() && loops.contains(l, *to);
         });
}

// Whether `e` leads from a header to a latch that wants to be above it and is
// already linked to it.
bool BlockLayout::closesRing(const LayoutEdge &e) const {
  const Loop &l = loopOf(*e.to);
  if (headerOf(l) != e.from || !wantsTop(*e.to, l))
    return false;
  for (Block *b = e.to; b; b = next[b->number])
    if (b == e.from)
      return true;
  return false;
}

void BlockLayout::link() {
  Vec<uint32_t> sorted;
  for (uint32_t i = 0; i != edges.size(); ++i)
    if (const LayoutEdge &e = edges[i]; !e.is_rejected && (e.is_diamond || keepsJoinOrder(e)))
      sorted.push(temp, i);
  auto comes_before = [&](uint32_t a, uint32_t b) {
    const LayoutEdge &x = edges[a], &y = edges[b];
    return std::tuple(-x.frequency, position[x.from->number], a) <
           std::tuple(-y.frequency, position[y.from->number], b);
  };
  std::sort(sorted.begin(), sorted.end(), comes_before);

  auto is_free = [&](const LayoutEdge &e) { return !next[e.from->number] && !prev[e.to->number]; };
  auto connect = [&](const LayoutEdge &e) { next[e.from->number] = e.to, prev[e.to->number] = e.from; };
  for (uint32_t n : sorted)
    if (const LayoutEdge &e = edges[n]; e.is_hottest_in && e.from->outs.size() == 1 && is_free(e))
      connect(e);

  // One exit for each loop, the hottest loop first.
  Vec<uint32_t> exits;
  for (uint32_t n : sorted)
    if (edges[n].exit_penalty < 0)
      exits.push(temp, n);
  std::stable_sort(exits.begin(), exits.end(),
                   [&](uint32_t a, uint32_t b) { return edges[a].exit_penalty < edges[b].exit_penalty; });
  Vec<bool> has_exit(temp, loops.getNumLoops(), false);
  for (uint32_t n : exits) {
    const LayoutEdge &e = edges[n];
    const Loop *l = &loopOf(*e.from);
    if (!is_free(e) || has_exit[l->number] || (!is_recursive[l->number] && wantsTop(*e.from, *l)))
      continue;
    connect(e);
    for (; l && !loops.contains(*l, *e.to); l = l->parent)
      has_exit[l->number] = true;
  }

  SmallVector<uint32_t, 8> waiting;
  for (uint32_t n : sorted)
    if (const LayoutEdge &e = edges[n]; is_free(e)) {
      if (closesRing(e))
        waiting.push_back(n);
      else
        connect(e);
    }
  for (uint32_t n : waiting)
    if (is_free(edges[n]))
      connect(edges[n]);
}

//===----------------------------------------------------------------------===//
// Placement
//===----------------------------------------------------------------------===//

// Whether `b`, a branch in front of a loop, may fall into its `header`
// instead of the latch linked to it. Rotation decides later which is on top.
bool BlockLayout::latchYields(const Block &b, Block &header, const Vec<bool> &is_placed) const {
  const Loop &l = loopOf(header);
  const Block *latch = prev[header.number], *after = next[header.number];
  return b.outs.size() > 1 &&
         std::any_of(b.outs.begin(), b.outs.end(), [&](BlockEdge *e) { return target(*e) != &header; }) &&
         headerOf(l) == &header && !is_recursive[l.number] && !is_placed[latch->number] && loops.contains(l, *latch) &&
         after && !loops.contains(l, *after) && !loops.contains(l, b);
}

// The chains, from that of the entry, each followed by one that its end leads
// to or else by the hottest one that a placed block leads to.
BlockLayout::Order BlockLayout::place(size_t num_blocks) {
  Order placed;
  placed.reserve(num_blocks);
  Vec<bool> is_placed(temp, f.getNumBlockNumbers(), false);
  Vec<Block *> heads(temp, f.getNumBlockNumbers(), nullptr), path;
  using Candidate = std::tuple<double, uint32_t, Block *>;
  std::priority_queue<Candidate, std::vector<Candidate>, std::greater<>> chains;
  uint32_t num_found = 0;
  for (Block *b = &f.getEntry(); b;) {
    is_placed[b->number] = true;
    placed.push_back(b);
    for (BlockEdge *e : b->outs) {
      Block *to = target(*e), *head = to;
      if (to == &f.getExit() || is_placed[to->number])
        continue;
      path.clear();
      while (prev[head->number] && !is_placed[head->number] && !heads[head->number]) {
        path.push(temp, head);
        Block *before = prev[head->number];
        if (before == to) {
          // A ring.
          next[before->number] = prev[head->number] = nullptr;
          break;
        }
        head = before;
      }
      if (heads[head->number])
        head = heads[head->number];
      path.push(temp, to);
      for (Block *x : path)
        heads[x->number] = head;
      if (!is_placed[head->number])
        chains.push({-weight(*head), num_found++, head});
    }
    if (Block *following = next[b->number]) {
      b = following;
      continue;
    }
    Block *best = nullptr;
    for (unsigned i = 0; i != b->outs.size(); ++i) {
      Block *to = target(*b->outs[i]);
      if (canFallThrough(*b, i) && to != &f.getExit() && !is_placed[to->number] &&
          (!prev[to->number] || latchYields(*b, *to, is_placed)) && (!best || weight(*to) > weight(*best)))
        best = to;
    }
    if (best) {
      if (Block *latch = prev[best->number])
        next[latch->number] = nullptr;
      next[b->number] = best;
      prev[best->number] = b;
    }
    for (b = best; !b && !chains.empty(); chains.pop())
      if (Block *head = std::get<Block *>(chains.top()); !is_placed[head->number])
        b = head;
  }
  assert(placed.size() == num_blocks);
  return placed;
}

//===----------------------------------------------------------------------===//
// Loops
//===----------------------------------------------------------------------===//

// The first of the pending blocks that fall into each other and at last into `b`, or `b` if they form a ring with it.
const Block *BlockLayout::runInto(const Block &b, const std::function<bool(const Block &)> &is_pending) const {
  SmallVector<const Block *, 16> run;
  run.push_back(&b);
  while (run.size() != max_run) {
    const Block *before = nullptr;
    double best = 0;
    for (uint32_t i = first_in[run.back()->number]; i != none; i = edges[i].next_in) {
      const Block *from = edges[i].from, *after = next[from->number];
      if (edges[i].frequency > best && is_pending(*from) &&
          (after == run.back() || !after || !is_pending(*after) || fallFrequency(from, *after) < 0))
        before = from, best = edges[i].frequency;
    }
    if (before == &b)
      return &b;
    if (!before || contains(run, before))
      break;
    run.push_back(before);
  }
  return run.back();
}

// Puts the blocks of each loop next to each other, in the order of `placed`.
// A loop is one member of the loop around it.
BlockLayout::Order BlockLayout::compactLoops(const Order &placed) {
  struct Member {
    Block *block;
    const Loop *loop;
    bool is_taken = false;
  };
  std::vector<OwnedVec<Member>> members(loops.getNumLoops());
  for (Block *b : placed) {
    const Loop *l = &loopOf(*b);
    for (Member m{b, nullptr}; l; m = {nullptr, l}, l = l->parent) {
      bool is_new = members[l->number].empty();
      members[l->number].push(m);
      if (!is_new)
        break;
    }
  }
  // Neighbours in the greedy order.
  next.assign(temp, next.size(), nullptr);
  prev.assign(temp, prev.size(), nullptr);
  for (size_t i = 1; i < placed.size(); ++i)
    next[placed[i - 1]->number] = placed[i], prev[placed[i]->number] = placed[i - 1];

  std::vector<Order> orders(loops.getNumLoops());
  struct Place {
    uint32_t loop, member;
  };
  // By the number of its first block.
  Vec<Place> heads(temp, f.getNumBlockNumbers(), {none, 0});
  Vec<uint32_t> ends;
  // A loop comes behind those around it.
  for (uint32_t i = loops.getNumLoops(); i--;) {
    OwnedVec<Member> &pending = members[i];
    if (pending.empty())
      continue;
    Order &order = orders[i];
    ends.clear();
    for (uint32_t j = 0; j != pending.size(); ++j)
      heads[(pending[j].block ? pending[j].block : orders[pending[j].loop->number].front())->number] = {i, j};
    for (uint32_t first = 0, chosen = none;;) {
      while (first != pending.size() && pending[first].is_taken)
        ++first;
      if (first == pending.size())
        break;
      if (chosen == none) {
        const Block &front =
            pending[first].block ? *pending[first].block : *orders[pending[first].loop->number].front();
        const Block *start = &front;
        if (order.empty() || fallFrequency(order.back(), front) < 0)
          start = runInto(front, [&](const Block &b) {
            const auto [scope, number] = heads[b.number];
            return scope == i && !pending[number].is_taken && pending[number].block;
          });
        chosen = heads[start->number].member;
      }
      Member &m = pending[chosen];
      m.is_taken = true;
      if (m.block)
        order.push_back(m.block);
      else
        order.insert(order.end(), orders[m.loop->number].begin(), orders[m.loop->number].end());
      ends.push(temp, order.size());

      // What the last block falls into is next, unless the block in front of it
      // in the greedy order falls into it.
      Block &tail = *order.back();
      while (first != pending.size() && pending[first].is_taken)
        ++first;
      chosen = none;
      double best = m.block ? 0 : -1;
      for (unsigned j = 0; j != tail.outs.size(); ++j) {
        Block *to = target(*tail.outs[j]);
        auto [scope, number] = heads[to->number];
        if (!canFallThrough(tail, j) || scope != i || pending[number].is_taken)
          continue;
        if (m.block && number == first) {
          chosen = none;
          break;
        }
        double w = weight(tail, j);
        const Block *before = prev[to->number];
        if (w > best && (before == &tail || fallFrequency(before, *to) <= (m.block ? -1 : w)))
          chosen = number, best = w;
      }
    }
    const Loop &l = loops.getLoop(i);
    // A function that calls itself in a loop enters it as often as it iterates.
    if (l.parent && !is_recursive[i] && !loops.contains(l, f.getEntry()))
      rotate(order, {ends.begin(), ends.end()}, l);
  }
  return std::move(orders[0]);
}

// How often the branches at the end of `b` are taken, to blocks of `l` and
// to others, and not taken, if `following` is next.
BlockLayout::BranchCost BlockLayout::branchCost(const Block &b, const Block *following, const Loop &l) const {
  BranchCost cost;
  auto take = [&](unsigned out) {
    const Block *to = target(*b.outs[out]);
    (loops.contains(l, *to) ? cost.inside : cost.outside) += weight(b, out);
  };
  switch (b.operations.back()->name->shape) {
  case ControlFlow::Conditional:
    if (target(*b.outs[0]) != target(*b.outs[1])) {
      bool is_inverted = target(*b.outs[0]) == following;
      cost.not_taken = weight(b, !is_inverted);
      take(is_inverted);
      if (!is_inverted && target(*b.outs[1]) != following)
        take(1);
      break;
    }
    if (target(*b.outs[0]) != following)
      take(1);
    [[fallthrough]];
  case ControlFlow::Jump:
  case ControlFlow::Invoke:
    if (target(*b.outs[0]) != following)
      take(0);
    break;
  default:
    break;
  }
  return cost;
}

// Rotates the `order` of the blocks of `l`, whose members have these \p
// ends, so that the fewest branches are taken in the loop, then into it and
// out of it, then the fewest are not taken.
void BlockLayout::rotate(Order &order, ArrayRef<uint32_t> ends, const Loop &l) {
  auto is_inside = [&](const Block *b) { return b && loops.contains(l, *b); };
  using Key = std::array<double, 4>;
  Key base{};
  Vec<BranchCost> costs;
  for (uint32_t end : ends) {
    costs.push(temp, branchCost(*order[end - 1], order[end % order.size()], l));
    base[0] += costs.back().inside, base[1] += costs.back().outside, base[2] += costs.back().not_taken;
  }
  double tolerance = 1e-9 * std::max(1.0, base[0] + base[1] + base[2]);
  auto is_less = [&](const Key &a, const Key &b) {
    for (size_t i = 0; i != a.size(); ++i)
      if (std::abs(a[i] - b[i]) > tolerance)
        return a[i] < b[i];
    return false;
  };
  // The exit of the greedy order wins a tie.
  uint32_t preferred = order.size();
  double best_exit = -1;
  for (uint32_t end : ends)
    if (Block *tail = order[end - 1], *following = next[tail->number]; following && !is_inside(following))
      if (double w = fallFrequency(tail, *following); w > best_exit)
        preferred = end, best_exit = w;

  Key best;
  uint32_t best_cut = none;
  for (uint32_t i = 0; i != ends.size(); ++i) {
    uint32_t cut = ends[i] % order.size();
    Block &tail = *order[ends[i] - 1], &first = *order[cut];
    const Block *outside = nullptr;
    double exit = -1, entry = 0;
    for (unsigned j = 0; j != tail.outs.size(); ++j)
      if (Block *to = target(*tail.outs[j]); canFallThrough(tail, j) && !is_inside(to) && weight(tail, j) > exit)
        outside = to, exit = weight(tail, j);
    // Unless greedy placement put something else there.
    for (uint32_t j = first_in[first.number]; j != none; j = edges[j].next_in) {
      const LayoutEdge &e = edges[j];
      Block *following = next[e.from->number];
      if (!is_inside(e.from) && !(following && !is_inside(following) && fallFrequency(e.from, *following) >= 0))
        entry = std::max(entry, e.frequency);
    }
    BranchCost cost = branchCost(tail, outside, l);
    Key key = {base[0] - costs[i].inside + cost.inside, base[1] - costs[i].outside + cost.outside - entry,
               base[2] - costs[i].not_taken + cost.not_taken, -weight(first)};
    if (best_cut == none || is_less(key, best))
      best = key, best_cut = cut;
    else if (cut == preferred % order.size() && !is_less(best, key))
      best_cut = cut;
  }
  std::rotate(order.begin(), order.begin() + best_cut, order.end());
}

// Aligns the blocks in loops that are mostly jumped to.
void BlockLayout::align(Layout &layout) const {
  const Order &order = layout.order;
  layout.alignments.assign(order.size(), 1);
  double entry = weight(*order[0]);
  for (size_t i = 1; i < order.size(); ++i) {
    const Block &b = *order[i];
    const Loop &l = loopOf(b);
    double w = weight(b);
    if (!l.depth || w < entry * cold || w < weight(*l.getHeader()) * cold)
      continue;
    double fallen = std::max(0.0, fallFrequency(order[i - 1], b));
    bool is_innermost = std::none_of(l.members.begin(), l.members.end(), [](auto &m) { return m.l; });
    if (fallen > std::min(w * cold, entry)) {
      if (is_innermost && headerOf(l) == &b && fallen * padded_iterations <= w)
        layout.alignments[i] = 16;
      continue;
    }
    layout.alignments[i] = 16;
    if (!is_innermost || loops.contains(l, *order[i - 1]))
      continue;
    size_t size = 0, end = i;
    bool has_call = false;
    for (; end != order.size() && loops.contains(l, *order[end]); ++end)
      for (const Operation *op : order[end]->operations) {
        size += !op->hasTrait(Trait::NoCode);
        has_call |= op->hasTrait(Trait::Call);
      }
    if (size <= small_loop_size && !has_call)
      layout.alignments[i] = 32;
  }
}

Layout BlockLayout::run() {
  unsigned num_numbers = f.getNumBlockNumbers();
  position.assign(temp, num_numbers, none);
  Vec<Block *> stack, blocks;
  stack.push(temp, &f.getEntry());
  position[f.getEntry().number] = 0;
  while (!stack.empty()) {
    Block *b = stack.pop();
    for (BlockEdge *e : b->outs)
      if (Block *to = target(*e); position[to->number] == none && to != &f.getExit()) {
        position[to->number] = 0;
        stack.push(temp, to);
      }
  }
  for (Block *b : cfg.reverse_post_order)
    if (position[b->number] != none) {
      position[b->number] = blocks.size();
      blocks.push(temp, b);
    }
  if (blocks.size() == 1) {
    temp.reset();
    return {{&f.getEntry()}, {1}};
  }

  is_recursive.assign(temp, loops.getNumLoops(), false);
  for (Block *b : blocks)
    for (const Operation *op : b->operations)
      if (op->hasTrait(Trait::Call))
        if (const OperandSpec *callee = op->name->findSpec(OperandSpec::CallTarget);
            callee && op->props[callee->field].address.address.symbol == symbol)
          for (const Loop *l = &loopOf(*b); l; l = l->parent)
            is_recursive[l->number] = true;
  findEdges({blocks.begin(), blocks.end()});
  for (Block *b : blocks)
    keepDiamond(*b);
  next.assign(temp, num_numbers, nullptr);
  prev.assign(temp, num_numbers, nullptr);
  link();
  Layout layout;
  layout.order = place(blocks.size());
  if (loops.getNumLoops() != 1)
    layout.order = compactLoops(layout.order);
  align(layout);
  temp.reset();
  return layout;
}

Layout layOutBlocks(MIFunction &f, const CFGInfo &cfg, const std::vector<Block *> &forwards, uint32_t symbol) {
  return BlockLayout(f, cfg, forwards, symbol).run();
}
} // namespace lamvil::mir
