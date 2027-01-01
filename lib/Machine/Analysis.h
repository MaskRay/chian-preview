//===- Analysis.h - Dominators, loops and block frequencies -----*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
#pragma once

#include "Machine/MIR.h"
#include <deque>

namespace lamvil::mir {
// Of the blocks that the entry reaches.
OwnedVec<Block *> reversePostOrder(const MIFunction &f);

class DomTree {
public:
  class Node {
    friend class DomTree;
    Block *b = nullptr;
    const Node *i_dom = nullptr;
    unsigned level = 0;
    // Of a walk of the tree.
    unsigned in = 0, out = 0;

  public:
    Block *getBlock() const { return b; }
    const Node *getIDom() const { return i_dom; }
    unsigned getLevel() const { return level; }
    // In the preorder.
    unsigned getPosition() const { return in; }
  };

private:
  // By block number.
  OwnedVec<Node> nodes;
  OwnedVec<Block *> preorder;

public:
  explicit DomTree(ArrayRef<Block *> reverse_post_order);
  // Null for a block that the entry does not reach.
  const Node *getNode(const Block *b) const {
    const Node &n = nodes[b->number];
    return n.b ? &n : nullptr;
  }
  bool dominates(const Block *a, const Block *b) const {
    const Node &na = nodes[a->number], &nb = nodes[b->number];
    return !nb.b || (na.b && na.in <= nb.in && nb.out <= na.out);
  }
  bool properlyDominates(const Block *a, const Block *b) const { return a != b && dominates(a, b); }
  Block *findNearestCommonDominator(const Block *a, const Block *b) const;
  // Each block behind the one that dominates it.
  ArrayRef<Block *> getPreorder() const { return preorder; }
};

struct Loop {
  // A block or a loop below this one.
  struct Member {
    Block *b = nullptr;
    Loop *l = nullptr;
    Member() = default;
    Member(Block *b) : b(b) {}
    Member(Loop *l) : l(l) {}
    explicit operator bool() const { return b || l; }
    bool operator==(const Member &) const = default;
  };
  unsigned depth = 0;
  Loop *parent = nullptr;
  // The blocks outside the child loops and the child loops: the header or
  // entry first, then each behind those with a way to it that avoids the
  // header.
  OwnedVec<Member> members;
  // Loops are numbered from 0, the root, each behind those around it.
  unsigned number = 0;
  // The positions of its blocks, those of the child loops included.
  unsigned begin = 0;
  unsigned end = 0;

  Block *getHeader() const { return members[0].b; }
};

class LoopTree {
  std::deque<Loop> loops;
  // By block number.
  OwnedVec<Loop *> block_loops;
  // The blocks by position, the blocks of each loop next to each
  // other, and the position of each block by number.
  OwnedVec<Block *> nested;
  OwnedVec<unsigned> positions;

public:
  explicit LoopTree(MIFunction &f);
  const Loop &getRoot() const { return loops.front(); }
  // The innermost loop around b.
  Loop *getLoopFor(const Block &b) const { return block_loops[b.number]; }
  unsigned getNumLoops() const { return loops.size(); }
  const Loop &getLoop(unsigned number) const { return loops[number]; }
  // The member of l that is or contains b, or null.
  Loop::Member getMember(const Loop &l, Block &b) const;
  // The blocks of l and of the loops below it.
  ArrayRef<Block *> getBlocks(const Loop &l) const { return ArrayRef<Block *>(nested).slice(l.begin, l.end - l.begin); }
  // Where b is among the blocks of the root.
  unsigned getPosition(const Block &b) const { return positions[b.number]; }
  // Whether b is in l or in a loop below it.
  bool contains(const Loop &l, const Block &b) const {
    unsigned position = getPosition(b);
    return position >= l.begin && position < l.end;
  }
};

// The probability of each outgoing edge of each block: from the block's own
// numerators where it has them, else an estimate from the kind of each
// successor and from which edges leave the block's loop. Never zero.
class BranchProbabilities {
  std::vector<SmallVector<double, 2>> probabilities;

public:
  explicit BranchProbabilities(const LoopTree &lt);
  ArrayRef<double> get(const Block &b) const { return probabilities[b.number]; }
};

// Expected visits of each block per call under BranchProbabilities.
class BlockFrequencies {
  OwnedVec<double> frequencies;

public:
  BlockFrequencies(const LoopTree &lt, const BranchProbabilities &bp);
  BlockFrequencies(const BlockFrequencies &other) { frequencies.append(other.frequencies); }
  double get(const Block &b) const { return get(b.number); }
  double get(unsigned number) const { return frequencies[number]; }
  void set(const Block &b, double frequency) { frequencies[b.number] = frequency; }
};

// What the blocks of a function and their edges say by themselves. The passes
// behind the splitting of critical edges move, add and remove operations and
// block arguments only, so they share one.
struct CFGInfo {
  OwnedVec<Block *> reverse_post_order;
  DomTree dominators;
  LoopTree loops;
  BranchProbabilities probabilities;
  BlockFrequencies frequencies;

  explicit CFGInfo(MIFunction &f);
};
} // namespace lamvil::mir
