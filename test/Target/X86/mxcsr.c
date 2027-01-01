// _mm_getcsr() and _mm_setcsr() read and write MXCSR, whose rounding mode affects later operations.
// RUN: lamvil -fno-clang -O0 %s -o %t0 -lm && %t0
// RUN: lamvil -fno-clang -verify -O2 %s -o %t2 -lm && %t2
// RUN: lamvil -fno-clang -verify -O2 -c %s -o %t.o
// RUN: llvm-objdump -dr --no-show-raw-insn --no-leading-addr %t.o | FileCheck %s
#include <fenv.h>
#include <xmmintrin.h>

// CHECK-LABEL: <read>:
// CHECK:         stmxcsr
__attribute__((noinline)) unsigned read(void) { return _mm_getcsr(); }

// CHECK-LABEL: <write>:
// CHECK:         ldmxcsr
__attribute__((noinline)) void write(unsigned v) { _mm_setcsr(v); }

// The volatile operand keeps the calls apart: the passes ignore the rounding mode.
volatile double one = 1;
__attribute__((noinline)) double third(void) { return one / 3; }

// Arithmetic stays between the calls that change the mode or read the exceptions.
// CHECK-LABEL: <quotient_up>:
// CHECK:         ldmxcsr
// CHECK:         divsd
// CHECK:         ldmxcsr
__attribute__((noinline)) double quotient_up(double a, double b) {
  const unsigned old = _mm_getcsr();
  _mm_setcsr(old | _MM_ROUND_UP);
  const double result = a / b;
  _mm_setcsr(old);
  return result;
}

// CHECK-LABEL: <sums>:
// CHECK:         R_X86_64_PLT32 fesetround
// CHECK:         cvtsi2sd
// CHECK:         addsd
// CHECK:         R_X86_64_PLT32 fesetround
// CHECK:         mulsd
// CHECK:         addsd
// CHECK:         R_X86_64_PLT32 fesetround
__attribute__((noinline)) void sums(long a, double b, double c, double *out) {
  fesetround(FE_UPWARD);
  const double up = (double)a + b;
  fesetround(FE_DOWNWARD);
  const double down = b * c + 1;
  fesetround(FE_TONEAREST);
  out[0] = up, out[1] = down;
}

// CHECK-LABEL: <is_inexact>:
// CHECK:         R_X86_64_PLT32 feclearexcept
// CHECK:         divsd
// CHECK:         R_X86_64_PLT32 fetestexcept
__attribute__((noinline)) int is_inexact(double a, double b, double *out) {
  feclearexcept(FE_ALL_EXCEPT);
  const double result = a / b;
  const int flags = fetestexcept(FE_INEXACT);
  *out = result;
  return flags != 0;
}

int main(void) {
  // All exceptions are masked, and the mode is round to nearest.
  if ((read() & ~_MM_EXCEPT_MASK) != 0x1f80)
    return 1;
  double nearest = third();
  if (!(read() & _MM_EXCEPT_INEXACT))
    return 2;
  write((read() & ~_MM_EXCEPT_MASK) | _MM_ROUND_UP);
  if (read() != (0x1f80 | _MM_ROUND_UP))
    return 3;
  double up = third();
  _MM_SET_ROUNDING_MODE(_MM_ROUND_NEAREST);
  if (_MM_GET_ROUNDING_MODE() != _MM_ROUND_NEAREST)
    return 4;
  if (!(up > nearest && third() == nearest))
    return 5;
  if (quotient_up(1, 3) != up)
    return 6;
  double out[2];
  sums(1, 0x1p-60, -1, out);
  if (out[0] != 1 + 0x1p-52 || out[1] != 1 - 0x1p-53)
    return 7;
  return !(is_inexact(1, 3, out) && !is_inexact(1, 2, out));
}
