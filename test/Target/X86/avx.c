// The instructions of AVX with 128 bits, and that assemblers make the same of what -S prints.
// RUN: lamvil -fno-clang -verify -O2 -mavx -S %s -o %t.s && FileCheck %s --implicit-check-not=.byte < %t.s
// RUN: lamvil -fno-clang -O2 -mavx -c %s -o %t.1.o && clang -c %t.s -o %t.2.o
// RUN: llvm-objdump -d --no-addresses %t.1.o | grep -v nop | tail -n +3 > %t.expected && llvm-objdump -d --no-addresses %t.2.o | grep -v nop | tail -n +3 | diff %t.expected -
// RUN: lamvil -mavx -dM -E -xc %s | FileCheck %s --check-prefix=MACROS
// RUN: lamvil -mavx -mno-sse4.1 -dM -E -xc %s | FileCheck %s --check-prefix=OFF
// RUN: lamvil -mavx -mno-avx -dM -E -xc %s | FileCheck %s --check-prefix=NO_AVX
// RUN: not lamvil -fno-clang -mavx -c -DARGUMENT='Wide v' %s 2>&1 | FileCheck %s --check-prefix=WIDE
// RUN: not lamvil -fno-clang -mavx -c -DARGUMENT='union { int i; Wide v[1]; } v' %s 2>&1 | FileCheck %s --check-prefix=WIDE
// RUN: lamvil -fno-clang -mavx -c -DARGUMENT='struct { Wide v, w; } v' %s -o /dev/null
// RUN: lamvil -fno-clang -c -DARGUMENT='Wide v' %s -o /dev/null

// MACROS-DAG: #define __AVX__ 1
// MACROS-DAG: #define __POPCNT__ 1
// MACROS-DAG: #define __SSE4_2__ 1
// MACROS-DAG: #define __XSAVE__ 1
// OFF-NOT: __AVX__
// OFF: #define __SSSE3__ 1
// NO_AVX-NOT: __AVX__
// NO_AVX: #define __SSE4_2__ 1
// WIDE: error: {{.*}}vector of 32 bytes as an argument or result with -mavx is not supported yet
typedef int Wide __attribute__((vector_size(32)));
#ifdef ARGUMENT
int f(ARGUMENT) { return 0; }
#else
#include <smmintrin.h>

// CHECK-LABEL: keep:
// CHECK:       vsubsd xmm2, xmm0, xmm1
// CHECK-NEXT:  vaddsd xmm0, xmm0, xmm1
// CHECK-NEXT:  vmulsd xmm0, xmm0, xmm2
double keep(double x, double y) { return (x + y) * (x - y); }

// The result of an instruction that leaves a part of it does not depend on the register before.
// CHECK-LABEL: narrowed:
// CHECK:       vcvtsd2ss xmm0, xmm1, xmm1
// CHECK-LABEL: converted:
// CHECK:       xorps xmm0, xmm0
// CHECK-NEXT:  vcvtsi2sd xmm0, xmm0, edi
float narrowed(double x, double y) { return y; }
double converted(int n) { return n; }

// Loads need no alignment.
// CHECK-LABEL: unaligned:
// CHECK:       vpaddd xmm0, xmm0, xmmword ptr [rdi]
__m128i unaligned(__m128i x, void *p) { return _mm_add_epi32(x, _mm_loadu_si128(p)); }

// CHECK-LABEL: shifted:
// CHECK:       vpslld xmm0, xmm1, 3
// CHECK-LABEL: blended:
// CHECK:       vpblendvb xmm0, xmm0, xmm2, xmm1
__m128i shifted(__m128i x, __m128i y) { return _mm_slli_epi32(y, 3); }
__m128i blended(__m128i x, __m128i mask, __m128i y) { return _mm_blendv_epi8(x, y, mask); }

// The opcode of the store has the shorter prefix.
// CHECK-LABEL: moved:
// CHECK:       vmovaps xmm0, xmm8
__m128 moved(void) {
  __m128 x;
  __asm__("# %0" : "=x"(x) : : "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7");
  return x;
}
#endif
