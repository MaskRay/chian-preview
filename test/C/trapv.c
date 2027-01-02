// With -ftrapv, signed arithmetic traps where the result does not fit.
// RUN: clang -w -ftrapv %s -o %t.clang && %t.clang > %t.expected
// RUN: lamvil -fno-clang -verify -ftrapv %s -o %t.O0 && %t.O0 | diff %t.expected -
// RUN: lamvil -fno-clang -verify -O2 -ftrapv -fwrapv %s -o %t.O2 && %t.O2 | diff %t.expected -
// RUN: FileCheck %s < %t.expected
#include <limits.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>

static sigjmp_buf jump;
static void handler(int signal) { siglongjmp(jump, 1); }

#define TEST(NAME, TYPE, RESULT, MIN, MAX)                                                                             \
  __attribute__((noinline)) static RESULT NAME(TYPE a, TYPE b);                                                        \
  static void test_##NAME(void) {                                                                                      \
    static const TYPE values[] = {MIN, MIN + 1, -2, -1, 0, 1, 2, MAX / 2 + 1, MAX - 1, MAX};                           \
    printf("%s", #NAME);                                                                                               \
    for (int i = 0; i != 100; ++i)                                                                                     \
      if (sigsetjmp(jump, 1))                                                                                          \
        printf(" trap");                                                                                               \
      else                                                                                                             \
        printf(" %lld", (long long)NAME(values[i / 10], values[i % 10]));                                              \
    printf("\n");                                                                                                      \
  }                                                                                                                    \
  RESULT NAME(TYPE a, TYPE b)
#define INT128_MAX ((__int128)(~(unsigned __int128)0 >> 1))

// CHECK: add_int trap trap trap trap -2147483648 -2147483647
TEST(add_int, int, int, INT_MIN, INT_MAX) { return a + b; }
TEST(subtract, long, long, LONG_MIN, LONG_MAX) { return a - b; }
TEST(multiply, int, int, INT_MIN, INT_MAX) { return a * b; }
TEST(multiply_long, long, long, LONG_MIN, LONG_MAX) { return a * b; }
TEST(add_wide, __int128, __int128, -INT128_MAX - 1, INT128_MAX) { return a + b; }
TEST(multiply_wide, __int128, __int128, -INT128_MAX - 1, INT128_MAX) { return a * b; }
TEST(negate, int, int, INT_MIN, INT_MAX) { return -a; }
TEST(increment, int, int, INT_MIN, INT_MAX) { return ++a + (b--, 0); }
TEST(assign, long, long, LONG_MIN, LONG_MAX) { return a -= b; }
// The sum of two short fits in int. The conversion back does not trap.
TEST(narrow, short, short, SHRT_MIN, SHRT_MAX) { return ++a + b; }
TEST(unsigned_sum, unsigned, unsigned, 0, UINT_MAX) { return a * 3 + b; }

int main(void) {
  signal(SIGILL, handler);
  test_narrow();
  test_unsigned_sum();
  test_add_int();
  test_subtract();
  test_multiply();
  test_multiply_long();
  test_add_wide();
  test_multiply_wide();
  test_negate();
  test_increment();
  test_assign();
}
