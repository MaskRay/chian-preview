// RUN: lamvil++ -fno-clang --target=arm64-apple-macosx15 -c %s -o /dev/null
typedef __attribute__((neon_vector_type(8))) signed char int8x8_t;
typedef __attribute__((neon_vector_type(16))) signed char int8x16_t;
typedef __attribute__((neon_vector_type(8))) unsigned short uint16x8_t;
typedef __attribute__((neon_vector_type(4))) unsigned uint32x4_t;
constexpr bool is(uint32x4_t v, unsigned a, unsigned b, unsigned c, unsigned d) {
  return v[0] == a && v[1] == b && v[2] == c && v[3] == d;
}
constexpr uint32x4_t a = {0x80000001, 0xffff, 3, 4}, b = {0xf0000000, 6, 7, 8};
constexpr uint16x8_t h = {0x1234, 0x8001, 0xffff, 0, 1, 2, 3, 4};
constexpr int8x8_t low = {-1, 2, 3, 4, 5, 6, 7, 127};
constexpr int8x16_t i = __builtin_bit_cast(int8x16_t, a), j = __builtin_bit_cast(int8x16_t, b),
                    k = __builtin_bit_cast(int8x16_t, h);

// The last argument: 0 to 3 are signed elements of 8 to 64 bits, 16 more are unsigned, 32 more for 128 bits. A shift by
// the width gives zeros, or copies of the sign.
static_assert(is(__builtin_neon_vshrq_n_v(i, 4, 50), 0x8000000, 0xfff, 0, 0));
static_assert(is(__builtin_neon_vshrq_n_v(i, 4, 34), 0xf8000000, 0xfff, 0, 0));
static_assert(is(__builtin_neon_vshrq_n_v(i, 32, 50), 0, 0, 0, 0));
static_assert(is(__builtin_neon_vshrq_n_v(i, 32, 34), -1u, 0, 0, 0));
static_assert(is(__builtin_neon_vshlq_n_v(i, 31, 50), 0x80000000, 0x80000000, 0x80000000, 0));
static_assert(is(__builtin_neon_vsraq_n_v(j, i, 32, 34), 0xefffffff, 6, 7, 8));
static_assert(is(__builtin_neon_vsriq_n_v(i, j, 4, 50), 0x8f000000, 0, 0, 0));
static_assert(is(__builtin_neon_vsriq_n_v(i, j, 32, 50), 0x80000001, 0xffff, 3, 4));
static_assert(is(__builtin_neon_vsliq_n_v(i, j, 4, 50), 1, 0x6f, 0x73, 0x84));
static_assert(is(__builtin_neon_vtstq_v(i, j, 50), -1u, -1u, -1u, 0));
static_assert(is(__builtin_neon_vextq_v(i, j, 3, 50), 4, 0xf0000000, 6, 7));
// These name the elements of the result.
static_assert(is(__builtin_neon_vmull_v(low, low, 33), 0x00040001, 0x00100009, 0x00240019, 0x3f010031));
static_assert(is(__builtin_neon_vmull_v(low, low, 49), 0x0004fe01, 0x00100009, 0x00240019, 0x3f010031));
static_assert(is(__builtin_neon_vmovl_v(low, 33), 0x0002ffff, 0x00040003, 0x00060005, 0x007f0007));
static_assert(is(__builtin_neon_vshll_n_v(low, 7, 49), 0x01007f80, 0x02000180, 0x03000280, 0x3f800380));
static_assert(is(__builtin_neon_vshll_n_v(low, 8, 49), 0x0200ff00, 0x04000300, 0x06000500, 0x7f000700));
static_assert(__builtin_bit_cast(long, __builtin_neon_vshrn_n_v(k, 4, 16)) == 0xff0023);
static_assert(__builtin_bit_cast(long, __builtin_neon_vshrn_n_v(k, 8, 0)) == 0xff8012);
static_assert(__builtin_bit_cast(unsigned long, __builtin_neon_vmovn_v(k, 16)) == 0x0403020100ff0134);
static_assert(__builtin_neon_vgetq_lane_i16(__builtin_neon_vsetq_lane_i16(9, h, 2), 2) == 9);
// Copies of an element of a vector of 64 or 128 bits.
static_assert(is(__builtin_neon_splatq_laneq_v(i, 2, 50), 3, 3, 3, 3));
static_assert(is(__builtin_neon_splatq_lane_v(low, 1, 50), 0x7f070605, 0x7f070605, 0x7f070605, 0x7f070605));
static_assert(__builtin_bit_cast(long, __builtin_neon_splat_laneq_v(k, 1, 17)) == long(0x8001800180018001));
static_assert(__builtin_neon_vduph_laneq_i16(h, 1) == 0x8001);
// The high halves of sums, differences and shifted elements, rounded or not.
static_assert(__builtin_bit_cast(long, __builtin_neon_vaddhn_v(i, j, 17)) == 0x17000);
static_assert(__builtin_bit_cast(long, __builtin_neon_vraddhn_v(i, j, 17)) == 0x17000);
static_assert(__builtin_bit_cast(long, __builtin_neon_vsubhn_v(j, i, 17)) == 0xffff6fff);
static_assert(__builtin_bit_cast(long, __builtin_neon_vrsubhn_v(j, i, 17)) == 0xffff7000);
static_assert(__builtin_bit_cast(long, __builtin_neon_vrshrn_n_v(k, 4, 16)) == 0x23);
// All bits of the elements that compare so with 0.
static_assert(is(__builtin_neon_vceqzq_v(k, 49), 0, 0xffff0000, 0, 0));
static_assert(is(__builtin_neon_vcltzq_v(i, 34), -1u, 0, 0, 0));
static_assert(is(__builtin_neon_vcgezq_v(i, 34), 0, -1u, -1u, -1u));
// Scalars.
static_assert(__builtin_neon_vaddd_s64(0x7fffffffffffffff, 1) == -0x7fffffffffffffff - 1);
static_assert(__builtin_neon_vcgtd_u64(-1, 1) == -1ul && __builtin_neon_vcgtd_s64(-1, 1) == 0);
static_assert(__builtin_neon_vcltzd_f64(-0.5) == -1ul && __builtin_neon_vceqs_f32(1, __builtin_nanf("")) == 0);
static_assert(__builtin_neon_vtstd_s64(6, 8) == 0 && __builtin_neon_vtstd_s64(6, 4) == -1ul);
static_assert(__builtin_neon_vsrad_n_s64(1, -16, 2) == -3 && __builtin_neon_vslid_n_u64(5, 1, 2) == 5);
// Exclusive or, which is also the sum of polynomials, and a ^ (b & ~c).
static_assert(__builtin_neon_vaddq_p128(~(unsigned __int128)0, 5) == ~(unsigned __int128)5);
static_assert(__builtin_bit_cast(long, __builtin_neon_vadd_v(low, low, 4)) == 0);
static_assert(is(__builtin_neon_veor3q_u32(i, j, i, 50), 0xf0000000, 6, 7, 8));
static_assert(is(__builtin_neon_vbcaxq_u32(i, j, j, 50), 0x80000001, 0xffff, 3, 4));
static_assert(__builtin_neon_vnegd_s64(-__LONG_MAX__ - 1) == -__LONG_MAX__ - 1);

// Both vectors of the result behind a pointer.
struct Pair { uint32x4_t val[2]; };
constexpr bool are(const Pair &p, unsigned a, unsigned b, unsigned c, unsigned d, unsigned e, unsigned f, unsigned g,
                   unsigned h) {
  return is(p.val[0], a, b, c, d) && is(p.val[1], e, f, g, h);
}
constexpr uint32x4_t c = {0, 1, 2, 3}, d = {4, 5, 6, 7};
constexpr Pair both(int how) {
  const int8x16_t x = __builtin_bit_cast(int8x16_t, c), y = __builtin_bit_cast(int8x16_t, d);
  Pair r = {};
  if (how == 0)
    __builtin_neon_vzipq_v(&r, x, y, 50);
  else if (how == 1)
    __builtin_neon_vuzpq_v(&r, x, y, 50);
  else
    __builtin_neon_vtrnq_v(&r, x, y, 50);
  return r;
}
static_assert(are(both(0), 0, 4, 1, 5, 2, 6, 3, 7));
static_assert(are(both(1), 0, 2, 4, 6, 1, 3, 5, 7));
static_assert(are(both(2), 0, 4, 2, 6, 1, 5, 3, 7));

static_assert(__has_builtin(__builtin_neon_vld1_v) && !__has_builtin(__builtin_neon_vld1));
