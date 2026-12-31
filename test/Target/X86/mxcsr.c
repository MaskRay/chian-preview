// _mm_getcsr() and _mm_setcsr() read and write MXCSR, whose rounding mode affects later operations.
// RUN: lamvil -fno-clang -O0 %s -o %t0 && %t0
// RUN: lamvil -fno-clang -verify -O2 %s -o %t2 && %t2
// RUN: lamvil -fno-clang -verify -O2 -c %s -o %t.o
// RUN: llvm-objdump -d --no-show-raw-insn --no-leading-addr %t.o | FileCheck %s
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
  return !(up > nearest && third() == nearest);
}
