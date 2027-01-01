//===- TreeMap.cpp - Weak AVL tree ----------------------------------------===//
// Haeupler, Sen, Tarjan: Rank-Balanced Trees, 2015.
#include "Support/TreeMap.h"

namespace lamvil {
void WeakAVLTree::replaceChild(Node *p, Node *old, Node *x) { (p ? p->child[p->sideOf(old)] : root) = x; }

// Moves x->child[d] above `x` and returns it. The flags stay as they are.
WeakAVLTree::Node *WeakAVLTree::rotate(Node *x, int d) {
  Node *const y = x->child[d];
  if ((x->child[d] = y->child[!d]))
    x->child[d]->setParent(x);
  replaceChild(x->parent(), x, y);
  y->setParent(x->parent());
  y->child[!d] = x;
  x->setParent(y);
  return y;
}

void WeakAVLTree::link(Node *x, Node *before, Node *after) {
  Node *p = before && !before->child[1] ? before : after;
  x->setParent(p);
  if (!p) {
    root = x;
    return;
  }
  int d = p == before;
  p->child[d] = x;
  if (p->isTwoLess(d))
    return p->flip(d);
  // `p` was a leaf. Each step has given `x` a rank 1 higher, for its child on the side `inner`.
  p->flip(!d);
  for (int inner = d; x = p, p = x->parent(); inner = d) {
    d = p->sideOf(x);
    if (p->isTwoLess(d))
      return p->flip(d);
    p->flip(!d);
    if (p->isTwoLess(!d))
      continue;
    // The ranks of `x` and `p` are the same, and that of the other child is 2 less.
    if (inner != d) {
      x->flip(d);
      Node *const y = rotate(x, !d);
      if (y->isTwoLess(d))
        x->flip(!d);
      else if (y->isTwoLess(!d))
        p->flip(d);
    }
    return rotate(p, d)->clearFlags();
  }
}

void WeakAVLTree::unlink(Node *n) {
  // `y` has at most one child, `x`, which takes its place.
  Node *y = n;
  if (n->child[0] && n->child[1])
    for (y = n->child[1]; y->child[0];)
      y = y->child[0];
  Node *p = y->parent(), *x = y->child[0] ? y->child[0] : y->child[1];
  int d = p && p->sideOf(y);
  replaceChild(p, y, x);
  if (x)
    x->setParent(p);
  if (y != n) {
    replaceChild(n->parent(), n, y);
    *y = *n;
    for (Node *c : y->child)
      if (c)
        c->setParent(y);
    if (p == n)
      p = y;
  }
  if (!p)
    return;
  // The rank of p->child[d] is 1 lower now. A leaf has rank 0.
  if (!p->child[0] && !p->child[1]) {
    p->clearFlags();
    x = p, p = x->parent();
  }
  for (; p; x = p, p = x->parent()) {
    d = p->sideOf(x);
    if (!p->isTwoLess(d))
      return p->flip(d);
    // The rank of `x` is 3 less.
    if (p->isTwoLess(!d)) {
      p->flip(!d);
      continue;
    }
    Node *const sibling = p->child[!d];
    if (sibling->flags() == 3) {
      sibling->clearFlags();
      continue;
    }
    sibling->flip(!d);
    if (sibling->isTwoLess(d)) {
      p->flip(d);
    } else if (!sibling->isTwoLess(!d)) {
      p->flip(d);
      Node *const z = rotate(sibling, d);
      if (z->isTwoLess(!d))
        sibling->flip(d);
      if (z->isTwoLess(d))
        p->flip(!d);
      z->parent_and_flags |= 3;
    }
    rotate(p, !d);
    return;
  }
}

WeakAVLTree::Node *WeakAVLTree::first() const {
  Node *x = root;
  while (x && x->child[0])
    x = x->child[0];
  return x;
}

WeakAVLTree::Node *WeakAVLTree::next(Node *x) {
  if (Node *y = x->child[1]) {
    while (y->child[0])
      y = y->child[0];
    return y;
  }
  Node *p = x->parent();
  while (p && p->child[1] == x)
    x = p, p = x->parent();
  return p;
}

int WeakAVLTree::checkedRank(const Node *x) {
  if (!x)
    return -1;
  int ranks[2];
  for (int d = 0; d != 2; ++d) {
    const Node *const c = x->child[d];
    const int rank = checkedRank(c);
    if (rank == -2 || (c && c->parent() != x))
      return -2;
    ranks[d] = rank + 1 + x->isTwoLess(d);
  }
  const bool is_leaf = !x->child[0] && !x->child[1];
  return ranks[0] == ranks[1] && (!is_leaf || !ranks[0]) ? ranks[0] : -2;
}
} // namespace lamvil
