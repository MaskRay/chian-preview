// The instructions return the second operand if one is a NaN or both are zeros, also for rewritten comparisons.
// RUN: mkdir -p %t && cd %t
// RUN: lamvil -fno-clang -O2 -w -c %s -o a.o && llvm-objdump -d --no-show-raw-insn a.o | FileCheck %s
// RUN: clang -O0 -w %s -o clang && ./clang > expected
// RUN: lamvil -fno-clang -O0 -w %s -o O0 && ./O0 | diff expected -
// RUN: lamvil -fno-clang -O2 -w %s -o O2 && ./O2 | diff expected -
#include <emmintrin.h>
#include <stdio.h>
#define N __attribute__((noinline))

// CHECK-LABEL: <min_pd>:
// CHECK-NOT:   cmp
// CHECK:       minpd
N __m128d min_pd(__m128d a, __m128d b) { return _mm_min_pd(a, b); }
// CHECK-LABEL: <max_pd>:
// CHECK:       maxpd
N __m128d max_pd(__m128d a, __m128d b) { return _mm_max_pd(a, b); }
// CHECK-LABEL: <min_ps>:
// CHECK:       minps
N __m128 min_ps(__m128 a, __m128 b) { return _mm_min_ps(a, b); }
// CHECK-LABEL: <max_ps>:
// CHECK:       maxps
N __m128 max_ps(__m128 a, __m128 b) { return _mm_max_ps(a, b); }
// CHECK-LABEL: <min_sd>:
// CHECK:       minsd
N __m128d min_sd(__m128d a, __m128d b) { return _mm_min_sd(a, b); }
// CHECK-LABEL: <max_sd>:
// CHECK:       maxsd
N __m128d max_sd(__m128d a, __m128d b) { return _mm_max_sd(a, b); }
// CHECK-LABEL: <min_ss>:
// CHECK:       minss
N __m128 min_ss(__m128 a, __m128 b) { return _mm_min_ss(a, b); }
// CHECK-LABEL: <max_ss>:
// CHECK:       maxss
N __m128 max_ss(__m128 a, __m128 b) { return _mm_max_ss(a, b); }

N __m128d constant_first(__m128d a) { return _mm_min_pd(_mm_set1_pd(0.0), a); }
N __m128d constant_second(__m128d a) { return _mm_max_pd(a, _mm_set1_pd(-0.0)); }
N __m128d negated(__m128d a, __m128d b) { return _mm_min_pd(-a, -b); }
N __m128d clamped(__m128d a) { return _mm_min_sd(_mm_max_sd(a, _mm_set_sd(-1)), _mm_set_sd(1)); }

static void show(__m128d v) {
  const __m128i x = _mm_castpd_si128(v);
  printf("%016llx %016llx\n", ((long long *)&x)[0], ((long long *)&x)[1]);
}

int main(void) {
  const double values[] = {0.0, -0.0, 1.5, -2.5, __builtin_inf(), __builtin_nan("1"), __builtin_nan("2")};
  const int count = sizeof(values) / sizeof(*values);
  for (int i = 0; i < count; ++i)
    for (int j = 0; j < count; ++j) {
      const __m128d a = _mm_set_pd(values[j], values[i]), b = _mm_set_pd(values[i], values[j]);
      const __m128 c = _mm_setr_ps(values[i], values[j], 1, 2), d = _mm_setr_ps(values[j], values[i], 2, 1);
      show(min_pd(a, b)), show(max_pd(a, b)), show(min_sd(a, b)), show(max_sd(a, b));
      show((__m128d)min_ps(c, d)), show((__m128d)max_ps(c, d)), show((__m128d)min_ss(c, d));
      show((__m128d)max_ss(c, d)), show(negated(a, b));
      show(constant_first(a)), show(constant_second(a)), show(clamped(a));
    }
}
