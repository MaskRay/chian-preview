// RUN: %S/Inputs/verify.py %s
// The arguments of x86 builtins that are immediates of instructions.
#include <emmintrin.h>
#include <smmintrin.h>
#include <wmmintrin.h>
__m128i shuffled(__m128i a, int x) {
  return _mm_shuffle_epi32(a, x); // expected-error {{argument to '__builtin_ia32_pshufd' must be a constant integer}}
}
__m128i too_large(__m128i a) {
  return _mm_shuffle_epi32(a, 256); // expected-error {{argument value 256 is outside the valid range [0, 255]}}
}
__v4si set(__v4si a) {
  return __builtin_ia32_vec_set_v4si(a, 1, 4); // expected-error {{argument value 4 is outside the valid range [0, 3]}}
}
__m128d shuffled_pd(__m128d a) {
  return __builtin_ia32_shufpd((__v2df)a, (__v2df)a, -1); // expected-error {{argument value -1 is outside the valid range [0, 3]}}
}
__m128d blended(__m128d a) {
  return _mm_blend_pd(a, a, 4); // expected-error {{argument value 4 is outside the valid range [0, 3]}}
}
// Any constant is taken for pclmulqdq.
__m128i product(__m128i a, int x) {
  return _mm_clmulepi64_si128(a, a, x); // expected-error {{argument to '__builtin_ia32_pclmulqdq128' must be a constant integer}}
}
__m128i large_product(__m128i a) { return _mm_clmulepi64_si128(a, a, 256); }
__m128i folded(__m128i a) { return _mm_shuffle_epi32(a, _MM_SHUFFLE(3, 3, 3, 3)); }
template <int N> __m128i by_argument(__m128i a) { return _mm_shuffle_epi32(a, N); }
__m128i instantiated(__m128i a) { return by_argument<27>(a); }
