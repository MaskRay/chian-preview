// A comparison of a result with zero reads the flags of the instruction that computes it. The overflow flag is that of
// the operation, so that "less" is the sign flag.
// RUN: lamvil -fno-clang -fwrapv -verify -O2 %s -o %t && %t
// RUN: lamvil -fno-clang -fwrapv -O2 -S %s -o - | FileCheck %s
#include <limits.h>
#define NOINLINE __attribute__((noinline))
int calls;
NOINLINE void hit(void) { ++calls; }

// CHECK-LABEL: difference:
// CHECK:       sub e{{[a-z]+}}, esi
// CHECK-NEXT:  j{{n?}}s
NOINLINE int difference(int a, int b) {
  int d = a - b;
  if (d < 0)
    hit();
  return d;
}
// CHECK-LABEL: positive:
// CHECK:       sub rdi, rsi
// CHECK-NEXT:  cmovns
NOINLINE long positive(long a, long b) { return a - b >= 0 ? a - b : 0; }
// CHECK-LABEL: count_down:
// CHECK:       dec
// CHECK-NEXT:  jns
NOINLINE int count_down(const int *p, int i) {
  int s = 0;
  do {
    s = s * 3 + p[i];
    hit();
  } while (--i >= 0);
  return s;
}
// CHECK-LABEL: element:
// CHECK:       call
// CHECK-NEXT:  cdqe
NOINLINE long element(const long *p, int a, int b) { return p[difference(a, b)]; }

int main(void) {
  const int p[] = {1, 2, 3};
  const long l[] = {4, 5, 6};
  if (difference(INT_MIN, 1) != INT_MAX || calls != 0 || difference(INT_MAX, -1) != INT_MIN || calls != 1)
    return 1;
  if (positive(LONG_MIN, 1) != LONG_MAX || positive(LONG_MAX, -1) != 0 || positive(7, 3) != 4)
    return 2;
  return count_down(p, 2) != 34 || calls != 4 || element(l + 1, 1, 2) != 4 || element(l, 2, 0) != 6;
}
