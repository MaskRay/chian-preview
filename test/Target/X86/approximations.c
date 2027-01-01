// Approximations of 1 / x and 1 / sqrt(x), which depend on the processor.
// RUN: rm -rf %t && mkdir -p %t && cd %t
// RUN: lamvil -fno-clang -O2 -c %s -o a.o && llvm-objdump -d --no-show-raw-insn a.o | FileCheck %s
// RUN: clang -O0 %s -o clang && ./clang > expected
// RUN: lamvil -fno-clang -O0 %s -o O0 && ./O0 | diff expected -
// RUN: lamvil -fno-clang -O2 %s -o O2 && ./O2 | diff expected -
// RUN: lamvil -fno-clang -O2 -emit-llvm -S %s -o a.ll && clang a.ll -o llvm && ./llvm | diff expected -
#include <stdio.h>
#include <xmmintrin.h>
#define N __attribute__((noinline))

// CHECK-LABEL: <rcp_ps>:
// CHECK-NEXT:  rcpps %xmm0, %xmm0
// CHECK-NEXT:  retq
N __m128 rcp_ps(__m128 a) { return _mm_rcp_ps(a); }
// CHECK-LABEL: <rsqrt_ps>:
// CHECK-NEXT:  rsqrtps (%rdi), %xmm0
// CHECK-NEXT:  retq
N __m128 rsqrt_ps(__m128 *a) { return _mm_rsqrt_ps(*a); }
N __m128 rcp_ss(__m128 a) { return _mm_rcp_ss(a); }
N __m128 rsqrt_ss(__m128 a) { return _mm_rsqrt_ss(a); }
// A value that lives across the instruction.
N __m128 step(__m128 a, __m128 b) { return _mm_add_ps(_mm_mul_ps(a, b), _mm_rsqrt_ps(_mm_add_ps(a, b))); }

static void print(__m128 v) { printf("%a %a %a %a\n", v[0], v[1], v[2], v[3]); }
int main(void) {
  __m128 a = _mm_setr_ps(3, 0.1f, 1e30f, 0), b = _mm_setr_ps(7, 1e-30f, -2, __builtin_inff());
  print(rcp_ps(a)), print(rcp_ps(b)), print(rsqrt_ps(&a)), print(rsqrt_ps(&b));
  print(rcp_ss(a)), print(rsqrt_ss(b)), print(step(a, a));
}
