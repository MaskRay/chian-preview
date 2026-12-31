//===- Arena.h - Allocators -------------------------------------*- C++ -*-===//
#pragma once

#include <algorithm>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

#ifdef __linux__
#include <sys/mman.h>
#endif

#ifndef __has_feature // GCC before 14
#define __has_feature(x) 0
#endif
#if __has_feature(address_sanitizer)
#include <sanitizer/asan_interface.h>
#endif

namespace lamvil {
inline void *checkedMalloc(size_t size) {
  void *p = malloc(size);
  if (!p)
    abort();
  return p;
}

// Tells ASan that the first `n` of the `size` bytes at `p` are in use, not the first `old_n`.
// __asan_poison_memory_region would do nothing: LLVM, which is not instrumented, needs allow_user_poisoning=0.
#if __has_feature(address_sanitizer)
inline void setUsedBytes(const void *p, size_t size, size_t old_n, size_t n) {
  const char *begin = static_cast<const char *>(p);
  if (p)
    __sanitizer_annotate_contiguous_container(begin, begin + size, begin + old_n, begin + n);
}
#else
inline void setUsedBytes(const void *, size_t, size_t, size_t) {}
#endif

// Allocators have grow(p, old_size, size), which returns a block of `size` bytes
// that starts with the `old_size` bytes of `p`, and release(p, size). Sizes are
// powers of two from 64 on, or 0 for a null `p`.

struct Malloc {
  const void *identity() const { return this; }
  // realloc would wait for the lock of the thread that allocated the block.
  void *grow(void *p, size_t old_size, size_t size) const {
    void *new_block = checkedMalloc(size);
    if (old_size)
      memcpy(new_block, p, old_size);
    free(p);
    return new_block;
  }
  void release(void *p, size_t) const { free(p); }
};
inline constexpr Malloc malloc_allocator;

// Memory from malloc that is freed at once.
class Chunks {
protected:
  struct alignas(16) Chunk {
    Chunk *next;
    size_t size;
  };

private:
  static constexpr size_t first_size = 1 << 16, step = 1 << 16;

  void freeAfter(Chunk *&first) {
    while (Chunk *chunk = first) {
      first = chunk->next;
      free(chunk);
    }
  }

protected:
  Chunk *chunks = nullptr;
  // `end` is that of the pages that were asked for.
  char *cur = nullptr, *end = nullptr;

  // Whether the chunk has room for `size` bytes, whose pages it asks for. Together they cost half of the time of a
  // fault for each.
  bool extend(size_t size) {
    if (size <= size_t(end - cur))
      return true;
    char *const limit = chunks ? reinterpret_cast<char *>(chunks + 1) + chunks->size : nullptr;
    if (size > size_t(limit - cur))
      return false;
    end = size_t(limit - cur) > size + step ? cur + size + step : limit;
#ifdef MADV_POPULATE_WRITE
    const uintptr_t first = reinterpret_cast<uintptr_t>(cur) + 4095 & -4096, last = uintptr_t(end) & -4096;
    if (first < last)
      madvise(reinterpret_cast<void *>(first), last - first, MADV_POPULATE_WRITE);
#endif
    return true;
  }
  void addChunk(size_t size) {
    Chunk *chunk = static_cast<Chunk *>(checkedMalloc(sizeof(Chunk) + size));
    *chunk = {chunks, size};
    chunks = chunk;
    cur = end = reinterpret_cast<char *>(chunk + 1);
  }
  void makeRoom(size_t size) {
    if (extend(size))
      return;
    // Each chunk is larger than the ones before.
    addChunk(std::max(size, chunks ? chunks->size * 2 : first_size));
    extend(size);
  }

  Chunks() = default;
  Chunks(const Chunks &) = delete;
  ~Chunks() { freeAfter(chunks); }

public:
  struct Mark {
    Chunk *chunk;
    char *cur;
    bool operator==(const Mark &) const = default;
  };
  Mark mark() const { return {chunks, cur}; }
  // Frees everything but the last chunk, which is used again.
  void reset() {
    if (!chunks)
      return;
#if __has_feature(address_sanitizer)
    freeAfter(chunks);
    cur = end = nullptr;
#else
    freeAfter(chunks->next);
    cur = reinterpret_cast<char *>(chunks + 1);
#endif
  }
};

// A stack of blocks for what dies with the current pass; reset() frees it. The
// last block can grow in place. With ASan, each block comes from malloc.
class Temp : public Chunks {
public:
  const void *identity() const { return this; }

  void *grow(void *p, size_t old_size, size_t size) {
#if __has_feature(address_sanitizer)
    addChunk(size);
    void *new_block = cur;
    end = cur + size;
#else
    if (old_size && static_cast<char *>(p) + old_size == cur && extend(size - old_size)) {
      cur += size - old_size;
      return p;
    }
    makeRoom(size);
    void *new_block = std::exchange(cur, cur + size);
#endif
    if (old_size)
      memcpy(new_block, p, old_size);
    setUsedBytes(p, old_size, old_size, 0);
    return new_block;
  }
};

// Objects of any size that die with the arena, and blocks whose sizes are powers
// of two. Of the latter, a freed one serves the next request of its size; large
// ones come from malloc, with ASan all, so that it sees each use after release().
class Arena : public Chunks {
  static constexpr size_t min_size = 16, max_size = 1 << 15;
#if __has_feature(address_sanitizer)
  static constexpr bool isLarge(size_t) { return true; }
#else
  static constexpr bool isLarge(size_t size) { return size > max_size; }
#endif
  struct Link {
    Link *next;
  };
  Link *freed[std::countr_zero(max_size / min_size) + 1] = {};

  Link *&freedOf(size_t size) { return freed[std::countr_zero(size / min_size)]; }

  void *allocateBlock(size_t size) {
    assert(std::has_single_bit(size) && size >= min_size);
    if (isLarge(size))
      return checkedMalloc(size);
    if (Link *&list = freedOf(size)) {
      Link *block = list;
      list = block->next;
      return block;
    }
    return allocate(size, min_size);
  }
  [[gnu::noinline]] void *allocateInNewRoom(size_t size, size_t align) {
    makeRoom(size + align);
    return allocate(size, align);
  }

public:
  // For the thread that uses this arena.
  Temp temp;

  void *allocate(size_t size, size_t align = 8) {
    const size_t padding = -reinterpret_cast<uintptr_t>(cur) & (align - 1);
    // As a tail call, so that the usual path saves no registers.
    if (size + padding > size_t(end - cur)) [[unlikely]]
      return allocateInNewRoom(size, align);
    char *p = cur + padding;
    cur = p + size;
    return p;
  }
  void reset() {
    Chunks::reset();
    std::fill(std::begin(freed), std::end(freed), nullptr);
  }
  // Frees what allocate() has returned since the mark was taken. Not for blocks. With ASan the memory is not used
  // again.
  void rewind(Mark m) {
#if __has_feature(address_sanitizer)
    for (Chunk *c = chunks; c; c = c->next) {
      char *const begin = c == m.chunk ? m.cur : reinterpret_cast<char *>(c + 1);
      __asan_poison_memory_region(begin, (c == chunks ? cur : reinterpret_cast<char *>(c + 1) + c->size) - begin);
      if (c == m.chunk)
        break;
    }
#else
    if (chunks == m.chunk) {
      cur = m.cur;
      return;
    }
    // The last chunk is the largest one.
    while (chunks->next != m.chunk)
      free(std::exchange(chunks->next, chunks->next->next));
    cur = reinterpret_cast<char *>(chunks + 1);
#endif
  }
  // Whether nothing was allocated after `p`.
  template <class T> bool isLast(const T *p) const { return reinterpret_cast<const char *>(p + 1) == cur; }
  template <class T, class... Args> T *create(Args &&...args) {
    static_assert(std::is_trivially_destructible_v<T>);
    return new (allocate(sizeof(T), alignof(T))) T{std::forward<Args>(args)...};
  }
  template <class T> std::span<T> copy(std::span<const T> x) {
    static_assert(std::is_trivially_copyable_v<T>);
    if (x.empty())
      return {};
    T *p = static_cast<T *>(allocate(x.size_bytes(), alignof(T)));
    memcpy(static_cast<void *>(p), x.data(), x.size_bytes());
    return {p, x.size()};
  }
  // Of elements that are zero.
  template <class T> std::span<T> array(size_t n) {
    static_assert(std::is_trivially_destructible_v<T>);
    T *p = static_cast<T *>(allocate(n * sizeof(T), alignof(T)));
    std::uninitialized_value_construct_n(p, n);
    return {p, n};
  }
  // With a zero after the end.
  std::string_view save(std::string_view s) {
    char *p = static_cast<char *>(allocate(s.size() + 1, 1));
    if (!s.empty())
      memcpy(p, s.data(), s.size());
    p[s.size()] = 0;
    return {p, s.size()};
  }

  // Any arena may have the next block of an array.
  static const void *identity() {
    static constexpr char id = 0;
    return &id;
  }
  void *grow(void *p, size_t old_size, size_t size) {
    void *new_block = allocateBlock(size);
    if (old_size) {
      memcpy(new_block, p, old_size);
      release(p, old_size);
    }
    return new_block;
  }
  void release(void *p, size_t size) {
    if (isLarge(size))
      return free(p);
    Link *block = static_cast<Link *>(p);
    block->next = std::exchange(freedOf(size), block);
  }
};
} // namespace lamvil
