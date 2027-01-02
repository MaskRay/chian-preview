// __builtin_isfpclass with all masks and __builtin_issignaling, at run time and as constants, against clang.
// RUN: clang -w %s -o %t.ref && %t.ref > %t.expected
// RUN: lamvil -w -fno-clang -verify %s -o %t.O0 && %t.O0 | diff %t.expected -
// RUN: lamvil -w -fno-clang -O2 %s -o %t.O2 && %t.O2 | diff %t.expected -
// RUN: not lamvil -fno-clang -ferror-limit=0 -fsyntax-only -DERRORS %s 2>&1 | FileCheck %s --implicit-check-not=error:
int printf(const char *, ...);
#define M4(k) case k: return F(k); case k + 1: return F(k + 1); case k + 2: return F(k + 2); case k + 3: return F(k + 3);
#define M16(k) M4(k) M4(k + 4) M4(k + 8) M4(k + 12)
#define M64(k) M16(k) M16(k + 16) M16(k + 32) M16(k + 48)
#define M256(k) M64(k) M64(k + 64) M64(k + 128) M64(k + 192)
#define F(k) __builtin_isfpclass(x, k)
#define C(x, k) __builtin_isfpclass(x, 1 << k)
#define CONSTANT(x) {C(x, 0), C(x, 1), C(x, 2), C(x, 3), C(x, 4), C(x, 5), C(x, 6), C(x, 7), C(x, 8), C(x, 9), !!__builtin_issignaling(x)}
#define TEST(T, S, NORMAL, SUBNORMAL) \
  static __attribute__((noinline)) int is##S(T x, int k) { switch (k) { M256(0) M256(256) M256(512) M256(768) } return !!__builtin_issignaling(x); } \
  T values##S[] = {__builtin_nans##S(""), __builtin_nan##S(""), -__builtin_inf##S(), -NORMAL, -SUBNORMAL, -0.0, 0.0, SUBNORMAL, NORMAL, __builtin_inf##S()}; \
  const int constants##S[][11] = {CONSTANT(__builtin_nans##S("")), CONSTANT(__builtin_nan##S("")), CONSTANT(-__builtin_inf##S()), CONSTANT(-NORMAL), \
    CONSTANT(-SUBNORMAL), CONSTANT(((T)-0.0)), CONSTANT(((T)0.0)), CONSTANT(SUBNORMAL), CONSTANT(NORMAL), CONSTANT(__builtin_inf##S())}; \
  static void show##S(void) { \
    for (int i = 0; i < 10; ++i) { \
      for (int k = 0; k <= 1024; ++k) printf("%d", is##S(values##S[i], k)); \
      for (int k = 0; k < 11; ++k) printf(" %d", constants##S[i][k]); \
      printf("\n"); \
    } \
  }
TEST(float, f, 0x1p-126f, 0x1p-127f)
TEST(double, , 0x1p-1022, 0x1p-1023)
TEST(long double, l, 0x1p-16382L, 0x1p-16383L)
int main(void) { showf(), show(), showl(); }
#ifdef ERRORS
void errors(double x, int mask) {
  // CHECK: :[[#@LINE+1]]:{{.*}} error: argument to '__builtin_isfpclass' must be a constant integer
  __builtin_isfpclass(x, mask);
  // CHECK: :[[#@LINE+1]]:{{.*}} error: argument value 1024 is outside the valid range [0, 1023]
  __builtin_isfpclass(x, 0x400);
  // CHECK: :[[#@LINE+1]]:{{.*}} error: floating point classification requires an argument of floating point type
  __builtin_isfpclass(mask, 1);
  // CHECK: :[[#@LINE+1]]:{{.*}} error: wrong number of arguments
  __builtin_isfpclass(x);
}
#endif
