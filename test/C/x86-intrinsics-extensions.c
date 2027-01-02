// The intrinsic functions of the extensions beyond SSE2, against clang, with -m options and with only the attribute
// target.
// RUN: clang -w %s -o %t.ref && %t.ref > %t.expected
// RUN: lamvil -w -fno-clang -verify %s -o %t.O0 && %t.O0 | diff %t.expected -
// RUN: lamvil -w -fno-clang -verify -O2 %s -o %t.O2 && %t.O2 | diff %t.expected -
// RUN: lamvil -w -fno-clang -verify -O2 -mssse3 -mcrc32 -mpclmul %s -o %t.m && %t.m | diff %t.expected -
#include <nmmintrin.h>
#include <pmmintrin.h>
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
  }
  floats(f[0], f[1], d[0], d[1], bytes);
  static unsigned long long words[16];
  for (int i = 0; i != 16; ++i)
    words[i] = next();
  checksums(words, 16);
}
