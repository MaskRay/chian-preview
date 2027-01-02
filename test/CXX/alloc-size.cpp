// The sizes of what functions with alloc_size return, against clang.
// RUN: clang++ -w -O2 -DREF=1 %s -o %t.ref && lamvil++ -w -fno-clang -verify -O2 -DREF=0 %s -o %t
// RUN: %t.ref > %t.expected; %t | diff %t.expected -
#include <stdio.h>
#include <stdlib.h>
#define ALLOC(...) __attribute__((alloc_size(__VA_ARGS__), noinline))
#define SHOW(p) printf("%d: %ld %ld %ld %ld\n", __LINE__, long(__builtin_object_size(p, 0)), long(__builtin_object_size(p, 1)), long(__builtin_object_size(p, 2)), long(__builtin_object_size(p, 3)))
// clang takes the numbers for parameters of the IR, where such a struct is two. lamvil counts those of the source, as
// GCC does.
#define AS_SOURCE(p, n) if (!REF && __builtin_object_size(p, 0) != n) printf("%d: not " #n "\n", __LINE__)
struct Pair { long a, b; };
struct Tail { int n; char tail[]; };
ALLOC(1) void *one(size_t n) { return malloc(n); }
ALLOC(1, 2) void *two(size_t n, size_t m) { return calloc(n, m); }
ALLOC(1) void *small(int n) { return n < 0 ? nullptr : malloc(n); }
ALLOC(1, 2) void *narrow(int n, int m) { return n < 0 ? nullptr : calloc(n, m); }
// Parameters in front that are passed in two registers, in none and on the stack.
ALLOC(2) void *after_pair(Pair, size_t n) { return malloc(n); }
ALLOC(2, 4) void *between(__int128, size_t n, Pair, size_t m) { return calloc(n, m); }
struct Empty {};
ALLOC(3) void *after_empty(Empty, Pair, size_t n) { return malloc(n); }
// Not in one register: no size.
ALLOC(1) void *wide(__int128 n) { return malloc(n); }
ALLOC(1) void *earlier(size_t);
void *earlier(size_t n) { return malloc(n); }
__attribute__((noinline)) void *later(size_t);
__attribute__((alloc_size(1))) void *later(size_t);
void *later(size_t n) { return malloc(n); }
struct Pool {
  ALLOC(2) void *get(size_t n) { return malloc(n); }
  ALLOC(3, 4) void *grid(int, size_t n, size_t m) { return calloc(n, m); }
  static ALLOC(1) void *shared(size_t n) { return malloc(n); }
};
// As kmalloc_array() of Linux: null and the object join until the branch is known.
__attribute__((alloc_size(1, 2))) static inline void *checked(size_t n, size_t m) {
  size_t size;
  return __builtin_mul_overflow(n, m, &size) ? nullptr : one(size);
}

int main(int argc, char **) {
  Pool pool;
  void *p = one(48); SHOW(p);
  p = two(6, 7); SHOW(p);
  p = two(size_t(-1) / 2, 3); SHOW(p);
  p = two(size_t(1) << 32, size_t(1) << 32); SHOW(p);
  p = small(-1); SHOW(p);
  p = narrow(65536, 65537); SHOW(p);
  p = after_pair({}, 21); AS_SOURCE(p, 21);
  p = between(0, 3, {}, 5); AS_SOURCE(p, 15);
  p = after_empty({}, {}, 23); SHOW(p);
  p = earlier(12); SHOW(p);
  p = later(13); SHOW(p);
  p = pool.get(14); SHOW(p);
  p = pool.grid(0, 3, 9); SHOW(p);
  p = Pool::shared(15); SHOW(p);
  char *c = static_cast<char *>(one(100)); SHOW(c + 40); SHOW(c + 400);
  Tail *t = static_cast<Tail *>(one(sizeof(Tail) + 9)); SHOW(t->tail);
  p = argc > 1 ? one(20) : one(30); SHOW(p);
  p = one(argc * 10); SHOW(p);
  p = checked(3, 11); SHOW(p);
  p = checked(0, 11); SHOW(p);
  // The argument of a size that no register has.
  p = wide(argc); printf("%d\n", p != nullptr);
}
