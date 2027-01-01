//===- TreeMap.h - Ordered map ----------------------------------*- C++ -*-===//
#pragma once

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace lamvil {
// A weak AVL tree: the rank of a node is 1 or 2 more than that of each child, that of a leaf is 0, and that of null is
// -1. An insertion or removal makes at most two rotations.
class WeakAVLTree {
protected:
  struct Node {
    Node *child[2] = {};
    // Bit `d` of the flags: the rank of child[d] is 2 less, not 1.
    uintptr_t parent_and_flags = 0;

    Node *parent() const { return reinterpret_cast<Node *>(parent_and_flags & ~uintptr_t(3)); }
    void setParent(Node *p) { parent_and_flags = reinterpret_cast<uintptr_t>(p) | flags(); }
    unsigned flags() const { return parent_and_flags & 3; }
    bool isTwoLess(int d) const { return parent_and_flags >> d & 1; }
    void flip(int d) { parent_and_flags ^= uintptr_t(1) << d; }
    void clearFlags() { parent_and_flags &= ~uintptr_t(3); }
    int sideOf(const Node *c) const { return child[1] == c; }
  };
  Node *root = nullptr;

  // Inserts `x` between two neighbors, of which null stands for none.
  void link(Node *x, Node *before, Node *after);
  void unlink(Node *x);
  Node *first() const;
  static Node *next(Node *x);
  // The rank of `x`, or -2 if the ranks or parents below are wrong.
  static int checkedRank(const Node *x);

private:
  void replaceChild(Node *p, Node *old, Node *x);
  Node *rotate(Node *x, int d);
};

// Ordered by operator< of the keys. Entries keep their address until they are erased.
template <class K, class V> class TreeMap : WeakAVLTree {
public:
  struct Entry {
    const K first;
    V second;
  };

private:
  struct EntryNode : Node {
    Entry entry;
  };
  static Entry &entryOf(Node *x) { return static_cast<EntryNode *>(x)->entry; }

  struct Place {
    // The last entry less than the key, and the first that is not.
    Node *before = nullptr, *after = nullptr;
    // Whether `after` has the key.
    bool is_found = false;
  };
  [[gnu::noinline]] Place locate(const K &k) const {
    Place p;
    for (Node *x = root; x;)
      if (entryOf(x).first < k)
        p.before = x, x = x->child[1];
      else
        p.after = x, x = x->child[0];
    p.is_found = p.after && !(k < entryOf(p.after).first);
    return p;
  }
  [[gnu::noinline]] static void destroy(Node *x) {
    while (x) {
      destroy(x->child[0]);
      Node *const right = x->child[1];
      delete static_cast<EntryNode *>(x);
      x = right;
    }
  }

  template <class E> class Iterator {
    friend class TreeMap;
    Node *node;
    Iterator(Node *node) : node(node) {}

  public:
    E &operator*() const { return entryOf(node); }
    E *operator->() const { return &entryOf(node); }
    bool operator==(const Iterator &) const = default;
    Iterator &operator++() {
      assert(node && "increment of end()");
      node = next(node);
      return *this;
    }
  };

  template <class Key, class... Args> std::pair<Iterator<Entry>, bool> tryEmplace(Key &&k, Args &&...args) {
    const Place p = locate(k);
    if (p.is_found)
      return {p.after, false};
    auto *const x = new EntryNode{{}, {K(std::forward<Key>(k)), V(std::forward<Args>(args)...)}};
    link(x, p.before, p.after);
    return {x, true};
  }

public:
  using iterator = Iterator<Entry>;
  using const_iterator = Iterator<const Entry>;

  TreeMap() = default;
  TreeMap(TreeMap &&o) noexcept { std::swap(root, o.root); }
  TreeMap &operator=(TreeMap &&o) noexcept {
    std::swap(root, o.root);
    return *this;
  }
  ~TreeMap() { clear(); }

  iterator begin() { return first(); }
  iterator end() { return nullptr; }
  const_iterator begin() const { return first(); }
  const_iterator end() const { return nullptr; }
  bool empty() const { return !root; }
  void clear() {
    assert(isValid());
    destroy(std::exchange(root, nullptr));
  }

  bool contains(const K &k) const { return locate(k).is_found; }
  iterator find(const K &k) {
    const Place p = locate(k);
    return p.is_found ? p.after : nullptr;
  }
  const_iterator find(const K &k) const { return const_cast<TreeMap *>(this)->find(k).node; }
  // The first entry that is not less than `k`.
  iterator lower_bound(const K &k) { return locate(k).after; }
  const_iterator lower_bound(const K &k) const { return locate(k).after; }
  // The first entry that is greater than `k`.
  iterator upper_bound(const K &k) {
    const Place p = locate(k);
    return p.is_found ? next(p.after) : p.after;
  }
  // The last entry that is not greater than `k`.
  iterator floor(const K &k) {
    const Place p = locate(k);
    return p.is_found ? p.after : p.before;
  }

  template <class... Args> std::pair<iterator, bool> try_emplace(const K &k, Args &&...args) {
    return tryEmplace(k, std::forward<Args>(args)...);
  }
  template <class... Args> std::pair<iterator, bool> try_emplace(K &&k, Args &&...args) {
    return tryEmplace(std::move(k), std::forward<Args>(args)...);
  }
  V &operator[](const K &k) { return tryEmplace(k).first->second; }
  V &operator[](K &&k) { return tryEmplace(std::move(k)).first->second; }
  // Returns the entry behind it.
  iterator erase(iterator it) {
    Node *const behind = next(it.node);
    unlink(it.node);
    delete static_cast<EntryNode *>(it.node);
    return behind;
  }

  // Whether the keys ascend and the tree is balanced. Takes linear time.
  bool isValid() const {
    for (Node *x = first(), *y; x; x = y)
      if (y = next(x); y && !(entryOf(x).first < entryOf(y).first))
        return false;
    return checkedRank(root) != -2;
  }
};
} // namespace lamvil
