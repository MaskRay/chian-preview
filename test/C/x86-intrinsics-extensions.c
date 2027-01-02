// The intrinsic functions of the extensions beyond SSE2, against clang, with -m options and with only the attribute
// target.
// RUN: clang -w %s -o %t.ref && %t.ref > %t.expected
// RUN: lamvil -w -fno-clang -verify %s -o %t.O0 && %t.O0 | diff %t.expected -
// RUN: lamvil -w -fno-clang -verify -O2 %s -o %t.O2 && %t.O2 | diff %t.expected -
// RUN: lamvil -w -fno-clang -verify -O2 -msse4.1 -mcrc32 -mpclmul -maes -msha %s -o %t.m && %t.m | diff %t.expected -
#include <nmmintrin.h>
#include <immintrin.h>
#include <pmmintrin.h>
#include <smmintrin.h>
#include <stdio.h>
#include <tmmintrin.h>
#include <wmmintrin.h>

#define SSSE3 __attribute__((target("ssse3")))

static void show(const char *name, const void *p, int n) {
  printf("%s ", name);
  for (int i = 0; i != n; ++i)
    printf("%02x", ((const unsigned char *)p)[i]);
  printf("\n");
}
#define SHOW(e) do { __typeof__(e) r_ = (e); show(#e, &r_, sizeof r_); } while (0)

static SSSE3 void integers(__m128i a, __m128i b) {
  SHOW(_mm_shuffle_epi8(a, b)); SHOW(_mm_maddubs_epi16(a, b)); SHOW(_mm_mulhrs_epi16(a, b));
  SHOW(_mm_sign_epi8(a, b)); SHOW(_mm_sign_epi16(a, b)); SHOW(_mm_sign_epi32(a, b));
  SHOW(_mm_hadd_epi16(a, b)); SHOW(_mm_hadd_epi32(a, b)); SHOW(_mm_hadds_epi16(a, b));
  SHOW(_mm_hsub_epi16(a, b)); SHOW(_mm_hsub_epi32(a, b)); SHOW(_mm_hsubs_epi16(a, b));
  SHOW(_mm_abs_epi8(a)); SHOW(_mm_abs_epi16(a)); SHOW(_mm_abs_epi32(a));
  SHOW(_mm_alignr_epi8(a, b, 0)); SHOW(_mm_alignr_epi8(a, b, 5)); SHOW(_mm_alignr_epi8(a, b, 15));
  SHOW(_mm_alignr_epi8(a, b, 16)); SHOW(_mm_alignr_epi8(a, b, 17)); SHOW(_mm_alignr_epi8(a, b, 31));
  SHOW(_mm_alignr_epi8(a, b, 32)); SHOW(_mm_alignr_epi8(a, b, 255));
  const __m64 x = _mm_movepi64_pi64(a), y = _mm_movepi64_pi64(b);
  SHOW(_mm_shuffle_pi8(x, y)); SHOW(_mm_maddubs_pi16(x, y)); SHOW(_mm_mulhrs_pi16(x, y)); SHOW(_mm_sign_pi8(x, y));
  SHOW(_mm_hadd_pi16(x, y)); SHOW(_mm_hadds_pi16(x, y)); SHOW(_mm_hsub_pi32(x, y)); SHOW(_mm_abs_pi16(x));
  SHOW(_mm_alignr_pi8(x, y, 3)); SHOW(_mm_alignr_pi8(x, y, 11)); SHOW(_mm_alignr_pi8(x, y, 16));
}

static SSSE3 void floats(__m128 a, __m128 b, __m128d c, __m128d d, const char *bytes) {
  SHOW(_mm_addsub_ps(a, b)); SHOW(_mm_hadd_ps(a, b)); SHOW(_mm_hsub_ps(a, b));
  SHOW(_mm_addsub_pd(c, d)); SHOW(_mm_hadd_pd(c, d)); SHOW(_mm_hsub_pd(c, d));
  SHOW(_mm_movehdup_ps(a)); SHOW(_mm_moveldup_ps(a)); SHOW(_mm_movedup_pd(c));
  SHOW(_mm_lddqu_si128((const __m128i *)(bytes + 1)));
}

// The second operand is in memory, where an instruction may read it.
static SSSE3 __attribute__((noinline)) void folded(const __m128i *a, const __m128i *b, const __m128 *f,
                                                   const __m128d *d) {
  SHOW(_mm_shuffle_epi8(*a, *b)); SHOW(_mm_maddubs_epi16(*a, *b)); SHOW(_mm_mulhrs_epi16(*a, *b));
  SHOW(_mm_sign_epi8(*a, *b)); SHOW(_mm_sign_epi16(*a, *b)); SHOW(_mm_sign_epi32(*a, *b));
  SHOW(_mm_hadd_epi16(*a, *b)); SHOW(_mm_hadd_epi32(*a, *b)); SHOW(_mm_hadds_epi16(*a, *b));
  SHOW(_mm_hsub_epi16(*a, *b)); SHOW(_mm_hsub_epi32(*a, *b)); SHOW(_mm_hsubs_epi16(*a, *b));
  SHOW(_mm_addsub_ps(f[0], f[1])); SHOW(_mm_hadd_ps(f[0], f[1])); SHOW(_mm_hsub_ps(f[0], f[1]));
  SHOW(_mm_addsub_pd(d[0], d[1])); SHOW(_mm_hadd_pd(d[0], d[1])); SHOW(_mm_hsub_pd(d[0], d[1]));
}

// Of each size, with operands in registers and in memory.
static __attribute__((target("crc32"), noinline)) void checksums(const unsigned long long *p, int n) {
  unsigned a = ~0u, b = 0, c = 1;
  unsigned long long d = 0xffffffff00000000ull;
  for (int i = 0; i != n; ++i) {
    a = _mm_crc32_u8(a, p[i]);
    b = _mm_crc32_u16(b, p[i] >> 8);
    c = _mm_crc32_u32(c, ((const unsigned *)p)[i]);
    d = _mm_crc32_u64(d, p[i]);
  }
  SHOW(a); SHOW(b); SHOW(c); SHOW(d);
  SHOW(_mm_crc32_u8(a, ((const unsigned char *)p)[1])); SHOW(_mm_crc32_u16(b, ((const unsigned short *)p)[1]));
}

// Each half of each operand, with the second one in a register and in memory.
static __attribute__((target("pclmul"), noinline)) void products(__m128i a, const __m128i *b) {
  SHOW(_mm_clmulepi64_si128(a, *b, 0x00)); SHOW(_mm_clmulepi64_si128(a, *b, 0x01));
  SHOW(_mm_clmulepi64_si128(a, *b, 0x10)); SHOW(_mm_clmulepi64_si128(*b, a, 0x11));
  SHOW(_mm_clmulepi64_si128(a, a, 0xff)); SHOW(_mm_clmulepi64_si128(a, *b, -1));
}

#define SSE41 __attribute__((target("sse4.1")))

static SSE41 void selections(__m128i a, __m128i b, __m128i m) {
  const __m128 x = _mm_castsi128_ps(a), y = _mm_castsi128_ps(b);
  const __m128d u = _mm_castsi128_pd(a), v = _mm_castsi128_pd(b);
  SHOW(_mm_blend_epi16(a, b, 0x00)); SHOW(_mm_blend_epi16(a, b, 0x5a)); SHOW(_mm_blend_epi16(a, b, 0xff));
  SHOW(_mm_blend_ps(x, y, 0x0)); SHOW(_mm_blend_ps(x, y, 0x6)); SHOW(_mm_blend_ps(x, y, 0xf));
  SHOW(_mm_blend_pd(u, v, 1)); SHOW(_mm_blend_pd(u, v, 2));
  SHOW(_mm_blendv_epi8(a, b, m)); SHOW(_mm_blendv_ps(x, y, _mm_castsi128_ps(m)));
  SHOW(_mm_blendv_pd(u, v, _mm_castsi128_pd(m)));
  SHOW(_mm_packus_epi32(a, b)); SHOW(_mm_mul_epi32(a, b)); SHOW(_mm_mullo_epi32(a, b));
  SHOW(_mm_minpos_epu16(a)); SHOW(_mm_mpsadbw_epu8(a, b, 0)); SHOW(_mm_mpsadbw_epu8(a, b, 5));
  SHOW(_mm_testz_si128(a, b)); SHOW(_mm_testc_si128(a, b)); SHOW(_mm_testnzc_si128(a, b));
  SHOW(_mm_testz_si128(a, _mm_xor_si128(a, a))); SHOW(_mm_testc_si128(a, a)); SHOW(_mm_testnzc_si128(a, m));
  SHOW(_mm_test_all_ones(a)); SHOW(_mm_max_epi8(a, b)); SHOW(_mm_min_epu32(a, b)); SHOW(_mm_cmpeq_epi64(a, b));
  SHOW(_mm_cvtepi8_epi32(a)); SHOW(_mm_cvtepu16_epi64(b)); SHOW(_mm_extract_epi8(a, 13));
  SHOW(_mm_insert_epi32(a, 7, 2));
}

static SSE41 __attribute__((noinline)) void folded41(const __m128i *a, const __m128i *b) {
  SHOW(_mm_packus_epi32(*a, *b)); SHOW(_mm_blendv_epi8(*a, *b, *a));
}

static SSE41 void rounding(__m128 a, __m128 b, __m128d c, __m128d d) {
  SHOW(_mm_round_ps(a, 0)); SHOW(_mm_round_ps(a, 1)); SHOW(_mm_round_ps(a, 2)); SHOW(_mm_round_ps(a, 3));
  SHOW(_mm_round_ps(a, 12)); SHOW(_mm_floor_pd(c)); SHOW(_mm_ceil_pd(c)); SHOW(_mm_round_pd(c, 8));
  SHOW(_mm_round_ss(a, b, 1)); SHOW(_mm_round_sd(c, d, 2)); SHOW(_mm_floor_ss(a, b));
  SHOW(_mm_dp_ps(a, b, 0xf1)); SHOW(_mm_dp_ps(a, b, 0x7f)); SHOW(_mm_dp_pd(c, d, 0x31));
  SHOW(_mm_insert_ps(a, b, 0x00)); SHOW(_mm_insert_ps(a, b, 0x9a)); SHOW(_mm_extract_ps(a, 2));
}

static __attribute__((target("aes"), noinline)) void rounds(__m128i a, const __m128i *key) {
  SHOW(_mm_aesenc_si128(a, *key)); SHOW(_mm_aesenclast_si128(a, *key)); SHOW(_mm_aesdec_si128(a, *key));
  SHOW(_mm_aesdeclast_si128(a, *key)); SHOW(_mm_aesenc_si128(*key, a)); SHOW(_mm_aesimc_si128(a));
  SHOW(_mm_aeskeygenassist_si128(a, 0)); SHOW(_mm_aeskeygenassist_si128(*key, 0x1b));
  SHOW(_mm_aeskeygenassist_si128(a, 0xff));
}

static __attribute__((target("sha"), noinline)) void hashes(__m128i a, __m128i b, __m128i k, const __m128i *m) {
  SHOW(_mm_sha1rnds4_epu32(a, b, 0)); SHOW(_mm_sha1rnds4_epu32(a, *m, 3)); SHOW(_mm_sha1nexte_epu32(a, b));
  SHOW(_mm_sha1msg1_epu32(a, b)); SHOW(_mm_sha1msg2_epu32(a, *m)); SHOW(_mm_sha256rnds2_epu32(a, b, k));
  SHOW(_mm_sha256rnds2_epu32(b, *m, a)); SHOW(_mm_sha256msg1_epu32(a, b)); SHOW(_mm_sha256msg2_epu32(a, *m));
}

// Values at the limits of saturation, then random ones.
static unsigned long long next(void) {
  static const unsigned long long limits[] = {0x8000800080008000ull, 0x7fff7fff7fff7fffull, 0xffffffffffffffffull,
                                              0x0000000000000000ull, 0x80007fff00ff8001ull, 0x8000000080000000ull};
  static unsigned long long state = 1;
  static unsigned n;
  state = state * 6364136223846793005ull + 1442695040888963407ull;
  return n < 12 ? limits[n++ % 6] : (++n, state ^ state >> 29);
}

int main(void) {
  static const char bytes[24] = "abcdefghijklmnopqrstuvw";
  static __m128i a, b;
  static __m128 f[2] = {{1.5f, -2, 3, 4}, {5, 6, -0.0f, 8}};
  static __m128d d[2] = {{1.5, -2}, {3, 1e300}};
  for (int i = 0; i != 10; ++i) {
    a = _mm_set_epi64x(next(), next());
    b = _mm_set_epi64x(next(), next());
    integers(a, b);
    folded(&a, &b, f, d);
    products(a, &b);
    rounds(a, &b);
    if (__builtin_cpu_supports("sha"))
      hashes(a, b, _mm_set_epi64x(next(), next()), &b);
    selections(a, b, _mm_set_epi64x(next(), next()));
    selections(a, a, b);
    folded41(&a, &b);
  }
  floats(f[0], f[1], d[0], d[1], bytes);
  static __m128 r[2] = {{-2.5f, -0.5f, 0.5f, 2.5f}, {1e30f, -1.25f, 3, -0.0f}};
  static __m128d q[2] = {{-2.5, 1.5}, {3.25, -1e300}};
  rounding(r[0], r[1], q[0], q[1]);
  rounding(r[1], r[0], q[1], q[0]);
  static unsigned long long words[16];
  for (int i = 0; i != 16; ++i)
    words[i] = next();
  checksums(words, 16);
}
