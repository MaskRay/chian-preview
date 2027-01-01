// RUN: lamvil -std=c23 -fno-clang -O0 %s -o %t0 && %t0 | FileCheck %s
// RUN: lamvil -std=c23 -fno-clang -O2 %s -o %t2 && %t2 | FileCheck %s
#include <stdarg.h>
#include <stdio.h>

#define SAME(T, X) _Static_assert(_Generic((X), T: 1, default: 0))
// There is no promotion. A standard type has the higher rank if the widths are equal.
SAME(_BitInt(8), (_BitInt(8))1 + (_BitInt(8))1);
SAME(_BitInt(8), -(_BitInt(8))1);
SAME(int, (_BitInt(8))1 + 1);
SAME(int, (_BitInt(32))1 + 1);
SAME(unsigned, (unsigned _BitInt(32))1 + 1);
SAME(unsigned, (_BitInt(32))1 + 1u);
SAME(_BitInt(33), (_BitInt(33))1 + 1u);
SAME(unsigned _BitInt(33), (unsigned _BitInt(33))1 + (_BitInt(33))1);
SAME(unsigned long, (_BitInt(64))1 + 1ul);
SAME(_BitInt(4), 5wb);
SAME(_BitInt(2), 0wb);
SAME(unsigned _BitInt(3), 5uwb);
SAME(unsigned _BitInt(1), 0UWB);
#if 2wb - 3uwb < 0 || __BITINT_MAXWIDTH__ != 128
#error
#endif
_Static_assert((unsigned _BitInt(9))-1 == 511 && (_BitInt(9))511 == -1);
_Static_assert((unsigned _BitInt(100))-1 >> 99 == 1);
_Static_assert(__builtin_classify_type((_BitInt(9))1) == 18);
_Static_assert(sizeof(_BitInt(17)) == 4 && sizeof(_BitInt(65)) == 16 && _Alignof(_BitInt(33)) == 8);

struct S {
  char c;
  _BitInt(7) small;
  unsigned _BitInt(40) field : 35;
  _BitInt(100) large;
};
_BitInt(7) global = -64;
unsigned _BitInt(12) table[] = {4095, 4096 + 5};

// The unused bits of an argument or result above 32 bits are not specified.
__attribute__((noinline)) _BitInt(33) add(_BitInt(33) a, unsigned _BitInt(5) b) { return a + b; }
__attribute__((noinline)) unsigned _BitInt(40) next(unsigned _BitInt(40) a) { return a + 1; }
__attribute__((noinline)) int select(unsigned _BitInt(7) v) {
  switch (v) {
  case 3:
    return 1;
  case 20 ... 120:
    return 2;
  default:
    return 3;
  }
}
// The range has more values than half of the type: 100 - -50 is negative as a _BitInt(8).
__attribute__((noinline)) int range(_BitInt(8) v) {
  switch (v) {
  case -50 ... 100:
    return 1;
  default:
    return 0;
  }
}
__attribute__((noinline)) long sum(int n, ...) {
  va_list l;
  va_start(l, n);
  const long r = va_arg(l, _BitInt(7)) * 1000L + va_arg(l, unsigned _BitInt(40));
  va_end(l);
  return r;
}

int main(void) {
  volatile unsigned _BitInt(5) v = 30;
  ++v, ++v;
  // CHECK: 0 31 -2 25
  printf("%d ", (int)v);
  printf("%d ", (int)(unsigned _BitInt(5))~v);
  _BitInt(5) s = 30wb;
  unsigned _BitInt(5) u = 30;
  printf("%d %d\n", (int)s, (int)(unsigned _BitInt(5))(u * 15 + u / 2 + (u << 2 & 7) + 8 & 31));
  // CHECK-NEXT: -4294967265 0 1 0
  printf("%ld %ld %d %d\n", (long)add((_BitInt(33))4294967295 + 1, 31), (long)next(-1), next(-1) == 0, next(-1) != 0);
  // CHECK-NEXT: 1 2 3 1 0 1 0
  printf("%d %d %d %d %d %d %d\n", select(3), select(120), select(121), range(-50), range(-51), range(100), range(101));
  // CHECK-NEXT: -63990
  printf("%ld\n", sum(2, global, (unsigned _BitInt(40))10));
  struct S o = {1, -3, -1, (_BitInt(100))1 << 98};
  // CHECK-NEXT: -3 34359738367 2 -1
  printf("%d %ld %d %d\n", (int)o.small, (long)o.field, (int)(o.large >> 97), (int)(o.large * 2 >> 99));
  // CHECK-NEXT: 4095 5 -64.0 0.5
  printf("%d %d %.1f %.1f\n", (int)table[0], (int)table[1], (double)global, (float)(_BitInt(70))-1 * -0.5);
  // CHECK-NEXT: 9 3 7 2 11
  const unsigned _BitInt(11) one = o.c, eight = one << 3;
  printf("%d %d %d %d %d\n", (int)table[0] % 2 + (int)eight, __builtin_ctzg(eight), __builtin_clzg(eight),
         __builtin_popcountg((unsigned _BitInt(11))(eight | one)), __builtin_clzg((unsigned _BitInt(11))(one - 1), 11));
}
