//===- Analysis.cpp - Dominators, loops and block frequencies -------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
#include "Machine/Analysis.h"

namespace lamvil::mir {
// Cooper, Harvey and Kennedy: A Simple, Fast Dominance Algorithm.
DomTree::DomTree(ArrayRef<Block *> reverse_post_order) {
  Block *entry = reverse_post_order[0];
  nodes.assign(entry->getFunction().getNumBlockNumbers(), {});
  OwnedVec<unsigned> order, i_doms;
  order.assign(nodes.size(), 0);
  i_doms.assign(reverse_post_order.size(), ~0u);
  for (unsigned i = 0, e = reverse_post_order.size(); i != e; ++i) {
    order[reverse_post_order[i]->number] = i;
    nodes[reverse_post_order[i]->number].b = reverse_post_order[i];
  }
  i_doms[0] = 0;
  for (bool changed = true; changed;) {
    changed = false;
    for (unsigned i = 1, e = reverse_post_order.size(); i != e; ++i) {
      unsigned fresh = ~0u;
      for (const BlockEdge *edge : reverse_post_order[i]->ins) {
        unsigned p = order[edge->source->number];
        if (!nodes[edge->source->number].b || i_doms[p] == ~0u)
          continue;
        while (fresh != ~0u && fresh != p)
          (fresh > p ? fresh : p) = i_doms[std::max(fresh, p)];
        fresh = p;
      }
      changed |= i_doms[i] != fresh;
      i_doms[i] = fresh;
    }
  }
  // Children in reverse postorder, as lists.
  OwnedVec<unsigned> first, next;
  first.assign(reverse_post_order.size(), ~0u), next.assign(reverse_post_order.size(), ~0u);
  for (unsigned i = reverse_post_order.size(); --i;) {
    next[i] = first[i_doms[i]];
    first[i_doms[i]] = i;
  }
  preorder.reserve(reverse_post_order.size());
  unsigned clock = 0;
  for (unsigned i = 0;;) {
    Node &n = nodes[reverse_post_order[i]->number];
    preorder.push(n.b);
    n.in = clock++;
    if (i) {
      n.i_dom = &nodes[reverse_post_order[i_doms[i]]->number];
      n.level = n.i_dom->level + 1;
    }
    if (first[i] != ~0u) {
      i = first[i];
      continue;
    }
    for (;; i = i_doms[i]) {
      nodes[reverse_post_order[i]->number].out = clock++;
      if (!i)
        return;
      if (next[i] != ~0u)
        break;
    }
    i = next[i];
  }
}

Block *DomTree::findNearestCommonDominator(const Block *a, const Block *b) const {
  const Node *n = getNode(a), *other = getNode(b);
  // Mostly one of them dominates the other.
  if (other->in < n->in)
    std::swap(n, other);
  while (n->out < other->out)
    n = n->i_dom;
  return n->b;
}

// A depth-first walk from roots, each in turn, along the successors that
// allowed admits. Seen marks the blocks reached, by number. Calls `enter` in
// preorder and `leave` in postorder.
template <class Allowed, class Enter, class Leave>
static void walkBlocks(ArrayRef<Block *> roots, Allowed allowed, Vec<bool> &seen, Enter enter, Leave leave) {
  SmallVector<std::pair<Block *, unsigned>, 16> stack;
  for (Block *root : roots) {
    if (seen[root->number])
      continue;
    seen[root->number] = true;
    enter(root);
    stack.push_back({root, 0});
    while (!stack.empty()) {
      Block *b = stack.back().first;
      unsigned &next = stack.back().second;
      Block *found = nullptr;
      while (next != b->outs.size()) {
        Block *succ = b->outs[next++]->dest;
        if (!seen[succ->number] && allowed(*succ)) {
          found = succ;
          break;
        }
      }
      if (!found) {
        leave(b);
        stack.pop_back();
        continue;
      }
      seen[found->number] = true;
      enter(found);
      stack.push_back({found, 0});
    }
  }
}

LoopTree::LoopTree(MIFunction &f) {
  unsigned num_numbers = f.getNumBlockNumbers();
  // Not reset here, as the caller can have arrays in it.
  Temp &temp = f.alloc.temp;
  Vec<bool> seen(temp, num_numbers, false);
  // The blocks of the sets that are still to be split. Those of the last set are at the end.
  Vec<Block *> waiting;
  Block *entry = &f.getEntry();
  walkBlocks(
      ArrayRef<Block *>(&entry, 1), [](Block &) { return true; }, seen, [&](Block *b) { waiting.push(temp, b); },
      [](Block *) {});

  // The component of each block of the set that is being split.
  constexpr unsigned no_component = ~0u;
  Vec<unsigned> component(temp, num_numbers, no_component);
  Vec<bool> allowed(temp, num_numbers, false);
  Vec<Block *> remaining, post, stack;
  // A loop, and where its set begins in `waiting`.
  struct Part {
    Loop *parent;
    uint32_t begin;
  };
  Vec<Part> worklist;
  // Where the members of each component begin in `members`.
  Vec<unsigned> begins;
  Vec<Block *> members;
  loops.emplace_back();
  // What the walk does not reach, the exit, is in no loop.
  block_loops.assign(num_numbers, &loops.front());
  worklist.push(temp, {&loops.front(), 0});
  while (!worklist.empty()) {
    const auto [parent, first] = worklist.pop();
    remaining.clear();
    remaining.append(temp, waiting.slice(first, waiting.size() - first));
    waiting.shrink(first);
    for (Block *b : remaining) {
      allowed[b->number] = true;
      seen[b->number] = false;
    }
    post.clear();
    walkBlocks(
        ArrayRef<Block *>(remaining.begin(), remaining.size()), [&](Block &b) { return allowed[b.number]; }, seen,
        [](Block *) {}, [&](Block *b) { post.push(temp, b); });
    // Kosaraju: against the edges, in reverse postorder. This finds each
    // component behind those that lead to it.
    begins.assign(temp, 1, 0);
    for (Block *root : reverse(post)) {
      if (component[root->number] != no_component)
        continue;
      const unsigned number = begins.size() - 1;
      unsigned size = 1;
      component[root->number] = number;
      stack.push(temp, root);
      while (!stack.empty()) {
        Block *b = stack.pop();
        for (Block *pred : b->predecessors()) {
          if (!allowed[pred->number] || component[pred->number] != no_component)
            continue;
          component[pred->number] = number;
          stack.push(temp, pred);
          ++size;
        }
      }
      begins.push(temp, begins.back() + size);
    }
    // Behind this, begins[i] is where component i ends.
    members.clear();
    members.extend(temp, remaining.size());
    for (Block *b : remaining) {
      members[begins[component[b->number]]++] = b;
      allowed[b->number] = false;
      component[b->number] = no_component;
    }
    for (unsigned i = 0, begin = 0; i + 1 != begins.size(); begin = begins[i++]) {
      const auto blocks = ArrayRef<Block *>(members.begin() + begin, begins[i] - begin);
      Block *header = blocks.front();
      if (blocks.size() == 1 && !is_contained(header->successors(), header)) {
        parent->members.push(header);
        block_loops[header->number] = parent;
        continue;
      }
      Loop &l = loops.emplace_back();
      l.depth = parent->depth + 1;
      l.parent = parent;
      l.number = loops.size() - 1;
      l.members.push(header);
      parent->members.push(&l);
      block_loops[header->number] = &l;
      worklist.push(temp, {&l, waiting.size()});
      waiting.append(temp, std::span<Block *const>(blocks.begin() + 1, blocks.end()));
    }
  }

  positions.assign(num_numbers, ~0u);
  SmallVector<std::pair<Loop *, unsigned>, 8> around = {{&loops.front(), 0}};
  while (!around.empty()) {
    auto &[l, next] = around.back();
    if (next == l->members.size()) {
      l->end = nested.size();
      around.pop_back();
    } else if (Loop *child = l->members[next++].l) {
      child->begin = nested.size();
      around.push_back({child, 0});
    } else {
      Block *b = l->members[next - 1].b;
      positions[b->number] = nested.size();
      nested.push(b);
    }
  }
}

Loop::Member LoopTree::getMember(const Loop &l, Block &b) const {
  Loop *inner = getLoopFor(b);
  if (inner == &l)
    return &b;
  while (inner && inner->parent != &l)
    inner = inner->parent;
  return inner;
}

BranchProbabilities::BranchProbabilities(const LoopTree &lt) {
  // The weights of LLVM's BranchProbabilityInfo.
  constexpr uint64_t by_default = 0xFFFFF, lowest = 1, trip_count = 124 / 4;
  SmallVector<uint64_t, 8> weights;
  probabilities.resize(lt.getRoot().getHeader()->getFunction().getNumBlockNumbers());
  for (Block *b : lt.getBlocks(lt.getRoot())) {
    SmallVector<double, 2> &result = probabilities[b->number];
    unsigned num_outs = b->outs.size();
    if (num_outs < 2) {
      result.assign(num_outs, 1.0);
      continue;
    }
    weights.clear();
    if (b->props.has_probabilities) {
      weights.append(b->props.probabilities.begin(), b->props.probabilities.end());
    } else {
      const Loop &source = *lt.getLoopFor(*b);
      const Block &exit = b->getFunction().getExit();
      for (Block *target : b->successors()) {
        uint64_t weight = by_default;
        // Unwinding, and a block that control does not leave.
        if (target->props.landing_pad || (target->outs.empty() && target != &exit))
          weight = lowest;
        if (source.depth && !lt.contains(source, *target))
          weight = std::max(lowest, weight / trip_count);
        weights.push_back(weight);
      }
    }
    uint64_t total = 0;
    for (uint64_t &weight : weights) {
      weight = std::max(weight, lowest);
      total += weight;
    }
    for (uint64_t weight : weights)
      result.push_back(double(weight) / double(total));
  }
}

BlockFrequencies::BlockFrequencies(const LoopTree &lt, const BranchProbabilities &bp) {
  // How often a loop that nothing leaves runs, as in LLVM.
  constexpr double closed_loop_scale = 4096;
  // First per run of the innermost loop around each block, starting at its
  // header, and for each loop per run of the one around it. An entry anywhere
  // else in an irreducible loop counts as one at the header.
  frequencies.assign(lt.getRoot().getHeader()->getFunction().getNumBlockNumbers(), 0.0);
  OwnedVec<double> loop_frequencies, scales;
  loop_frequencies.assign(lt.getNumLoops(), 0.0), scales.assign(lt.getNumLoops(), 1.0);
  std::vector<SmallVector<std::pair<Block *, double>, 2>> exits(lt.getNumLoops());
  auto frequency_of = [&](Loop::Member m) -> double & {
    return m.l ? loop_frequencies[m.l->number] : frequencies[m.b->number];
  };
  for (unsigned number = lt.getNumLoops(); number--;) {
    const Loop &l = lt.getLoop(number);
    frequency_of(l.members[0]) = 1.0;
    double escape = 0.0;
    for (Loop::Member m : l.members) {
      double frequency = frequency_of(m);
      auto leave = [&](Block *target, double probability) {
        if (Loop::Member owner = lt.getMember(l, *target)) {
          if (owner != l.members[0])
            frequency_of(owner) += frequency * probability;
          return;
        }
        exits[number].push_back({target, frequency * probability});
        escape += frequency * probability;
      };
      if (Loop *child = m.l) {
        for (auto [target, probability] : exits[child->number])
          leave(target, probability);
        continue;
      }
      ArrayRef<double> probabilities = bp.get(*m.b);
      for (unsigned i = 0, e = probabilities.size(); i != e; ++i)
        leave(m.b->outs[i]->dest, probabilities[i]);
    }
    if (!l.depth)
      continue;
    // What leaves is 1 minus what comes back; summing it avoids cancellation.
    scales[number] = escape > 0 ? 1 / escape : closed_loop_scale;
    for (auto &exit : exits[number])
      exit.second *= scales[number];
  }
  // Then per run of the function, outer loops first.
  loop_frequencies[0] = 1.0;
  for (unsigned number = 0; number != lt.getNumLoops(); ++number) {
    const Loop &l = lt.getLoop(number);
    loop_frequencies[number] *= scales[number];
    for (Loop::Member m : l.members)
      frequency_of(m) *= loop_frequencies[number];
  }
}

OwnedVec<Block *> reversePostOrder(const MIFunction &f) {
  OwnedVec<bool> seen;
  seen.assign(f.getNumBlockNumbers(), false);
  OwnedVec<Block *> order;
  Block *entry = &f.getEntry();
  walkBlocks(
      ArrayRef<Block *>(&entry, 1), [](Block &) { return true; }, seen, [](Block *) {},
      [&](Block *b) { order.push(b); });
  std::reverse(order.begin(), order.end());
  return order;
}

CFGInfo::CFGInfo(MIFunction &f)
    : reverse_post_order(reversePostOrder(f)), dominators(reverse_post_order), loops(f), probabilities(loops),
      frequencies(loops, probabilities) {}
} // namespace lamvil::mir
