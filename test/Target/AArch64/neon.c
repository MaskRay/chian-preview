// Shuffles and elements of vectors of the program on arm64. Casts of vectors leave no slot on the stack.
// REQUIRES: aarch64-objdump
// RUN: lamvil -fno-clang -verify -stats -O2 --target=arm64-apple-macosx15 -c %s -o %t.o 2>&1 | FileCheck %s --check-prefix=STATS
// RUN: %aarch64-objdump --macho -d --no-show-raw-insn %t.o | FileCheck %s --implicit-check-not=sp
// RUN: %aarch64-objdump -s --section=__literal16 %t.o | FileCheck %s --check-prefix=TABLES
// STATS-NOT: select:
// STATS-NOT: encode:
typedef unsigned char u8x16 __attribute__((vector_size(16)));
typedef unsigned short u16x8 __attribute__((vector_size(16)));
typedef unsigned u32x4 __attribute__((vector_size(16)));
typedef unsigned long u64x2 __attribute__((vector_size(16)));
typedef short i16x4 __attribute__((vector_size(8)));
typedef unsigned u32x2 __attribute__((vector_size(8)));
typedef float f32x2 __attribute__((vector_size(8)));
// CHECK-LABEL: _rotate7:
// CHECK-NEXT:  ushr.4s v1, v0, #0x7
// CHECK-NEXT:  sli.4s v1, v0, #0x19
u32x4 rotate7(u32x4 x) { return x >> 7 | x << 25; }
// CHECK-LABEL: _insert_shifted:
// CHECK-NEXT:  sli.8h v0, v1, #0x4
// CHECK-NEXT:  ret
u16x8 insert_shifted(u16x8 a, u16x8 b) { return (a & 15) | b << 4; }
// CHECK-LABEL: _rotate8:
// CHECK:       tbl.16b
// CHECK-NEXT:  ret
u32x4 rotate8(u32x4 x) { return (u32x4)__builtin_shufflevector((u8x16)x, (u8x16)x, 1, 2, 3, 0, 5, 6, 7, 4, 9, 10, 11, 8, 13, 14, 15, 12); }
// CHECK-LABEL: _rotate16:
// CHECK-NEXT:  rev32.8h v0, v0
// CHECK-NEXT:  ret
u32x4 rotate16(u32x4 x) { return (u32x4)__builtin_shufflevector((u16x8)x, (u16x8)x, 1, 0, 3, 2, 5, 4, 7, 6); }
// CHECK-LABEL: _zip:
// CHECK-NEXT:  zip2.8h v0, v0, v1
// CHECK-NEXT:  ret
u16x8 zip(u16x8 a, u16x8 b) { return __builtin_shufflevector(a, b, 4, 12, 5, 13, 6, 14, 7, 15); }
// CHECK-LABEL: _join:
// CHECK-NEXT:  zip1.2d v0, v0, v1
// CHECK-NEXT:  ret
u16x8 join(u16x8 a, u16x8 b) { return __builtin_shufflevector(a, b, 0, 1, 2, 3, 8, 9, 10, 11); }
// CHECK-LABEL: _replace:
// CHECK-NEXT:  mov.h v0[6], v1[2]
// CHECK-NEXT:  ret
u16x8 replace(u16x8 a, u16x8 b) { return __builtin_shufflevector(a, b, 0, 1, 2, 3, 4, 5, 10, 7); }
// CHECK-LABEL: _from_elements:
// CHECK-NEXT:  mov.d v0[1], v1[1]
// CHECK-NEXT:  ret
u32x4 from_elements(u32x4 a, u32x4 b) { return (u32x4){a[0], a[1], b[2], b[3]}; }
// CHECK-LABEL: _insert:
// CHECK-NEXT:  mov.s v0[3], w0
// CHECK-NEXT:  ret
u32x4 insert(u32x4 v, unsigned x) { v[3] = x; return v; }
// CHECK-LABEL: _product:
// CHECK-NEXT:  umlal.2d v0, v1, v2
// CHECK-NEXT:  ret
u64x2 product(u64x2 c, u32x2 a, u32x2 b) { return c + __builtin_convertvector(a, u64x2) * __builtin_convertvector(b, u64x2); }
// CHECK-LABEL: _high_product:
// CHECK-NEXT:  umlal2.2d v0, v1, v2
// CHECK-NEXT:  ret
u64x2 high_product(u64x2 c, u32x4 a, u32x4 b) { return c + (u64x2){a[2], a[3]} * (u64x2){b[2], b[3]}; }
// CHECK-LABEL: _element16:
// CHECK-NEXT:  umov.h w0, v0[3]
// CHECK-NEXT:  sxth w0, w0
// CHECK-NEXT:  ret
short element16(i16x4 v) { return v[3]; }
// Vectors of 64 bits use the instructions for 128 bits, whose other half does not matter.
// CHECK-LABEL: _add_float:
// CHECK-NEXT:  fadd.4s v0, v0, v1
// CHECK-NEXT:  ret
f32x2 add_float(f32x2 a, f32x2 b) { return a + b; }
// CHECK-LABEL: _shift_right:
// CHECK-NEXT:  ushr.4s v0, v0, #{{(0x)?}}3
// CHECK-NEXT:  ret
u32x2 shift_right(u32x2 a) { return a >> 3; }
// CHECK-LABEL: _copies:
// CHECK-NEXT:  dup.8h v0, w0
// CHECK-NEXT:  ret
i16x4 copies(short x) { return (i16x4){x, x, x, x}; }
// CHECK-LABEL: _mask:
// CHECK-NEXT:  movi.16b v1, #{{(0x)?[0-9a-f]+}}
// CHECK-NEXT:  and.16b v0, v0, v1
// CHECK-NEXT:  ret
i16x4 mask(i16x4 a) { return a & 0x0f0f; }
// Two of them are one of 128 bits.
// CHECK-LABEL: _rotate:
// CHECK-NEXT:  zip1.2d v0, v0, v1
// CHECK-NEXT:  ext.16b v0, v0, v0, #{{(0x)?}}2
// CHECK-NEXT:  ret
i16x4 rotate(i16x4 a, i16x4 b) { return __builtin_shufflevector(a, b, 1, 2, 3, 4); }
// CHECK-LABEL: _join_halves:
// CHECK-NEXT:  zip1.2d v0, v0, v1
// CHECK-NEXT:  ret
u32x4 join_halves(u32x2 a, u32x2 b) { return __builtin_shufflevector(a, b, 0, 1, 2, 3); }
// CHECK-LABEL: _high:
// CHECK-NEXT:  dup.2d v0, v0[1]
// CHECK-NEXT:  ret
u32x2 high(u32x4 a) { return __builtin_shufflevector(a, a, 2, 3); }
// CHECK-LABEL: _replace_element:
// CHECK-NEXT:  zip1.4s v0, v0, v1
// CHECK-NEXT:  ret
u32x2 replace_element(u32x2 a, u32x2 b) { return __builtin_shufflevector(a, b, 0, 2); }
// A vector of one element.
// CHECK-LABEL: _only_element:
// CHECK-NEXT:  dup.2d v0, x0
// CHECK-NEXT:  add.2d v0, v0, v0
// CHECK-NEXT:  ret
typedef long i64x1 __attribute__((vector_size(8)));
i64x1 only_element(long x) { i64x1 v = {x}; return v + v; }
// The high half of x[8], ..., x[15], undefined ones, which has elements of another size.
// CHECK-LABEL: _add_high:
// CHECK-NEXT:  uaddl2.8h v0, v0, v1
// CHECK-NEXT:  ret
typedef unsigned char u8x8 __attribute__((vector_size(8)));
static u8x8 high_half(u8x16 a) { u64x2 b = (u64x2)a; return (u8x8)__builtin_shufflevector(b, b, 1); }
u16x8 add_high(u8x16 a, u8x16 b) {
  return __builtin_convertvector(high_half(a), u16x8) + __builtin_convertvector(high_half(b), u16x8);
}
// CHECK-LABEL: _add_wide:
// CHECK-NEXT:  uaddw.8h v0, v0, v1
// CHECK-NEXT:  ret
u16x8 add_wide(u16x8 a, u8x8 b) { return a + __builtin_convertvector(b, u16x8); }
// CHECK-LABEL: _subtract_wide:
// CHECK-NEXT:  usubw.8h v0, v0, v1
// CHECK-NEXT:  ret
u16x8 subtract_wide(u16x8 a, u8x8 b) { return a - __builtin_convertvector(b, u16x8); }
// CHECK-LABEL: _subtract_long:
// CHECK-NEXT:  usubl.2d v0, v0, v1
// CHECK-NEXT:  ret
u64x2 subtract_long(u32x2 a, u32x2 b) { return __builtin_convertvector(a, u64x2) - __builtin_convertvector(b, u64x2); }
// CHECK-LABEL: _subtract_product:
// CHECK-NEXT:  umlsl.2d v0, v1, v2
// CHECK-NEXT:  ret
u64x2 subtract_product(u64x2 c, u32x2 a, u32x2 b) { return c - __builtin_convertvector(a, u64x2) * __builtin_convertvector(b, u64x2); }
// CHECK-LABEL: _has_bits:
// CHECK-NEXT:  cmtst.4s v0, v0, v1
// CHECK-NEXT:  ret
u32x4 has_bits(u32x4 a, u32x4 b) { return (u32x4)((a & b) != 0); }
// CHECK-LABEL: _high_zip:
// CHECK-NEXT:  zip1.8h v0, v0, v1
// CHECK-NEXT:  dup.2d v0, v0[1]
// CHECK-NEXT:  ret
i16x4 high_zip(i16x4 a, i16x4 b) { return __builtin_shufflevector(a, b, 2, 6, 3, 7); }
// With other elements behind those of ZIP2.
// CHECK-LABEL: _zip_and_join:
// CHECK-NEXT:  zip1.2d
// CHECK:       tbl.16b
typedef short i16x8 __attribute__((vector_size(16)));
i16x8 zip_and_join(i16x4 a, i16x4 b) { return __builtin_shufflevector(a, b, 2, 6, 3, 7, 0, 1, 4, 5); }
// CHECK-LABEL: _high_bytes:
// CHECK-NEXT:  shrn.8b v0, v0, #{{8|0x8}}
// CHECK-NEXT:  ret
u8x8 high_bytes(u16x8 a) { return __builtin_convertvector(a >> 8, u8x8); }
// The elements in pairs are <4, 5, 1, 6>, and those not in pairs again. The tables are checked.
// CHECK-LABEL: _blend_pairs:
// CHECK:       tbl.16b
// CHECK:       tbl.16b
// CHECK:       orr.16b
// TABLES:      {{^}}{{.*}} ffffffff 04050607 ffff0a0b 0c0d0e0f
// TABLES-NEXT: {{^}}{{.*}} 00010203 ffffffff 0809ffff ffffffff
u8x16 blend_pairs(u8x16 a, u8x16 b) {
  return __builtin_shufflevector(a, b, 16, 17, 18, 19, 4, 5, 6, 7, 24, 25, 10, 11, 12, 13, 14, 15);
}
// Both halves of copies are the same.
// CHECK-LABEL: _scale_high:
// CHECK-NEXT:  dup.4s v1, w0
// CHECK-NEXT:  umull2.2d v0, v0, v1
// CHECK-NEXT:  ret
u64x2 scale_high(u32x4 a, unsigned b) {
  return __builtin_convertvector(__builtin_shufflevector(a, a, 2, 3), u64x2) * __builtin_convertvector((u32x2){b, b}, u64x2);
}
// This has no copies in the register of b.
// CHECK-LABEL: _scale_partly:
// CHECK-NOT:   umull2
// CHECK:       ret
u64x2 scale_partly(u32x4 a, u32x4 b) {
  return __builtin_convertvector(__builtin_shufflevector(a, a, 2, 3), u64x2) *
         __builtin_convertvector(__builtin_shufflevector(b, b, 0, -1), u64x2);
}
// An element as a factor.
typedef float f32x4 __attribute__((vector_size(16)));
typedef double f64x2 __attribute__((vector_size(16)));
// CHECK-LABEL: _by_number:
// CHECK-NEXT:  fmul.4s v0, v0, v1[0]
// CHECK-NEXT:  ret
f32x4 by_number(f32x4 a, float b) { return a * b; }
// CHECK-LABEL: _by_element:
// CHECK-NEXT:  fmla.4s v0, v1, v2[3]
// CHECK-NEXT:  ret
f32x4 by_element(f32x4 r, f32x4 a, f32x4 b) { return r + a * __builtin_shufflevector(b, b, 3, 3, 3, 3); }
// CHECK-LABEL: _by_double:
// CHECK-NEXT:  fmls.2d v0, v1, v2[1]
// CHECK-NEXT:  ret
f64x2 by_double(f64x2 r, f64x2 a, f64x2 b) { return r - __builtin_shufflevector(b, b, 1, 1) * a; }
// CHECK-LABEL: _by_integer:
// CHECK-NEXT:  mls.4s v0, v1, v2[2]
// CHECK-NEXT:  ret
u32x4 by_integer(u32x4 r, u32x4 a, u32x4 b) { return r - a * __builtin_shufflevector(b, b, 2, 2, 2, 2); }
// XTN
// CHECK-LABEL: _narrow:
// CHECK-NEXT:  uzp1.8h v0, v0, v0
// CHECK-NEXT:  ret
i16x4 narrow(u32x4 a) { return __builtin_convertvector(a, i16x4); }
// CHECK-LABEL: _bits:
// CHECK-NEXT:  fmov x0, d0
// CHECK-NEXT:  ret
long bits(f32x2 v) { return (long)v; }
// The vectors of a structure are in registers of their own.
typedef struct { u32x4 v[3]; } u32x4x3;
// CHECK-LABEL: _insert_first:
// CHECK-NEXT:  mov.16b v0, v3
// CHECK-NEXT:  ret
u32x4x3 insert_first(u32x4x3 a, u32x4 x) { a.v[0] = x; return a; }
// CHECK-LABEL: _twice:
// CHECK:       b _other
u32x4x3 other(u32x4x3, u32x4x3);
u32x4x3 twice(u32x4x3 a) { return other(a, a); }
// Two results that are in the registers of each other go through a free one.
typedef struct { u32x4 v[2]; } u32x4x2;
// CHECK-LABEL: _swapped:
// CHECK-NEXT:  mov.16b v2, v1
// CHECK-NEXT:  mov.16b v1, v0
// CHECK-NEXT:  mov.16b v0, v2
// CHECK-NEXT:  ret
u32x4x2 swapped(u32x4 a, u32x4 b) { return (u32x4x2){b, a}; }
