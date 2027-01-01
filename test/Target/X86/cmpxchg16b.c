// Atomic objects of 16 bytes, by cmpxchg16b with -mcx16 and by libatomic without it, against clang.
// RUN: rm -rf %t && mkdir %t && cd %t && clang -w -mcx16 %s -o ref -latomic -pthread && ./ref > ref.out && FileCheck %s < ref.out
// RUN: lamvil -fno-clang -w -verify -O0 -mcx16 %s -o a0 -latomic -pthread && ./a0 | diff ref.out -
// RUN: lamvil -fno-clang -w -verify -O2 -mcx16 %s -o a2 -latomic -pthread && ./a2 | diff ref.out -
// Only the object that is not aligned needs libatomic.
// RUN: llvm-nm -u a0 a2 | FileCheck %s --check-prefix=CALLS --implicit-check-not=__atomic_
// CALLS-COUNT-2: U __atomic_{{load|store}}
// CALLS-COUNT-2: U __atomic_{{load|store}}
// RUN: lamvil -fno-clang -w -verify -O0 %s -o b0 -latomic -pthread && ./b0 | diff ref.out -
// RUN: lamvil -fno-clang -w -verify -O2 -mcx16 -mno-cx16 %s -o b2 -latomic -pthread && ./b2 | diff ref.out -
// RUN: lamvil -fno-clang -mcx16 -dM -E %s | FileCheck %s --check-prefix=MACRO
// RUN: not lamvil -fno-clang --target=arm64-apple-macosx15 -mcx16 -c %s -o arm.o 2>&1 | FileCheck %s --check-prefix=ARM
// MACRO: #define __GCC_HAVE_SYNC_COMPARE_AND_SWAP_16 1
// ARM: -mcx16
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

typedef __int128 T;
typedef struct { void *p; long n; } Pair;
typedef struct __attribute__((packed, aligned(8))) { T v; } Packed;
#define BIG(high, low) ((T)(high) << 64 | (unsigned long)(low))
static void show(const char *name, T x) { printf("%s %lx %lx\n", name, (long)(x >> 64), (long)x); }

#ifdef __GCC_HAVE_SYNC_COMPARE_AND_SWAP_16
_Static_assert(__atomic_always_lock_free(16, 0) && !__atomic_always_lock_free(32, 0), "");
#else
_Static_assert(!__atomic_always_lock_free(16, 0), "");
#endif

__attribute__((noinline)) void integers(_Atomic T *a, T x) {
  atomic_store(a, x); show("store", atomic_load(a));
  show("exchange", atomic_exchange(a, x + 1));
  // The carry and the borrow reach the upper half.
  show("add", atomic_fetch_add(a, BIG(0, -1))); show("sub", atomic_fetch_sub(a, BIG(1, 5)));
  show("and", atomic_fetch_and(a, ~BIG(2, 2))); show("or", atomic_fetch_or(a, BIG(8, 1))); show("xor", atomic_fetch_xor(a, -1));
  *a += 3; (*a)++; *a *= -7; show("operators", --*a);
  T e = 0; int r = atomic_compare_exchange_strong(a, &e, 1); printf("%d ", r); show("seen", e);
  // One half is the same.
  e ^= BIG(1, 0); r = atomic_compare_exchange_strong(a, &e, 1); printf("%d ", r);
  e ^= 1; r = atomic_compare_exchange_strong(a, &e, 1); printf("%d ", r);
  r = atomic_compare_exchange_weak(a, &e, BIG(4, 2)); printf("%d ", r); show("changed", *a);
}

__attribute__((noinline)) void builtins(T *a, T x) {
  show("sync", __sync_val_compare_and_swap(a, *a, x)); printf("%d\n", __sync_bool_compare_and_swap(a, x + 1, 0));
  show("nand", __sync_nand_and_fetch(a, BIG(3, 3))); show("new", __atomic_add_fetch(a, x, __ATOMIC_RELAXED));
  // With a size in the name, which the pointer decides, not the name.
  show("sized", __sync_fetch_and_add_16(a, 1)); show("swap", __sync_val_compare_and_swap_16(a, *a, x));
  int n = 5; printf("%d %d %zu\n", __sync_add_and_fetch_4(&n, 1), __sync_bool_compare_and_swap_8(a, x, 2), sizeof __sync_fetch_and_or_1(&n, 0));
  T v = x, old; __atomic_exchange(a, &v, &old, 5); show("old", old); __atomic_store(a, &old, 5); __atomic_load(a, &v, 5); show("load", v);
}

__attribute__((noinline)) void others(_Atomic Pair *p, _Atomic long double *d, Packed *unaligned) {
  Pair e = {0, 4}, n = {p, 9};
  atomic_store(p, e); int r = atomic_compare_exchange_strong(p, &e, n); Pair now = atomic_exchange(p, e); printf("%d %d %ld\n", r, now.p == p, now.n);
  atomic_store(d, 1.5L); long double f = 1.5L; r = atomic_compare_exchange_strong(d, &f, 2.5L); printf("%d %Lg\n", r, atomic_load(d));
  Packed x = {7}; __atomic_store(unaligned, &x, 5); x.v = 0; __atomic_load(unaligned, &x, 5); show("unaligned", x.v);
}

static _Atomic T counter;
static void *count(void *step) { for (int i = 0; i < 20000; ++i) counter += BIG(1, step); return 0; }

int main(void) {
  _Atomic T a; integers(&a, BIG(5, -1)); T b = 77; builtins(&b, BIG(9, 10));
  _Atomic Pair p; _Atomic long double d; _Alignas(16) char room[32]; others(&p, &d, (Packed *)(room + 8));
  pthread_t t; pthread_create(&t, 0, count, (void *)3); count((void *)5); pthread_join(t, 0); show("threads", counter);
}
// CHECK: threads 9c40 27100
