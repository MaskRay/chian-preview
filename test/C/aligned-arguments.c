// RUN: clang -w -DCALLEE -c %s -o %t.callee && clang -w -c %s -o %t.caller
// RUN: lamvil -fno-clang -w -O0 -DCALLEE -c %s -o %t.1 && lamvil -fno-clang -w -O0 -c %s -o %t.2 && clang %t.1 %t.2 -o %t.exe && %t.exe
// RUN: clang %t.callee %t.2 -o %t.exe && %t.exe && clang %t.1 %t.caller -o %t.exe && %t.exe
// RUN: lamvil -fno-clang -w -O2 -DCALLEE -c %s -o %t.1 && lamvil -fno-clang -w -O2 -c %s -o %t.2 && clang %t.1 %t.2 -o %t.exe && %t.exe
// RUN: clang %t.callee %t.2 -o %t.exe && %t.exe && clang %t.1 %t.caller -o %t.exe && %t.exe
// A caller does not see the alignment of a typedef, and the callee aligns its copy itself.
#include <stdarg.h>
#include <stdlib.h>
#define ALIGNED(n) __attribute__((aligned(n)))
struct S {
  long a, b, c;
};
typedef struct S Struct ALIGNED(32);
typedef _Complex double Complex ALIGNED(32);
typedef _Complex long double LowComplex ALIGNED(8);
void named(int i, Struct s, int j, LowComplex c, int k, Complex d);
void variable(int n, ...);
#ifdef CALLEE
static void check(int is_right) {
  if (!is_right)
    abort();
}
void named(int i, Struct s, int j, LowComplex c, int k, Complex d) {
#ifdef __lamvil__
  Struct *volatile p = &s;
  check((unsigned long)p % 32 == 0);
#endif
  check(s.a == 1 && s.c == 3 && __real c == 4 && __imag c == 5 && __real d == 6 && __imag d == 7 && i + j + k == 6);
}
void variable(int n, ...) {
  va_list list;
  va_start(list, n);
  for (int i = 0; i != n; ++i)
    check(va_arg(list, double) == i);
  Struct s = va_arg(list, Struct);
  check(s.a == 1 && s.b == 2 && s.c == 3 && va_arg(list, int) == 8);
  Complex c = va_arg(list, Complex);
  check(__real c == 6 && __imag c == 7);
  LowComplex d = va_arg(list, LowComplex);
  check(__real d == 4 && __imag d == 5 && va_arg(list, int) == 9);
  va_end(list);
}
#else
int main() {
  Struct s = {1, 2, 3};
  LowComplex c = 4 + 5.0i;
  Complex d = 6 + 7.0i;
  named(1, s, 2, c, 3, d);
  variable(0, s, 8, d, c, 9);
  variable(7, 0., 1., 2., 3., 4., 5., 6., s, 8, d, c, 9);
  variable(9, 0., 1., 2., 3., 4., 5., 6., 7., 8., s, 8, d, c, 9);
}
#endif
