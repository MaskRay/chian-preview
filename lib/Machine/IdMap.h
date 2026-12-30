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
#include <vector>

namespace lamvil::mir {
inline unsigned getId(const Value *v) { return v->id; }
inline unsigned getId(const Operation *op) { return op->id; }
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
  std::vector<unsigned> stamps;
  unsigned current = 1;

public:
  explicit IdSet(unsigned size = 0) : stamps(size, 0) {}
  template <typename KeyT> bool contains(const KeyT *key) const {
    unsigned id = getId(key);
    return id < stamps.size() && stamps[id] == current;
  }
  // Whether Key is new.
  template <typename KeyT> bool insert(const KeyT *key) {
    unsigned id = getId(key);
    if (id >= stamps.size())
      stamps.resize(std::max<size_t>(id + 1, stamps.size() * 3 / 2), 0);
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

// A map with so few keys, about as many as there are registers, that a scan
// finds one fastest. Iterates in the order of insertion.
template <typename K, typename T> class SmallScanMap {
  using Entry = std::pair<K, T>;
  SmallVector<Entry, 16> entries;

public:
  using iterator = Entry *;
  using const_iterator = const Entry *;
  iterator begin() { return entries.begin(); }
  iterator end() { return entries.end(); }
  const_iterator begin() const { return entries.begin(); }
  const_iterator end() const { return entries.end(); }
  bool empty() const { return entries.empty(); }
  unsigned size() const { return entries.size(); }
  template <typename KeyT> iterator find(const KeyT &key) {
    return find_if(entries, [&](const Entry &e) { return e.first == key; });
  }
  template <typename KeyT> const_iterator find(const KeyT &key) const {
    return find_if(entries, [&](const Entry &e) { return e.first == key; });
  }
  template <typename KeyT> bool contains(const KeyT &key) const { return find(key) != end(); }
  template <typename KeyT> T lookup(const KeyT &key) const {
    const_iterator it = find(key);
    return it == end() ? T() : it->second;
  }
  T &operator[](const K &key) {
    iterator it = find(key);
    if (it != end())
      return it->second;
    entries.push_back({key, T()});
    return entries.back().second;
  }
  template <typename KeyT> void erase(const KeyT &key) {
    iterator it = find(key);
    if (it != end())
      entries.erase(it);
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
  bool contains(const Value *v) const {
    auto it = lower_bound(values, v, less);
    return it != values.end() && *it == v;
  }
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
