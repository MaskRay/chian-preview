// GNU and C11 extensions, atomics, vectors, against clang.
// RUN: clang -w %s -o %t.ref -lm -latomic
// RUN: lamvil -w -fno-clang -verify %s -o %t.O0 -lm -latomic && lamvil -w -fno-clang -verify -O2 %s -o %t.O2 -lm -latomic
// RUN: %t.ref > %t.expected; %t.O0 | diff %t.expected - && %t.O2 | diff %t.expected -
// Needs no function of the library, which the Linux kernel does not have.
// RUN: echo 'int f(int c) { return __builtin_isdigit(c); }' | lamvil -fno-clang -O2 -S -emit-llvm -xc - -o - | grep 'icmp ult i32 .*, 10'
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <alloca.h>
#include <limits.h>
#include <setjmp.h>
static void cl(int *p) { printf("cleanup %d\n", *p); } static int vsum(int n, int m, int a[n][m]) { int s = 0; for (int i = 0; i < n; i++) for (int j = 0; j < m; j++) s += a[i][j]; return s + sizeof(a[0]); }
_Thread_local int tl = 5; static __thread long stl; typedef int v4 __attribute__((vector_size(16))); struct S { int a; atomic_int c; }; jmp_buf jb;
# 1 "inline.h" 3
static inline int unused_until(int a) { return a * 2; }
# 16 "extensions.c"
#define max(a, b) ({ typeof(a) _a = (a); typeof(b) _b = (b); _a > _b ? _a : _b; })
int f(int i) { for (int k = 0; k < 3; k++) { __attribute__((cleanup(cl))) int x = k + i; if (k == 1) continue; if (k == 2) return x * 2; } return 0; }
// The elements of the array are not aligned.
typedef long long l2 __attribute__((vector_size(16)));
struct __attribute__((packed)) Packed { char c; l2 v[2]; } packed;
__attribute__((noinline)) void replace(struct Packed *p, int n, l2 *x) { p->v[n] = *x; }
__attribute__((noinline)) l2 exchange(struct Packed *p, int n, l2 *x) { l2 old = p->v[n]; p->v[n] = *x; return old; }
// Objects that have no instructions: libatomic has the operations.
#define OBJECT(T) { T x, y, z; memset(&x, 1, sizeof x); memset(&y, 2, sizeof y); memset(&z, 0, sizeof z); \
  __atomic_load(&x, &z, 5); printf("%d ", memcmp(&x, &z, sizeof x)); __atomic_store(&x, &y, 3); printf("%d ", x.c[1]); \
  __atomic_exchange(&x, &z, &y, 4); printf("%d %d ", x.c[1], y.c[1]); printf("%d %d ", __atomic_compare_exchange(&x, &y, &z, 0, 5, 5), y.c[2]); \
  printf("%d %d\n", __atomic_compare_exchange(&x, &y, &z, 1, 5, 0), x.c[3]); }
static void objects(void) { OBJECT(struct { char c[6]; }) OBJECT(struct { _Alignas(16) char c[16]; }) OBJECT(struct { char c[512]; }) }
// An operation evaluates each argument once, also those that it does not read.
static void effects(void) {
  int n = 0, x = 1, e = 1; char c = 0;
#define ORDER (n++, 5)
  __atomic_load_n(&x, ORDER); __atomic_load(&x, &e, ORDER); __atomic_store_n(&x, 1, ORDER); __atomic_exchange_n(&x, 1, ORDER); __atomic_fetch_add(&x, 0, ORDER);
  __atomic_compare_exchange_n(&x, &e, 2, (n++, 0), ORDER, ORDER); __atomic_thread_fence(ORDER); __atomic_signal_fence(ORDER); __atomic_test_and_set(&c, ORDER); __atomic_clear(&c, ORDER);
  struct { char c[6]; } large = {0}, other = {0}; __atomic_compare_exchange(&large, &other, &other, (n++, 0), 5, 5);
  printf("%d\n", n);
#undef ORDER
}
// Values that are not in one register, in objects over memory that is not 0.
#define VALUES(T, ...) { _Atomic(T) x; T v[3] = {__VA_ARGS__}, old; memset(&x, 9, sizeof x); atomic_init(&x, v[0]); old = atomic_load(&x); printf("%d ", !memcmp(&old, v, BYTES(T))); \
  atomic_store_explicit(&x, v[1], memory_order_release); old = atomic_exchange(&x, v[2]); printf("%d ", !memcmp(&old, &v[1], BYTES(T))); \
  old = v[0]; printf("%d ", atomic_compare_exchange_strong(&x, &old, v[1])); printf("%d ", !memcmp(&old, &v[2], BYTES(T))); \
  printf("%d ", atomic_compare_exchange_strong_explicit(&x, &old, v[0], memory_order_acq_rel, memory_order_relaxed)); old = atomic_load_explicit(&x, 0); printf("%d %d\n", !memcmp(&old, v, BYTES(T)), (int)sizeof x); }
#define BYTES(T) (_Generic((T *)0, long double *: 10, default: sizeof(T)))
typedef struct { char c[3]; } S3; typedef struct { int i[3]; } S12; typedef struct { char c[512]; } S512; typedef int v2 __attribute__((vector_size(8)));
static void values(void) {
  VALUES(S3, {1, 2, 3}, {4, 5, 6}, {7}) VALUES(S12, {1, 2, 3}, {4, 5, 6}, {7}) VALUES(S512, "abc", "defg", {7}) VALUES(v2, {1, 2}, {3}, {5, 6}) VALUES(__int128, 1, (__int128)5 << 70, -3)
  VALUES(float, 1, 2.5f, -3) VALUES(long double, 1, 2.5L, -3) VALUES(_Complex float, 1, 2.5f + 1.0if, -3) VALUES(_Complex double, 1, 2.5 + 1.0i, -3)
}
// Statement expressions in types that a function declares, attributes behind "*", and the type of _Atomic auto.
static int in_types(int n) {
  struct { int a[({ 3; })]; __typeof__(({ int m = n; m; })) i; } x = {{1, 2}, n}; enum { Size = sizeof(({ 5L; })) };
  int *[[gnu::unused]] const p = &x.i; double d = 2.5; __auto_type _Atomic a = d; const _Atomic __auto_type b = d / 10; a += b;
  return sizeof x + Size + *p + (int)((a + b) * 100);
}

int main(void) {
  __extension__ _Static_assert(sizeof(v4) == 16, "");
  objects(); values(); effects(); printf("%d\n", in_types(7));
  l2 one = {1, 2}; exchange(&packed, 1, &one); one = exchange(&packed, 1, &one); replace(&packed, 0, &one); replace(&packed, 1, &one); printf("%lld %lld\n", one[0], one[1]);
  printf("%d\n", unused_until(4));
  int n = 4, m = 3; int a[n][m]; for (int i = 0; i < n * m; i++) (&a[0][0])[i] = i; printf("%d %d %d\n", vsum(n, m, a), (int)sizeof a, (int)sizeof(int[n + 1])); printf("%d\n", f(10)); tl += 3; stl++; printf("%d %ld\n", tl, stl);
  v4 x = {1, 2, 3, 4}, y = {10, 20, 30, 40}; x = x * y + 1; x[2]++; y = x > 50; printf("%d %d %d %d %d\n", x[0], x[1], x[2], x[3], y[2]); printf("%d\n", max(n, m + 5));
  atomic_int ai = 5; atomic_fetch_add(&ai, 3); ai += 2; ai++; ai *= 2; int e = 22; printf("%d %d %d\n", ai, atomic_compare_exchange_strong(&ai, &e, 9), ai); long l = 1; __sync_fetch_and_add(&l, 5); printf("%ld %ld\n", __atomic_exchange_n(&l, 9, __ATOMIC_SEQ_CST), l);
  int r; printf("%d %d", __builtin_add_overflow(INT_MAX, n, &r), r); unsigned char uc; printf(" %d %d", __builtin_mul_overflow(20, n * 4, &uc), uc); size_t sz; printf(" %d\n", __builtin_mul_overflow(~0ul, 2ul, &sz));
  // The product of two unsigned numbers may not fit in the signed type of twice the width.
#define PRODUCT(from, to) \
  ({ volatile from a = -1; to product; int lost = __builtin_mul_overflow(a, a, &product); printf("%d %lx ", lost, (long)product); })
  PRODUCT(unsigned char, short); PRODUCT(unsigned short, int); PRODUCT(unsigned, long); PRODUCT(unsigned long, __int128); PRODUCT(unsigned, unsigned long);
  printf("%d %d %d %d %x %d %d\n", __builtin_clz(n), __builtin_ctzl(8l * n), (__builtin_popcount)(255 * n), __builtin_ffs(n), __builtin_bswap32(n), __builtin_parity(7), __builtin_clrsb(n)); char *p = alloca(n * 10); strcpy(p, "alloca"); puts(p); printf("%d %d\n", __builtin_constant_p(3), __builtin_constant_p(ai));
  __int128 w = (__int128)LONG_MAX * n; printf("%lx %lx %d\n", (long)(w >> 64), (long)w, w > LONG_MAX); unsigned __int128 uw = w; uw /= 7; printf("%lu %lu\n", (long)(uw % 1000), (long)(uw >> 60)); volatile int vv = 3; vv++; asm volatile("" : "+r"(n) : : "memory"); printf("%d %d\n", vv, n);
  volatile int cnt = 0; if (setjmp(jb) < 3) { cnt++; longjmp(jb, cnt); } printf("%d %s\n", cnt, _Generic(1.0f, float: "float", default: "other")); struct S s = {1, 2}; s.c--; printf("%d %d\n", s.c, abs(-n)); short sh = -5; sh >>= 1; unsigned char u8 = 250; u8 += 10; signed char s8 = 127; s8++; printf("%d %d %d %d\n", sh, u8, s8, -1 < 1u); goto end; { int skip = 3; end: skip = 4; printf("%d\n", skip); } int *ptr = &n; ptr += 2; ptr--; printf("%d %d\n", (int)(ptr - &n), ptr > &n); _Bool b = 5; b--; printf("%d %d\n", b, (_Bool)0.5); return 0; }
