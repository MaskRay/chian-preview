// Shuffles and elements of vectors of the program on arm64.
// REQUIRES: aarch64-objdump
// RUN: lamvil -fno-clang -verify -stats -O2 --target=arm64-apple-macosx15 -c %s -o %t.o 2>&1 | FileCheck %s --check-prefix=STATS
// RUN: %aarch64-objdump --macho -d --no-show-raw-insn %t.o | FileCheck %s --implicit-check-not=sp
// STATS-NOT: select:
// STATS-NOT: encode:
typedef unsigned short u16x8 __attribute__((vector_size(16)));
typedef unsigned u32x4 __attribute__((vector_size(16)));
typedef unsigned long u64x2 __attribute__((vector_size(16)));
typedef short i16x4 __attribute__((vector_size(8)));
typedef unsigned u32x2 __attribute__((vector_size(8)));
typedef float f32x2 __attribute__((vector_size(8)));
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
// CHECK-LABEL: _add_float:
// CHECK:       fadd s2, s0, s1
// CHECK:       mov.s v2[1], v0[0]
f32x2 add_float(f32x2 a, f32x2 b) { return a + b; }
// CHECK-LABEL: _add32:
// CHECK:       mov.s w0, v0[1]
// CHECK:       mov.s v0[1], w0
u32x2 add32(u32x2 a, u32x2 b) { return a + b; }
// CHECK-LABEL: _bits:
// CHECK-NEXT:  fmov x0, d0
// CHECK-NEXT:  ret
long bits(f32x2 v) { return (long)v; }
