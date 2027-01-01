// Conversions of SSE and SSE2, which round like the processor and give 0x80000000 for what does not fit.
// RUN: rm -rf %t && mkdir -p %t && cd %t
// RUN: lamvil -fno-clang -O2 -c %s -o a.o && llvm-objdump -d --no-show-raw-insn a.o | FileCheck %s
// RUN: clang -O0 %s -o clang -lm && ./clang > expected
// RUN: lamvil -fno-clang -O0 %s -o O0 -lm && ./O0 | diff expected -
// RUN: lamvil -fno-clang -O2 %s -o O2 -lm && ./O2 | diff expected -
// RUN: lamvil -fno-clang -O2 -emit-llvm -S %s -o a.ll && clang a.ll -o llvm -lm && ./llvm | diff expected -
#include <emmintrin.h>
#include <fenv.h>
#include <stdio.h>
#define N __attribute__((noinline))

// CHECK-LABEL: <ps_epi32>:
// CHECK-NEXT:  cvtps2dq %xmm0, %xmm0
// CHECK-NEXT:  retq
N __m128i ps_epi32(__m128 a) { return _mm_cvtps_epi32(a); }
// CHECK-LABEL: <tps_epi32>:
// CHECK-NEXT:  cvttps2dq (%rdi), %xmm0
// CHECK-NEXT:  retq
N __m128i tps_epi32(__m128 *a) { return _mm_cvttps_epi32(*a); }
N __m128i pd_epi32(__m128d a) { return _mm_cvtpd_epi32(a); }
N __m128i tpd_epi32(__m128d a) { return _mm_cvttpd_epi32(a); }
N __m128 pd_ps(__m128d a) { return _mm_cvtpd_ps(a); }
N __m128 sd_ss(__m128 a, __m128d b) { return _mm_cvtsd_ss(a, b); }
// CHECK-LABEL: <ss_si32>:
// CHECK-NEXT:  cvtss2si %xmm0, %eax
// CHECK-NEXT:  retq
N int ss_si32(__m128 a) { return _mm_cvtss_si32(a); }
N int tss_si32(__m128 a) { return _mm_cvttss_si32(a); }
N int sd_si32(__m128d a) { return _mm_cvtsd_si32(a); }
N int tsd_si32(__m128d a) { return _mm_cvttsd_si32(a); }
N long long ss_si64(__m128 a) { return _mm_cvtss_si64(a); }
N long long tss_si64(__m128 a) { return _mm_cvttss_si64(a); }
// CHECK-LABEL: <sd_si64>:
// CHECK-NEXT:  cvtsd2si %xmm0, %rax
// CHECK-NEXT:  retq
N long long sd_si64(__m128d a) { return _mm_cvtsd_si64(a); }
N long long tsd_si64(__m128d a) { return _mm_cvttsd_si64(a); }

static void ints(__m128i v) {
  int i[4];
  _mm_storeu_si128((__m128i *)i, v);
  printf("%d %d %d %d\n", i[0], i[1], i[2], i[3]);
}
static void floats(__m128 v) { printf("%a %a %a %a\n", v[0], v[1], v[2], v[3]); }
int main(void) {
  static const int modes[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
  static const volatile double numbers[] = {2.5, -3.5, 0.7, -0.5, 3e9, -1e19, 1e300, __builtin_inf(), __builtin_nan(""), 16777217};
  for (int mode = 0; mode != 4; ++mode) {
    fesetround(modes[mode]);
    for (int i = 0; i != 9; ++i) {
      __m128d d = _mm_setr_pd(numbers[i], numbers[i + 1]);
      __m128 f = _mm_setr_ps(numbers[i], numbers[i + 1], 1.5f, -2.5f);
      ints(ps_epi32(f)), ints(tps_epi32(&f)), ints(pd_epi32(d)), ints(tpd_epi32(d)), floats(pd_ps(d)), floats(sd_ss(f, d));
      printf("%d %d %d %d ", ss_si32(f), tss_si32(f), sd_si32(d), tsd_si32(d));
      printf("%lld %lld %lld %lld\n", ss_si64(f), tss_si64(f), sd_si64(d), tsd_si64(d));
    }
  }
}
