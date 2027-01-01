// #pragma STDC FENV_ACCESS: the values of operations in all rounding modes and the exceptions that they raise, against
// clang.
// RUN: rm -rf %t && mkdir %t && cd %t
// RUN: clang -w %s -o ref -lm && ./ref > expected
// RUN: lamvil -w -fno-clang -verify %s -o O0 -lm && ./O0 | diff expected -
// RUN: lamvil -w -fno-clang -verify -O2 %s -o O2 -lm && ./O2 | diff expected -
// RUN: clang++ -xc++ -w %s -o ref -lm && ./ref > expected
// RUN: lamvil++ -xc++ -w -fno-clang -verify -O2 %s -o O2 -lm && ./O2 | diff expected -
// RUN: not lamvil -fno-clang -c -DREFUSED=1 %s -o x.o 2>&1 | FileCheck %s
// RUN: not lamvil -fno-clang -c -DREFUSED=2 %s -o x.o 2>&1 | FileCheck %s
// RUN: not lamvil -fno-clang -O2 -c -DREFUSED=3 %s -o x.o 2>&1 | FileCheck %s
// CHECK: #pragma STDC FENV_ACCESS with this {{type or target|operation}} is not supported yet
#include <fenv.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#pragma STDC FENV_ACCESS ON
#if REFUSED == 1
long double f(long double a) { return a * a; }
#elif REFUSED == 2
unsigned long f(double a) { return a; }
#elif REFUSED == 3
typedef double V __attribute__((vector_size(16)));
typedef long M __attribute__((vector_size(16)));
M f(V a, V b) { return a < b; }
#endif

#define OPERATIONS(X, T) \
  X(add, T, a + b) X(subtract, T, a - b) X(multiply, T, a * b) X(divide, T, a / b) X(negate, T, -a) \
  X(less, int, a < b) X(less_equal, int, a <= b) X(greater, int, a > b) X(greater_equal, int, a >= b) \
  X(equal, int, a == b) X(unequal, int, a != b) X(is_less, int, __builtin_isless(a, b)) \
  X(is_greater_equal, int, __builtin_isgreaterequal(a, b)) X(is_unequal, int, __builtin_islessgreater(a, b)) \
  X(is_unordered, int, __builtin_isunordered(a, b)) X(is_nan, int, __builtin_isnan(a)) X(condition, int, a && !b) \
  X(to_int, int, (int)a) X(to_long, long, (long)a) X(to_unsigned, unsigned, (unsigned)a) \
  X(to_char, signed char, (signed char)a) X(to_float, float, (float)a) X(to_double, double, (double)a) \
  X(from_int, T, (T)i) X(from_long, T, (T)l) X(from_unsigned, T, (T)(unsigned)l) X(from_short, T, (T)(short)i) \
  X(third, T, (T)1 / 3) X(tenth, T, a + (T)0.1) X(large, T, (T)16777217) X(half, int, (int)2.5) X(nan, T, 0 / (T)0) \
  X(assign, T, (a += b, a *= 3, a++, --a, a)) X(unused, int, (a / b, (void)(a * b), (void)(float)a, 1)) \
  X(one_arm, T, i ? a : a / b) X(root, T, (T)sqrt(a) + (T)rint(b))
#define DEFINE(name, R, e) __attribute__((noinline)) static R NAME(name)(TYPE a, TYPE b, int i, long l) { return e; }
#define NAME(name) name##_double
#define TYPE double
OPERATIONS(DEFINE, double)
#undef NAME
#undef TYPE
#define NAME(name) name##_float
#define TYPE float
OPERATIONS(DEFINE, float)

// The flags are read before the value is used, and the same operation has another result after fesetround().
__attribute__((noinline)) static int flagsOf(double a, double b) {
  feclearexcept(FE_ALL_EXCEPT);
  double r = a / b;
  int flags = fetestexcept(FE_ALL_EXCEPT);
  volatile double use = r;
  return flags;
}
__attribute__((noinline)) static int differs(double a, double b) {
  fesetround(FE_UPWARD);
  double up = a / b;
  fesetround(FE_DOWNWARD);
  double down = a / b;
  fesetround(FE_TONEAREST);
  return up > down;
}
#pragma STDC FENV_ACCESS OFF
__attribute__((noinline)) static int differsInBlock(double a, double b) {
  {
#pragma STDC FENV_ACCESS ON
    return differs(a, b) + (fesetround(FE_UPWARD), a / b > 1.0 / 3) + (fesetround(FE_TONEAREST), 0);
  }
}
#pragma STDC FENV_ACCESS ON
#ifdef __cplusplus
template <class T> __attribute__((noinline)) static int differsIn(T a, T b) {
  auto divide = [&] { return a / b; };
  fesetround(FE_UPWARD);
  const T up = divide();
  fesetround(FE_DOWNWARD);
  const T down = divide();
  fesetround(FE_TONEAREST);
  return up > down;
}
constexpr double third(double d) { return d / 3; }
static_assert(third(1) > 0.3 && int(2.5 * 2) == 5, "");
#endif

// Constant expressions have the value of the default environment.
static double table[] = {1.0 / 3, 0.1f * 3};
enum { Six = (int)(2.0 * 3) };
static double constants(void) {
  static double third = 1.0 / 3;
  double local[] = {1.0 / 3, 2, 3, 0.1, 5, 6};
  return third + table[0] + table[1] + local[0] + local[3] + Six;
}

static void print(const char *name, int mode, const void *value, size_t size) {
  const int flags = fetestexcept(FE_ALL_EXCEPT);
  unsigned long bits = 0;
  memcpy(&bits, value, size);
  fesetround(FE_TONEAREST);
  printf("%s %d %lx %x\n", name, mode, bits, flags);
  fesetround(mode);
}
#define CALL(name, R, e) \
  { \
    feclearexcept(FE_ALL_EXCEPT); \
    R r = NAME(name)(x, y, i, l); \
    print(#name, modes[m], &r, sizeof r); \
  }
int main(void) {
  static const int modes[] = {FE_TONEAREST, FE_UPWARD, FE_DOWNWARD, FE_TOWARDZERO};
  static const double values[] = {-0.0, 1, 0.1, 1e-310, 1e308, -7.5, 2147483648.0, INFINITY, NAN};
  static const long numbers[] = {0, -1, 16777217, 2147483647, 9007199254740993};
  for (int m = 0; m < 4; m++) {
    fesetround(modes[m]);
    for (int k = 0; k < 9 * 9; k++) {
      const double x = values[k / 9], y = values[k % 9];
      const long l = numbers[k % 5];
      const int i = l;
#undef NAME
#define NAME(name) name##_double
      OPERATIONS(CALL, double)
#undef NAME
#define NAME(name) name##_float
      OPERATIONS(CALL, float)
    }
    const double c = constants();
    print("constants", modes[m], &c, sizeof c);
  }
  fesetround(FE_TONEAREST);
  printf("%d %d %d %d\n", flagsOf(1, 3), flagsOf(1, 0), differs(1, 3), differsInBlock(1, 3));
#ifdef __cplusplus
  printf("%d %d\n", differsIn(1.0, 3.0), differsIn(1.0f, 3.0f));
#endif
}
