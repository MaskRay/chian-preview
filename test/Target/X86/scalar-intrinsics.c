// Operations on element 0 that keep the others, and loads and stores of a half, are one instruction.
// RUN: lamvil -fno-clang -verify -O2 -S %s -o %t.s && FileCheck %s < %t.s && clang -c %t.s -o /dev/null
// RUN: lamvil -fno-clang -verify -O2 -mavx -S %s -o %t.avx.s && FileCheck %s --check-prefix=AVX < %t.avx.s && clang -c %t.avx.s -o /dev/null
// RUN: not lamvil -fno-clang -DREGISTER -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=REGISTER
#include <emmintrin.h>
#ifdef REGISTER
// REGISTER: error:
void reg(void) { __asm__("movhpd %xmm0, %xmm1"); }
#endif

// CHECK-LABEL: add:
// CHECK:       addsd xmm0, xmm1
// CHECK-NEXT:  ret
// AVX-LABEL:   add:
// AVX:         vaddsd xmm0, xmm0, xmm1
// AVX-NEXT:    ret
__m128d add(__m128d x, __m128d y) { return _mm_add_sd(x, y); }
// CHECK-LABEL: divide:
// CHECK:       divss xmm0, xmm1
// CHECK-NEXT:  ret
__m128 divide(__m128 x, __m128 y) { return _mm_div_ss(x, y); }
// CHECK-LABEL: subtract_loaded:
// CHECK:       subsd xmm0, qword ptr [rdi]
// CHECK-NEXT:  ret
__m128d subtract_loaded(__m128d x, const double *p) { return _mm_sub_sd(x, _mm_load_sd(p)); }
// The difference to another vector is no operation on x[0].
// CHECK-LABEL: other:
// CHECK:       subsd xmm1, xmm0
// CHECK-NEXT:  movsd xmm0, xmm1
// CHECK-NEXT:  ret
__m128d other(__m128d x, __m128d y) { return (__m128d){y[0] - x[0], x[1]}; }

// CHECK-LABEL: root:
// CHECK:       sqrtsd xmm1, xmm1
// CHECK-NEXT:  movsd xmm0, xmm1
// CHECK-NEXT:  ret
__m128d root(__m128d x, __m128d y) { return _mm_sqrt_sd(x, y); }
// CHECK-LABEL: only_low:
// CHECK:       movq xmm0, xmm0
// CHECK-NEXT:  ret
__m128d only_low(double x) { return _mm_set_sd(x); }

// CHECK-LABEL: load_high:
// CHECK:       movhpd xmm0, qword ptr [rdi]
// CHECK-NEXT:  ret
// AVX-LABEL:   load_high:
// AVX:         vmovhpd xmm0, xmm0, qword ptr [rdi]
__m128d load_high(__m128d x, const double *p) { return _mm_loadh_pd(x, p); }
// CHECK-LABEL: load_low:
// CHECK:       movlpd xmm0, qword ptr [rdi]
// CHECK-NEXT:  ret
__m128d load_low(__m128d x, const double *p) { return _mm_loadl_pd(x, p); }
// CHECK-LABEL: store_high:
// CHECK:       movhpd qword ptr [rdi], xmm0
// CHECK-NEXT:  ret
// AVX-LABEL:   store_high:
// AVX:         vmovhpd qword ptr [rdi], xmm0
void store_high(double *p, __m128d x) { _mm_storeh_pd(p, x); }
