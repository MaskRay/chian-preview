// The direct generator against clang.
// RUN: clang -w %s -o %t.ref -lm && %t.ref > %t.expected
// RUN: lamvil -w -fno-clang -O0 -stats %s -o %t.O0 -lm 2>&1 | FileCheck %s --implicit-check-not=direct: && %t.O0 | diff %t.expected -
// RUN: lamvil -w -fno-clang -O1 -stats %s -o %t.O1 -lm 2>&1 | FileCheck %s --implicit-check-not=direct: && %t.O1 | diff %t.expected -
// CHECK: stats
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>
typedef float v2 __attribute__((vector_size(8))); typedef int v4 __attribute__((vector_size(16))); typedef short s4 __attribute__((vector_size(8)));
#define N __attribute__((noinline))
N float ex(v2 a, int i) { return a[i]; } N float e1(v2 a) { return a[1]; } N v2 in(v2 a, float x) { a[1] = x; return a; } N v2 in0(v2 a, float x) { a[0] = x; return a; }
N v2 inv(v2 a, float x, int i) { a[i] = x; return a; } N int ex4(v4 a, int i) { return a[i]; } N v4 in4(v4 a, int x, int i) { a[i] = x; return a; }
N short es(s4 a) { return a[2]; } N s4 is(s4 a, short x) { a[3] = x; return a; }
#define C(T, n) N int n(T x, int k) { switch (k) { case 0: return __builtin_isfpclass(x, 3); case 1: return __builtin_isfpclass(x, 0x204); case 2: return __builtin_isfpclass(x, 0x1f8); case 3: return __builtin_isfpclass(x, 0x108); \
 case 4: return __builtin_isfpclass(x, 0x90); case 5: return __builtin_isfpclass(x, 0x60); case 6: return __builtin_isfpclass(x, 0x3fc); case 7: return __builtin_isfpclass(x, 0x3c0); case 8: return __builtin_isfpclass(x, 0x3f); case 9: return __builtin_isfpclass(x, 0x1f7); case 10: return __builtin_isfpclass(x, 0x4); } return -1; }
C(float, cf) C(double, cd) C(long double, cl)
int classes(void) {
  v2 a = {1.5f, 2.5f}; printf("%g %g %g\n", ex(a, 0), ex(a, 1), e1(a)); a = in(a, 7); printf("%g %g\n", a[0], a[1]); a = in0(a, 9); a = inv(a, 3, 1); printf("%g %g\n", a[0], a[1]);
  v4 b = {1, 2, 3, 4}; b = in4(b, 50, 2); printf("%d %d %d\n", ex4(b, 1), ex4(b, 2), ex4(b, 3)); s4 s = {1, 2, 3, 4}; s = is(s, -9); printf("%d %d %d\n", es(s), s[3], s[0]);
  double t[] = {0.0, -0.0, 1, -1, INFINITY, -INFINITY, NAN, -NAN, 1e-310, -1e-310, 1e-42};
  for (int i = 0; i < 11; i++) { for (int k = 0; k < 11; k++) printf("%d%d%d ", !!cf(t[i], k), !!cd(t[i], k), !!cl(i == 8 ? 0x1p-16440L : i == 9 ? -0x1p-16440L : t[i], k)); puts(""); }
  printf("%g %g %g %g\n", floor(-1.5), ceil(1.2), trunc(-7.9), (double)floorf(2.5f));
  return 0;
}
struct P { int x; double y; }; struct Big { long a[8]; };
static int g[10]; _Thread_local int tl = 3;
int sum(int n, ...) { va_list ap; va_start(ap, n); int s = 0; for (int i = 0; i < n; i++) s += va_arg(ap, int); double d = va_arg(ap, double); va_end(ap); return s + (int)d; }
struct P mk(int a) { struct P p = {a, a * 1.5}; return p; }
struct Big big(struct Big b, int k) { for (int i = 0; i < 8; i++) b.a[i] += k; return b; }
long double ld(long double a, long double b) { return a * b + 1; }
__int128 m128(__int128 a, __int128 b) { return a * b / 3 + (a << 70) - (b >> 5); }
int sw(int x) { switch (x) { case 1: return 10; case 5: return 50; case 7: return 70; case 100: return 1; case -3: return 33; case 200: return 2; default: return 0; } }
unsigned long u2(double d) { return (unsigned long)d; }
int main(void) {
  classes();
  for (int i = 0; i < 10; i++) g[i] = i * i;
  int s = 0; for (int i = 0; i < 10; i++) s += g[i];
  printf("%d %d\n", s, sum(3, 1, 2, 3, 4.5));
  struct P p = mk(7); printf("%d %f\n", p.x, p.y);
  struct Big b; memset(&b, 0, sizeof b); b = big(b, 5); printf("%ld\n", b.a[7]);
  printf("%Lf\n", ld(2.5L, 4)); printf("%lld\n", (long long)m128(1000000007, 998244353));
  printf("%d %d %d %d\n", sw(1), sw(-3), sw(200), sw(6)); printf("%lu\n", u2(1.5e19));
  tl += 4; printf("%d %d\n", tl, __builtin_thread_pointer() == *(void **)__builtin_thread_pointer()); unsigned char c = 250; c += 10; printf("%d %s\n", c, c > 3 ? "gt" : "le");
  int x = 5; __builtin_ia32_pause(); __atomic_fetch_add(&x, 3, __ATOMIC_SEQ_CST); __atomic_fetch_and(&x, 12, __ATOMIC_SEQ_CST); printf("%d %d\n", x, __builtin_popcount(x * 77));
}
