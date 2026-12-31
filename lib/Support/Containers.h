//===- Containers.h - Small vectors, hash tables, ranges --------*- C++ -*-===//
// With the names and the meaning of LLVM's ADT, as far as the machine passes
// use them. Hash tables of pointers have no order that a pass may depend on.
#pragma once

#include "Support/Arena.h"
#include "Support/DenseMap.h"
#include <algorithm>
#include <bit>
#include <cassert>
#include <cstdio>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace lamvil {
[[noreturn]] inline void unreachable(const char *msg) {
#ifndef NDEBUG
  fprintf(stderr, "unreachable: %s\n", msg);
  abort();
#else
  (void)msg;
  __builtin_unreachable();
#endif
}

//===----------------------------------------------------------------------===//
// Vectors
//===----------------------------------------------------------------------===//

template <class T, class Id> class Vec;
template <class T> class SmallVectorImpl;

template <class T> class ArrayRef {
  const T *first = nullptr;
  size_t count = 0;

public:
  using value_type = T;
  using const_iterator = const T *;
  ArrayRef() = default;
  constexpr ArrayRef(const T *data, size_t size) : first(data), count(size) {}
  ArrayRef(const T *begin, const T *end) : first(begin), count(end - begin) {}
  ArrayRef(const T &x) : first(&x), count(1) {}
  ArrayRef(const std::vector<T> &x) : first(x.data()), count(x.size()) {}
  ArrayRef(std::span<const T> x) : first(x.data()), count(x.size()) {}
  template <size_t n> constexpr ArrayRef(const T (&x)[n]) : first(x), count(n) {}
  template <size_t n> ArrayRef(const std::array<T, n> &x) : first(x.data()), count(n) {}
  // Only for an argument: the list lives as long as the call.
  ArrayRef(std::initializer_list<T> x) : first(x.begin()), count(x.size()) {}
  template <class U>
    requires std::is_same_v<const U, const T> || (std::is_pointer_v<T> && std::is_convertible_v<U const *, T const *>)
  ArrayRef(const SmallVectorImpl<U> &x) : first(x.data()), count(x.size()) {}
  template <class U>
    requires std::is_same_v<U, T>
  ArrayRef(const Vec<U, uint32_t> &x) : first(x.begin()), count(x.size()) {}

  const T *begin() const { return first; }
  const T *end() const { return first + count; }
  const T *data() const { return first; }
  size_t size() const { return count; }
  bool empty() const { return !count; }
  const T &operator[](size_t i) const {
    assert(i < count);
    return first[i];
  }
  const T &front() const { return (*this)[0]; }
  const T &back() const { return (*this)[count - 1]; }
  ArrayRef slice(size_t pos, size_t n) const {
    assert(pos + n <= count);
    return {first + pos, n};
  }
  ArrayRef drop_front(size_t n = 1) const { return slice(n, count - n); }
  ArrayRef drop_back(size_t n = 1) const { return slice(0, count - n); }
  ArrayRef take_front(size_t n) const { return slice(0, n); }
  bool operator==(ArrayRef o) const { return std::equal(begin(), end(), o.begin(), o.end()); }
};

// A vector whose first elements are behind this header.
template <class T> class SmallVectorImpl {
  T *first;
  uint32_t count = 0, room;

  struct Layout {
    alignas(SmallVectorImpl) char base[sizeof(void *) + 8];
    alignas(T) char inline_data[sizeof(T)];
  };
  T *inlineData() { return reinterpret_cast<T *>(reinterpret_cast<char *>(this) + offsetof(Layout, inline_data)); }
  void grow(size_t n) {
    n = std::max<size_t>({n, size_t(room) * 2, 4});
    T *data = static_cast<T *>(malloc(n * sizeof(T)));
    std::uninitialized_move(begin(), end(), data);
    release();
    first = data, room = n;
  }
  void release() {
    std::destroy(begin(), end());
    if (first != inlineData())
      free(first);
  }

protected:
  explicit SmallVectorImpl(uint32_t n) : first(inlineData()), room(n) {}
  ~SmallVectorImpl() { release(); }

public:
  using value_type = T;
  using iterator = T *;
  using const_iterator = const T *;
  using reference = T &;
  using const_reference = const T &;
  using size_type = size_t;

  SmallVectorImpl(const SmallVectorImpl &) = delete;
  SmallVectorImpl &operator=(const SmallVectorImpl &o) {
    if (this != &o)
      assign(o.begin(), o.end());
    return *this;
  }
  SmallVectorImpl &operator=(SmallVectorImpl &&o) {
    if (this == &o)
      return *this;
    if (o.first != o.inlineData()) {
      release();
      first = o.first, count = o.count, room = o.room;
      o.first = o.inlineData(), o.count = o.room = 0;
      return *this;
    }
    clear();
    reserve(o.count);
    std::uninitialized_move(o.begin(), o.end(), first);
    count = o.count;
    o.clear();
    return *this;
  }

  T *begin() { return first; }
  T *end() { return first + count; }
  const T *begin() const { return first; }
  const T *end() const { return first + count; }
  auto rbegin() const { return std::make_reverse_iterator(end()); }
  auto rend() const { return std::make_reverse_iterator(begin()); }
  T *data() { return first; }
  const T *data() const { return first; }
  size_t size() const { return count; }
  bool empty() const { return !count; }
  T &operator[](size_t i) {
    assert(i < count);
    return first[i];
  }
  const T &operator[](size_t i) const {
    assert(i < count);
    return first[i];
  }
  T &front() { return (*this)[0]; }
  T &back() { return (*this)[count - 1]; }
  const T &front() const { return (*this)[0]; }
  const T &back() const { return (*this)[count - 1]; }

  void reserve(size_t n) {
    if (n > room)
      grow(n);
  }
  template <class... Args> T &emplace_back(Args &&...args) {
    if (count == room) [[unlikely]] {
      T x(std::forward<Args>(args)...);
      grow(count + 1);
      return *new (first + count++) T(std::move(x));
    }
    return *new (first + count++) T(std::forward<Args>(args)...);
  }
  void push_back(const T &x) { emplace_back(x); }
  void push_back(T &&x) { emplace_back(std::move(x)); }
  void pop_back() {
    assert(count);
    std::destroy_at(first + --count);
  }
  T pop_back_val() {
    T x = std::move(back());
    pop_back();
    return x;
  }
  void clear() {
    std::destroy(begin(), end());
    count = 0;
  }
  void truncate(size_t n) {
    assert(n <= count);
    std::destroy(begin() + n, end());
    count = n;
  }
  void resize(size_t n, const T &x = T()) {
    if (n < count)
      return truncate(n);
    reserve(n);
    std::uninitialized_fill(end(), begin() + n, x);
    count = n;
  }
  void assign(size_t n, const T &x) {
    clear();
    resize(n, x);
  }
  template <std::input_iterator It> void assign(It b, It e) {
    clear();
    append(b, e);
  }
  template <std::input_iterator It> void append(It b, It e) {
    if constexpr (std::forward_iterator<It>)
      reserve(count + std::distance(b, e));
    for (; b != e; ++b)
      emplace_back(*b);
  }
  void append(size_t n, const T &x) { resize(count + n, x); }
  T *insert(T *pos, T x) {
    size_t i = pos - begin();
    emplace_back(std::move(x));
    std::rotate(begin() + i, end() - 1, end());
    return begin() + i;
  }
  template <std::input_iterator It> T *insert(T *pos, It b, It e) {
    size_t i = pos - begin(), old = count;
    append(b, e);
    std::rotate(begin() + i, begin() + old, end());
    return begin() + i;
  }
  T *erase(T *pos) { return erase(pos, pos + 1); }
  T *erase(T *b, T *e) {
    T *tail = std::move(e, end(), b);
    std::destroy(tail, end());
    count = tail - begin();
    return b;
  }
  bool operator==(const SmallVectorImpl &o) const { return std::equal(begin(), end(), o.begin(), o.end()); }
};

template <class T> constexpr uint32_t default_inline = sizeof(T) >= 48 ? 1 : 48 / sizeof(T);

template <class T, uint32_t n = default_inline<T>> class SmallVector : public SmallVectorImpl<T> {
  static_assert(n);
  alignas(T) char storage[n * sizeof(T)];

public:
  SmallVector() : SmallVectorImpl<T>(n) {}
  explicit SmallVector(size_t size, const T &x = T()) : SmallVector() { this->resize(size, x); }
  SmallVector(std::initializer_list<T> x) : SmallVector() { this->append(x.begin(), x.end()); }
  template <std::input_iterator It> SmallVector(It b, It e) : SmallVector() { this->append(b, e); }
  explicit SmallVector(ArrayRef<T> x) : SmallVector() { this->append(x.begin(), x.end()); }
  SmallVector(const SmallVector &o) : SmallVector() { SmallVectorImpl<T>::operator=(o); }
  SmallVector(SmallVector &&o) : SmallVector() { SmallVectorImpl<T>::operator=(std::move(o)); }
  SmallVector(const SmallVectorImpl<T> &o) : SmallVector() { SmallVectorImpl<T>::operator=(o); }
  SmallVector &operator=(const SmallVector &o) {
    SmallVectorImpl<T>::operator=(o);
    return *this;
  }
  SmallVector &operator=(SmallVector &&o) {
    SmallVectorImpl<T>::operator=(std::move(o));
    return *this;
  }
};

class BitVector {
  std::vector<uint64_t> words;
  uint32_t num_elements = 0;

public:
  explicit BitVector(uint32_t n = 0, bool x = false) { resize(n, x); }
  uint32_t size() const { return num_elements; }
  void clear() { words.clear(), num_elements = 0; }
  void resize(uint32_t n, bool x = false) {
    if (x && num_elements % 64)
      words[num_elements / 64] |= ~uint64_t(0) << num_elements % 64;
    words.resize((n + 63) / 64, x ? ~uint64_t(0) : 0);
    num_elements = n;
    if (n % 64)
      words.back() &= ~(~uint64_t(0) << n % 64);
  }
  void assign(uint32_t n) { words.assign((n + 63) / 64, 0), num_elements = n; }
  bool test(uint32_t i) const {
    assert(i < num_elements);
    return words[i / 64] >> i % 64 & 1;
  }
  bool operator[](uint32_t i) const { return test(i); }
  void set(uint32_t i) {
    assert(i < num_elements);
    words[i / 64] |= uint64_t(1) << i % 64;
  }
  void reset(uint32_t i) {
    assert(i < num_elements);
    words[i / 64] &= ~(uint64_t(1) << i % 64);
  }
  void reset() { std::fill(words.begin(), words.end(), 0); }
  // Remove what is in `o`.
  void reset(const BitVector &o) {
    for (size_t i = 0, e = std::min(words.size(), o.words.size()); i != e; ++i)
      words[i] &= ~o.words[i];
  }
  bool operator==(const BitVector &) const = default;
  bool any() const {
    return std::any_of(words.begin(), words.end(), [](uint64_t w) { return w != 0; });
  }
  bool none() const { return !any(); }
  uint32_t count() const {
    uint32_t n = 0;
    for (uint64_t w : words)
      n += std::popcount(w);
    return n;
  }
  BitVector &operator|=(const BitVector &o) {
    if (o.num_elements > num_elements)
      resize(o.num_elements);
    for (size_t i = 0; i != o.words.size(); ++i)
      words[i] |= o.words[i];
    return *this;
  }
  template <class Fn> void forEach(Fn fn) const {
    for (size_t i = 0; i != words.size(); ++i)
      for (uint64_t w = words[i]; w; w &= w - 1)
        fn(uint32_t(i * 64 + std::countr_zero(w)));
  }
};

//===----------------------------------------------------------------------===//
// Hash tables
//===----------------------------------------------------------------------===//

// In the order of insertion.
template <class K, class V> class MapVector {
  DenseMap<K, uint32_t> index;
  std::vector<std::pair<K, V>> entries;

public:
  using iterator = typename std::vector<std::pair<K, V>>::iterator;
  using const_iterator = typename std::vector<std::pair<K, V>>::const_iterator;
  iterator begin() { return entries.begin(); }
  iterator end() { return entries.end(); }
  const_iterator begin() const { return entries.begin(); }
  const_iterator end() const { return entries.end(); }
  size_t size() const { return entries.size(); }
  bool empty() const { return entries.empty(); }
  void clear() { index.clear(), entries.clear(); }
  V &operator[](const K &k) { return try_emplace(k).first->second; }
  template <class... Args> std::pair<iterator, bool> try_emplace(const K &k, Args &&...args) {
    auto [it, is_new] = index.try_emplace(k, uint32_t(entries.size()));
    if (is_new)
      entries.emplace_back(k, V(std::forward<Args>(args)...));
    return {entries.begin() + it->second, is_new};
  }
  std::pair<iterator, bool> insert(const std::pair<K, V> &x) { return try_emplace(x.first, x.second); }
  iterator find(const K &k) {
    auto it = index.find(k);
    return it == index.end() ? end() : begin() + it->second;
  }
  const_iterator find(const K &k) const {
    auto it = index.find(k);
    return it == index.end() ? end() : begin() + it->second;
  }
  bool contains(const K &k) const { return index.contains(k); }
  uint32_t count(const K &k) const { return contains(k); }
  V lookup(const K &k) const {
    auto it = find(k);
    return it == end() ? V() : it->second;
  }
  // Takes time linear in the entries behind it.
  void erase(const K &k) {
    auto it = index.find(k);
    if (it == index.end())
      return;
    uint32_t i = it->second;
    index.erase(k);
    entries.erase(entries.begin() + i);
    for (; i != entries.size(); ++i)
      index[entries[i].first] = i;
  }
};

template <class K> class SetVector {
  DenseSet<K> set;
  std::vector<K> entries;

public:
  SetVector() = default;
  template <class It> SetVector(It b, It e) { insert(b, e); }
  auto begin() const { return entries.begin(); }
  auto end() const { return entries.end(); }
  size_t size() const { return entries.size(); }
  bool empty() const { return entries.empty(); }
  const K &operator[](size_t i) const { return entries[i]; }
  const K &back() const { return entries.back(); }
  void clear() { set.clear(), entries.clear(); }
  bool contains(const K &k) const { return set.contains(k); }
  uint32_t count(const K &k) const { return contains(k); }
  bool insert(const K &k) {
    if (!set.insert(k).second)
      return false;
    entries.push_back(k);
    return true;
  }
  template <class It> void insert(It b, It e) {
    for (; b != e; ++b)
      insert(*b);
  }
  K pop_back_val() {
    K k = entries.back();
    entries.pop_back();
    set.erase(k);
    return k;
  }
  bool remove(const K &k) {
    if (!set.erase(k))
      return false;
    entries.erase(std::find(entries.begin(), entries.end(), k));
    return true;
  }
  ArrayRef<K> getArrayRef() const { return entries; }
  std::vector<K> takeVector() {
    set.clear();
    return std::move(entries);
  }
};

//===----------------------------------------------------------------------===//
// Ranges and functions
//===----------------------------------------------------------------------===//

// A reference to something callable, for an argument.
template <class Fn> class function_ref;
template <class Ret, class... Params> class function_ref<Ret(Params...)> {
  Ret (*callback)(intptr_t, Params...) = nullptr;
  intptr_t callable = 0;

public:
  function_ref() = default;
  function_ref(std::nullptr_t) {}
  template <class C>
    requires(!std::is_same_v<std::remove_cvref_t<C>, function_ref> && std::is_invocable_r_v<Ret, C &, Params...>)
  function_ref(C &&c)
      : callback([](intptr_t p, Params... args) -> Ret {
          return (*reinterpret_cast<std::remove_reference_t<C> *>(p))(std::forward<Params>(args)...);
        }),
        callable(reinterpret_cast<intptr_t>(&c)) {}
  Ret operator()(Params... args) const { return callback(callable, std::forward<Params>(args)...); }
  explicit operator bool() const { return callback; }
};

template <class R, class F> bool all_of(R &&r, F f) { return std::all_of(std::begin(r), std::end(r), f); }
template <class R, class F> bool any_of(R &&r, F f) { return std::any_of(std::begin(r), std::end(r), f); }
template <class R, class F> bool none_of(R &&r, F f) { return std::none_of(std::begin(r), std::end(r), f); }
template <class R, class F> auto find_if(R &&r, F f) { return std::find_if(std::begin(r), std::end(r), f); }
template <class R, class T> auto count(R &&r, const T &x) { return std::count(std::begin(r), std::end(r), x); }
template <class R, class F> auto count_if(R &&r, F f) { return std::count_if(std::begin(r), std::end(r), f); }
template <class R, class T> auto find(R &&r, const T &x) { return std::find(std::begin(r), std::end(r), x); }
template <class R, class T> bool is_contained(R &&r, const T &x) { return find(r, x) != std::end(r); }
template <class T> bool is_contained(std::initializer_list<T> r, const std::type_identity_t<T> &x) {
  return std::find(r.begin(), r.end(), x) != r.end();
}
template <class R, class F> auto partition_point(R &&r, F f) { return std::partition_point(r.begin(), r.end(), f); }
template <class R, class T, class F> auto lower_bound(R &&r, const T &x, F f) {
  return std::lower_bound(r.begin(), r.end(), x, f);
}
template <class R, class T> auto lower_bound(R &&r, const T &x) { return std::lower_bound(r.begin(), r.end(), x); }
template <class R, class S> bool equal(R &&r, S &&s) { return std::equal(r.begin(), r.end(), s.begin(), s.end()); }
template <class R, class S, class F> bool equal(R &&r, S &&s, F f) {
  return std::equal(r.begin(), r.end(), s.begin(), s.end(), f);
}
template <class R> bool is_sorted(R &&r) { return std::is_sorted(r.begin(), r.end()); }
template <class R> auto min_element(R &&r) { return std::min_element(r.begin(), r.end()); }
template <class R> auto max_element(R &&r) { return std::max_element(r.begin(), r.end()); }
template <class R, class F> auto max_element(R &&r, F f) { return std::max_element(r.begin(), r.end(), f); }
template <class R, class F> auto min_element(R &&r, F f) { return std::min_element(r.begin(), r.end(), f); }
template <class R> void sort(R &&r) { std::sort(r.begin(), r.end()); }
template <class R, class F> void sort(R &&r, F f) { std::sort(r.begin(), r.end(), f); }
template <class R, class F> void stable_sort(R &&r, F f) { std::stable_sort(r.begin(), r.end(), f); }
template <class C, class F> void erase_if(C &c, F f) { c.erase(std::remove_if(c.begin(), c.end(), f), c.end()); }
template <class C, class T> void erase(C &c, const T &x) { c.erase(std::remove(c.begin(), c.end(), x), c.end()); }
template <class C, class R> void insert_range(C &c, R &&r) {
  for (auto &&x : r)
    c.insert(x);
}
template <class C, class R> void append_range(C &c, R &&r) { c.insert(c.end(), std::begin(r), std::end(r)); }

template <class It> struct IteratorRange {
  It first, last;
  It begin() const { return first; }
  It end() const { return last; }
  bool empty() const { return first == last; }
};
template <class It> IteratorRange<It> make_range(It b, It e) { return {b, e}; }
template <class R> auto reverse(R &&r) {
  return make_range(std::make_reverse_iterator(r.end()), std::make_reverse_iterator(r.begin()));
}
template <class R> auto drop_begin(R &&r, size_t n = 1) { return make_range(std::next(std::begin(r), n), std::end(r)); }

template <class To, class From> bool isa(const From *x) { return To::classof(x); }
template <class To, class From> auto cast(From *x) {
  assert(isa<To>(x));
  return static_cast<std::conditional_t<std::is_const_v<From>, const To, To> *>(x);
}
template <class To, class From> auto dyn_cast(From *x) { return x && isa<To>(x) ? cast<To>(x) : nullptr; }

// For messages.
inline std::string str(std::string_view s) { return std::string(s); }
template <std::integral T> std::string str(T x) { return std::to_string(x); }

template <int bits> constexpr bool isInt(int64_t x) {
  return x >= -(int64_t(1) << (bits - 1)) && x < int64_t(1) << (bits - 1);
}
} // namespace lamvil
