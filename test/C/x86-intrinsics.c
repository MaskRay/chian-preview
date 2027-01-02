// The intrinsic functions of SSE and SSE2 that are not plain operations on vectors, against clang.
// RUN: clang -w %s -o %t.ref && %t.ref > %t.expected
// RUN: lamvil -w -fno-clang -verify %s -o %t.O0 && %t.O0 | diff %t.expected -
// RUN: lamvil -w -fno-clang -verify -O2 %s -o %t.O2 && %t.O2 | diff %t.expected -
#include <emmintrin.h>
#include <stdio.h>

static void show(const char *name, const void *p, int n) {
  printf("%s ", name);
  for (int i = 0; i != n; ++i)
    printf("%02x", ((const unsigned char *)p)[i]);
  printf("\n");
}
#define SHOW(e) do { __typeof__(e) r_ = (e); show(#e, &r_, sizeof r_); } while (0)

static void floats(__m128 a, __m128 b) {
  SHOW(_mm_cmpeq_ss(a, b)); SHOW(_mm_cmplt_ss(a, b)); SHOW(_mm_cmple_ss(a, b)); SHOW(_mm_cmpgt_ss(a, b));
  SHOW(_mm_cmpge_ss(a, b)); SHOW(_mm_cmpneq_ss(a, b)); SHOW(_mm_cmpnlt_ss(a, b)); SHOW(_mm_cmpnle_ss(a, b));
  SHOW(_mm_cmpngt_ss(a, b)); SHOW(_mm_cmpnge_ss(a, b)); SHOW(_mm_cmpord_ss(a, b)); SHOW(_mm_cmpunord_ss(a, b));
  SHOW(_mm_comieq_ss(a, b)); SHOW(_mm_comilt_ss(a, b)); SHOW(_mm_comile_ss(a, b)); SHOW(_mm_comigt_ss(a, b));
  SHOW(_mm_comige_ss(a, b)); SHOW(_mm_comineq_ss(a, b));
  SHOW(_mm_ucomieq_ss(a, b)); SHOW(_mm_ucomilt_ss(a, b)); SHOW(_mm_ucomile_ss(a, b)); SHOW(_mm_ucomigt_ss(a, b));
  SHOW(_mm_ucomige_ss(a, b)); SHOW(_mm_ucomineq_ss(a, b));
}

static void doubles(__m128d a, __m128d b) {
  SHOW(_mm_cmpeq_sd(a, b)); SHOW(_mm_cmplt_sd(a, b)); SHOW(_mm_cmple_sd(a, b)); SHOW(_mm_cmpgt_sd(a, b));
  SHOW(_mm_cmpge_sd(a, b)); SHOW(_mm_cmpneq_sd(a, b)); SHOW(_mm_cmpnlt_sd(a, b)); SHOW(_mm_cmpnle_sd(a, b));
  SHOW(_mm_cmpngt_sd(a, b)); SHOW(_mm_cmpnge_sd(a, b)); SHOW(_mm_cmpord_sd(a, b)); SHOW(_mm_cmpunord_sd(a, b));
  SHOW(_mm_comieq_sd(a, b)); SHOW(_mm_comilt_sd(a, b)); SHOW(_mm_comile_sd(a, b)); SHOW(_mm_comigt_sd(a, b));
  SHOW(_mm_comige_sd(a, b)); SHOW(_mm_comineq_sd(a, b));
  SHOW(_mm_ucomieq_sd(a, b)); SHOW(_mm_ucomilt_sd(a, b)); SHOW(_mm_ucomile_sd(a, b)); SHOW(_mm_ucomigt_sd(a, b));
  SHOW(_mm_ucomige_sd(a, b)); SHOW(_mm_ucomineq_sd(a, b));
}

static void integers(__m128i a, __m128i b, unsigned long long count) {
  const __m128i n = _mm_set_epi64x(-1, count);
  SHOW(_mm_sll_epi16(a, n)); SHOW(_mm_sll_epi32(a, n)); SHOW(_mm_sll_epi64(a, n));
  SHOW(_mm_srl_epi16(a, n)); SHOW(_mm_srl_epi32(a, n)); SHOW(_mm_srl_epi64(a, n));
  SHOW(_mm_sra_epi16(a, n)); SHOW(_mm_sra_epi32(a, n));
  SHOW(_mm_avg_epu8(a, b)); SHOW(_mm_avg_epu16(a, b));
  SHOW(_mm_avg_pu8((__m64)count, (__m64)0xff01ff0080feff00ull)); SHOW(_mm_avg_pu16((__m64)count, (__m64)0xffff0001fffe8000ull));
  unsigned char to[24];
  for (int i = 0; i != 24; ++i)
    to[i] = i;
  _mm_maskmoveu_si128(a, b, (char *)to + 3);
  show("maskmoveu", to, sizeof to);
  _mm_maskmove_si64((__m64)count, (__m64)0x80007f81ff000080ull, (char *)to + 1);
  show("maskmove", to, sizeof to);
}

// The second operand is in memory, where an instruction may read it if it has such a form.
static __attribute__((noinline)) void folded(const __m128i *a, const __m128i *b, const __m128 *f, const __m128d *d) {
  SHOW(_mm_sll_epi16(*a, *b)); SHOW(_mm_sll_epi32(*a, *b)); SHOW(_mm_sll_epi64(*a, *b));
  SHOW(_mm_srl_epi16(*a, *b)); SHOW(_mm_srl_epi32(*a, *b)); SHOW(_mm_srl_epi64(*a, *b));
  SHOW(_mm_sra_epi16(*a, *b)); SHOW(_mm_sra_epi32(*a, *b)); SHOW(_mm_avg_epu8(*a, *b)); SHOW(_mm_avg_epu16(*a, *b));
  SHOW(_mm_madd_epi16(*a, *b)); SHOW(_mm_sad_epu8(*a, *b)); SHOW(_mm_packs_epi16(*a, *b));
  SHOW(_mm_packs_epi32(*a, *b)); SHOW(_mm_packus_epi16(*a, *b));
  SHOW(_mm_cmpeq_ss(f[0], f[1])); SHOW(_mm_cmplt_sd(d[0], d[1]));
}

int main(void) {
  const float inf = __builtin_inff(), nan = __builtin_nanf("");
  const float f[] = {0.0f, -0.0f, 1.0f, -2.5f, inf, -inf, nan};
  for (int i = 0; i != 7; ++i)
    for (int j = 0; j != 7; ++j) {
      volatile float x = f[i], y = f[j];
      floats(_mm_set_ps(4, 3, 2, x), _mm_set_ps(8, 7, 6, y));
      volatile double u = f[i], v = f[j];
      doubles(_mm_set_pd(3, u), _mm_set_pd(5, v));
    }
  static const __m128 f2[] = {{1, 2, 3, 4}, {1, 6, 7, 8}};
  static const __m128d d2[] = {{1, 2}, {3, 4}};
  static const __m128i values = {0x8000ff017fff0180ll, 0x76543210fedcba98ll}, three = {3, 0}, forty = {40, 0};
  folded(&values, &three, f2, d2);
  folded(&values, &forty, f2, d2);
  const unsigned long long counts[] = {0, 1, 7, 15, 16, 31, 32, 63, 64, 65, 1ull << 32, ~0ull};
  for (int i = 0; i != 12; ++i) {
    volatile unsigned long long count = counts[i];
    integers(_mm_set_epi64x(0x8000ff017fff0180ll, 0xfedcba9876543210ull), _mm_set_epi64x(0xff80017f80ff0001ull, 0x8100007f01ff80ffull), count);
  }
}
