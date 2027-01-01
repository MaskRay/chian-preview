//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Tables and sets of values, operations and blocks, indexed by the number each
// of them has. They cover what a function gains after they were made: a key
// beyond the end reads as the default and grows the table when it is written.
//
//===----------------------------------------------------------------------===//

#pragma once

#include "Machine/MIR.h"
#include "Support/BitSets.h"
#include <vector>

namespace lamvil::mir {
inline unsigned getId(const Value *v) { return v->id; }
inline unsigned getId(const Operation *op) { return op->id; }
inline unsigned getId(unsigned number) { return number; }
inline unsigned getId(const Block *b) { return b->number; }

template <typename T> class IdMap {
  std::vector<T> data;
  T by_default;

public:
  explicit IdMap(unsigned size = 0, T by_default = T()) : data(size, by_default), by_default(std::move(by_default)) {}
  template <typename KeyT> const T &lookup(const KeyT *key) const {
    unsigned id = getId(key);
    return id < data.size() ? data[id] : by_default;
  }
  template <typename KeyT> T &operator[](const KeyT *key) {
    unsigned id = getId(key);
    if (id >= data.size())
      data.resize(std::max<size_t>(id + 1, data.size() + data.size() / 2), by_default);
    return data[id];
  }
  void reset(unsigned size) { data.assign(size, by_default); }
};

// A set that is emptied in constant time.
class IdSet {
  OwnedVec<unsigned> stamps;
  unsigned current = 1;

public:
  explicit IdSet(unsigned size = 0) { stamps.assign(size, 0); }
  template <typename KeyT> bool contains(const KeyT *key) const {
    unsigned id = getId(key);
    return id < stamps.size() && stamps[id] == current;
  }
  // Whether Key is new.
  template <typename KeyT> bool insert(const KeyT *key) {
    unsigned id = getId(key);
    if (id >= stamps.size()) {
      const uint32_t first = stamps.extend(std::max(id + 1, stamps.size() * 3 / 2) - stamps.size());
      std::fill(stamps.begin() + first, stamps.end(), 0);
    }
    if (stamps[id] == current)
      return false;
    stamps[id] = current;
    return true;
  }
  template <typename KeyT> bool erase(const KeyT *key) {
    unsigned id = getId(key);
    if (id >= stamps.size() || stamps[id] != current)
      return false;
    stamps[id] = 0;
    return true;
  }
  void clear() {
    if (++current != 0)
      return;
    std::fill(stamps.begin(), stamps.end(), 0);
    current = 1;
  }
};

// The entries of a SmallScanMap, wherever they are.
template <typename K, typename T> struct ScanMapView {
  // Unlike std::pair trivially copyable.
  struct Entry {
    K first;
    T second;
  };
  ArrayRef<Entry> entries;
  // The bits of the keys by id, also of erased ones: most lookups find nothing.
  uint64_t filter = 0;

  static uint64_t bit(K key) { return uint64_t(1) << getId(key) % 64; }
  auto begin() const { return entries.begin(); }
  auto end() const { return entries.end(); }
  auto find(K key) const {
    return filter & bit(key) ? find_if(entries, [&](const auto &e) { return e.first == key; }) : end();
  }
  bool contains(K key) const { return find(key) != end(); }
  T lookup(K key) const {
    auto it = find(key);
    return it == end() ? T() : it->second;
  }
  // For a walk over keys that are mostly in the order of the map: `next` is the entry behind the one found last.
  T lookupInOrder(K key, unsigned &next) const {
    if (next >= entries.size() || entries[next].first != key) {
      auto it = find(key);
      if (it == end())
        return T();
      next = it - begin();
    }
    return entries[next++].second;
  }
};

// A map with so few keys, about as many as there are registers, that a scan
// finds one fastest. Iterates in the order of insertion.
template <typename K, typename T, unsigned num_inline = 16> class SmallScanMap {
  using View = ScanMapView<K, T>;
  using Entry = typename View::Entry;
  SmallVector<Entry, num_inline> entries;
  uint64_t filter = 0;

public:
  using iterator = Entry *;
  using const_iterator = const Entry *;
  View view() const { return {entries, filter}; }
  iterator begin() { return entries.begin(); }
  iterator end() { return entries.end(); }
  const_iterator begin() const { return entries.begin(); }
  const_iterator end() const { return entries.end(); }
  bool empty() const { return entries.empty(); }
  unsigned size() const { return entries.size(); }
  const_iterator find(K key) const { return view().find(key); }
  iterator find(K key) { return const_cast<iterator>(view().find(key)); }
  bool contains(K key) const { return view().contains(key); }
  T lookup(K key) const { return view().lookup(key); }
  T lookupInOrder(K key, unsigned &next) const { return view().lookupInOrder(key, next); }
  void add(K key, T value) {
    assert(!contains(key));
    filter |= View::bit(key);
    entries.push_back({key, std::move(value)});
  }
  T &operator[](K key) {
    iterator it = find(key);
    if (it != end())
      return it->second;
    filter |= View::bit(key);
    entries.push_back({key, T()});
    return entries.back().second;
  }
  void erase(iterator it) { entries.erase(it); }
  void erase(K key) {
    iterator it = find(key);
    if (it != end())
      erase(it);
  }
};

// A set of values in the order of their ids, for sets that are small or
// copied more often than they grow.
class SortedValueSet {
  SmallVector<Value *, 12> values;

  static bool less(const Value *l, const Value *r) { return l->id < r->id; }

public:
  SortedValueSet() = default;
  SortedValueSet(std::initializer_list<Value *> init) { insert(init.begin(), init.end()); }
  auto begin() const { return values.begin(); }
  auto end() const { return values.end(); }
  unsigned size() const { return values.size(); }
  bool empty() const { return values.empty(); }
  static bool contains(ArrayRef<Value *> values, const Value *v) {
    auto it = lower_bound(values, v, less);
    return it != values.end() && *it == v;
  }
  bool contains(const Value *v) const { return contains(values, v); }
  operator ArrayRef<Value *>() const { return values; }
  // Whether v is new.
  bool insert(Value *v) {
    auto it = lower_bound(values, v, less);
    if (it != values.end() && *it == v)
      return false;
    values.insert(it, v);
    return true;
  }
  template <typename IterT> void insert(IterT begin, IterT end) {
    for (; begin != end; ++begin)
      insert(*begin);
  }
  void erase(const Value *v) {
    auto it = lower_bound(values, v, less);
    if (it != values.end() && *it == v)
      values.erase(it);
  }
};
} // namespace lamvil::mir
