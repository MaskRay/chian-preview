// Floating-point and complex numbers, against clang.
// RUN: clang -w %s -o %t.ref -lm
// RUN: lamvil -w -fno-clang -verify %s -o %t.O0 -lm && lamvil -w -fno-clang -verify -O2 %s -o %t.O2 -lm
// RUN: %t.ref > %t.expected; %t.O0 | diff %t.expected - && %t.O2 | diff %t.expected -
#include <stdio.h>
#include <math.h>
#include <fenv.h>
#include <complex.h>
#include <float.h>
// It allows a shortcut that this compiler does not take.
#pragma STDC CX_LIMITED_RANGE ON
typedef _Complex int ci; typedef _Complex long cl; ci g = 3 + 4i; cl h[2] = {1, 2 + 5i}; static int d = &h[1] - &h[0]; ci id(ci x) { return x; } _Complex char cc(_Complex char c) { return c + 1; }
static void integers(void) { ci a = {5, 6}; a = 7 - 2i; ci b = a * g, c = b / g; cl l = a; l += 1i; l *= 2; printf("%d %d %d %d %ld %ld %d\n", __real b, __imag b, __real c, __imag c, __real l, __imag l, d); a = id(~a); a++; --a; b = -a; printf("%d %d %d %d\n", __real a, __imag b, a == b, a != 0); _Complex char x = cc(3 + 1i); printf("%d %d\n", __real x, __imag x); _Complex double z = a; z /= 2; a = z; printf("%g %d\n", __imag z, __imag a); printf("%d %d\n", __imag(g / 2), __real(5 / g)); }
#pragma STDC CX_LIMITED_RANGE OFF
volatile double z = 0, nz = -0.0, one = 1; volatile float fz = 1.5f; volatile long double lz = 2.5L;
// Results in two registers of the x87 unit.
typedef long double _Complex C;
#define N __attribute__((noinline))
N C make(long double a, long double b) { return __builtin_complex(a, b); }
N C pick(int c, C a, C b) { return c ? a * b : a / b; }
N int unused(C a) { for (int i = 0; i < 9; i++) make(i, 1); return make(4, 5) == a; }
// Decimal numbers: halfway between two floats, just beside it, and with 19 and more digits behind the point.
static void literals(void) {
  printf("%a %a %a %a\n", 2097152.125f, 2097152.375f, 2097152.12500000001f, 2097152.37499999999f);
  printf("%La %La %La %a\n", 0.3L, 18446744073709551.615L, .0000000000000000007L, 9007199254740.993);
  printf("%La %a %a\n", 0.12345678901234567891L, 1e-20, 184467440737095516.16);
}
static void results(void) {
  C a = make(1.5L, -2), b = make(3, 0.25L), v[] = {a, pick(1, a, b), pick(0, a, b), cacosl(a), csqrtl(b) + a};
  for (int i = 0; i < 5; i++) printf("%.20Lg %.20Lg\n", creall(v[i]), cimagl(v[i]));
  printf("%d\n", unused(4 + 5i));
}

// FLT_ROUNDS is the rounding mode that fesetround() has set.
static void rounding(void) {
  const int modes[] = {FE_TONEAREST, FE_TOWARDZERO, FE_UPWARD, FE_DOWNWARD};
  for (int i = 0; i < 4; ++i)
    fesetround(modes[i]), printf("%d ", FLT_ROUNDS);
  fesetround(FE_TONEAREST);
  printf("\n");
}

int main(void) {
  rounding();
  literals();
  results();
  double nan = z / z, inf = one / z; printf("%d%d%d%d%d%d\n", nan < 1, nan > 1, nan == nan, nan != nan, !(nan >= 1), nan ? 1 : 0);
  printf("%d %d %d %d %d\n", isnan(nan), isinf(inf), isfinite(inf), signbit(nz) != 0, isnormal(one)); printf("%d %d\n", fpclassify(z) == FP_ZERO, fpclassify(nan) == FP_NAN);
  printf("%g %g %g %Lg\n", fabs(-one), copysign(3, nz), floor(-1.5 * one), fabsl(-lz)); printf("%u %lu %d %ld\n", (unsigned)(3e9 * one), (unsigned long)(1.5e19 * one), (int)-fz, (long)lz);
  printf("%g %g %Lg\n", (double)(unsigned long)~0ul, (float)(unsigned)~0u * fz, (long double)~0ul); double _Complex a = 1 + 2 * I, b = 3 - I; a *= b; b = a / b; a -= 1; a++; printf("%g %g %g %g\n", creal(a), cimag(a), creal(b), cimag(b));
  float _Complex f = conjf(a); printf("%g %g %d %d\n", crealf(f), cimagf(f), a == b, a != 0); printf("%g %g\n", creal(~a), cimag(-a)); double _Complex w = csqrt(-1); printf("%g %g %g\n", creal(w), cimag(w), cabs(3 + 4 * I));
  float x = 0.1f; x += 0.2; x++; x *= 3; printf("%.9g %.17g %La\n", x, 0.1 + 0.2, 0.1L); int i = 7; i *= 1.5; i -= 0.5; printf("%d\n", i); printf("%d %d\n", isgreater(1.0, nan), isunordered(1.0, nan));
  long double l = LDBL_MAX; l = l * 2; printf("%Lg %d\n", l, l > DBL_MAX); __real__ a = 7; printf("%g %g\n", creal(a), __imag__ a); printf("%d\n", !z && !nz && one); float ff = 16777217; printf("%f %f\n", ff, (double)0x1.8p3f); 
 integers();
  // The string of a NaN is not a literal.
  const char *volatile payload = "42"; float fn = __builtin_nanf(payload); double dn = __builtin_nan(payload); long double ln = __builtin_nanl(payload); unsigned long bits[3] = {0}; __builtin_memcpy(&bits[0], &fn, 4); __builtin_memcpy(&bits[1], &dn, 8); __builtin_memcpy(&bits[2], &ln, 8); printf("%lx %lx %lx\n", bits[0], bits[1], bits[2]);
}
