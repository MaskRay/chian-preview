// The code generator of -O0 also gets functions that call setjmp at -O2, whose loops can be vectorized. No other vector
// operation is in this file: the driver would compile it again without them.
// RUN: lamvil -fno-clang -verify -O2 %s -o %t && %t | FileCheck %s
#include <setjmp.h>
#include <stdio.h>
jmp_buf buffer;
#define FILL(T, name, value)                                                                                           \
  __attribute__((noinline)) void name(T *p, int n) {                                                                   \
    if (setjmp(buffer))                                                                                                \
      return;                                                                                                          \
    for (int i = 0; i < n; i++)                                                                                        \
      p[i] = value;                                                                                                    \
  }
FILL(signed char, chars, 5)
FILL(short, shorts, -300)
FILL(int, ints, 65)
FILL(long, longs, 0x123456789)
FILL(float, floats, 1.5f)
FILL(double, doubles, -2.25)
#define TEST(T, name, format)                                                                                          \
  {                                                                                                                    \
    T a[40] = {0};                                                                                                     \
    int same = 1;                                                                                                      \
    name(a, 39);                                                                                                       \
    for (int i = 1; i < 39; i++)                                                                                       \
      same &= a[i] == a[0];                                                                                            \
    printf(#name " " format " %d " format "\n", a[0], same, a[39]);                                                    \
  }
int main(void) {
  TEST(signed char, chars, "%d") // CHECK:      chars 5 1 0
  TEST(short, shorts, "%d")      // CHECK-NEXT: shorts -300 1 0
  TEST(int, ints, "%d")          // CHECK-NEXT: ints 65 1 0
  TEST(long, longs, "%lx")       // CHECK-NEXT: longs 123456789 1 0
  TEST(float, floats, "%g")      // CHECK-NEXT: floats 1.5 1 0
  TEST(double, doubles, "%g")    // CHECK-NEXT: doubles -2.25 1 0
}
