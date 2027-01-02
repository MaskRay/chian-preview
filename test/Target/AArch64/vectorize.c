// Loops in vectors at -O2 on arm64. ../X86/vectorize.c has all types and operations, and runs.
// REQUIRES: aarch64-objdump
// RUN: lamvil -fno-clang -verify -stats -O2 --target=arm64-apple-macosx15 -c %s -o %t.o 2>&1 | FileCheck %s --check-prefix=STATS
// RUN: %aarch64-objdump --macho -d --no-show-raw-insn %t.o | FileCheck %s
// RUN: lamvil -fno-clang -verify -stats -O2 --target=arm64-apple-macosx15 -c %S/../X86/vectorize.c -o %t.o 2>&1 | FileCheck %s --check-prefix=STATS
// STATS-NOT: select:
// STATS-NOT: encode:
typedef signed char i8; typedef unsigned char u8; typedef short i16; typedef unsigned short u16; typedef int i32;
typedef unsigned u32; typedef long i64; typedef unsigned long u64; typedef float f32; typedef double f64;
#define MAP(NAME, T, S, E) \
  void NAME(T *restrict q, const S *restrict a, const S *restrict b) { for (long i = 0; i < 256; i++) { S x = a[i], y = b[i]; q[i] = E; } }
// CHECK-LABEL: _mul_add8:
// CHECK:       mla.16b
MAP(mul_add8, u8, u8, x * y + x)
// CHECK-LABEL: _mul_sub16:
// CHECK:       mls.8h
MAP(mul_sub16, i16, i16, x - x * y)
// CHECK-LABEL: _neg32:
// CHECK:       neg.4s
MAP(neg32, i32, i32, -x)
// CHECK-LABEL: _logic64:
// CHECK:       bic.16b
// CHECK:       orr.16b
// CHECK:       eor.16b
MAP(logic64, u64, u64, (x & ~y) ^ (x | y))
// CHECK-LABEL: _or_not32:
// CHECK:       orn.16b
MAP(or_not32, u32, u32, x | ~y)
// CHECK-LABEL: _not8:
// CHECK:       mvn.16b
MAP(not8, u8, u8, ~x)
// CHECK-LABEL: _shift32:
// CHECK:       shl.4s
// CHECK:       usra.4s
MAP(shift32, u32, u32, (x << 3) + (y >> 5))
// CHECK-LABEL: _shift64:
// CHECK:       sshr.2d
// CHECK:       sub.2d
MAP(shift64, i64, i64, (x >> 63) - y)
// CHECK-LABEL: _shift_each32:
// CHECK:       neg.4s
// CHECK:       sshl.4s
MAP(shift_each32, i32, i32, x >> (y & 31))
// CHECK-LABEL: _shift_each64:
// CHECK:       ushl.2d
MAP(shift_each64, u64, u64, x << (y & 63))
// CHECK-LABEL: _below16:
// CHECK:       cmhi.8h
MAP(below16, u16, u16, (x < y) * y)
// CHECK-LABEL: _at_least64:
// CHECK:       cmge.2d
// CHECK:       bsl.16b
MAP(at_least64, i64, i64, x >= y ? x : 3)
// CHECK-LABEL: _above_equal8:
// CHECK:       cmhs.16b
MAP(above_equal8, u8, u8, x >= y ? x : 3)
// CHECK-LABEL: _zero32:
// CHECK:       cmlt.4s
// CHECK:       cmgt.4s
// CHECK:       cmeq.4s
MAP(zero32, i32, i32, (x < 0) + (y > 0) * 2 + (x == y) * 4)
// CHECK-LABEL: _max32:
// CHECK:       umax.4s
MAP(max32, u32, u32, x > y ? x : y)
// CHECK-LABEL: _min32:
// CHECK:       smin.4s
MAP(min32, i32, i32, x > y ? y : x)
// CHECK-LABEL: _fp32:
// CHECK:       fmul.4s
// CHECK:       fdiv.4s
// CHECK:       fsub.4s
MAP(fp32, f32, f32, x * y / 3 - x)
// CHECK-LABEL: _fp64:
// CHECK:       fadd.2d
// CHECK:       fneg.2d
MAP(fp64, f64, f64, -(x + y))
// CHECK-LABEL: _ordered64:
// CHECK:       fcmeq.2d
// CHECK:       fcmge.2d
MAP(ordered64, f64, f64, x == y ? 1 : x <= y ? x : 3)
// CHECK-LABEL: _less32:
// CHECK:       fcmgt.4s
// CHECK:       bsl.16b
MAP(less32, f32, f32, x < y ? x : y)
// CHECK-LABEL: _widen16:
// CHECK:       sshll.4s
// CHECK:       sshll2.4s
MAP(widen16, i32, i16, x)
// CHECK-LABEL: _widen32:
// CHECK:       ushll.2d
// CHECK:       ushll2.2d
MAP(widen32, u64, u32, x)
// CHECK-LABEL: _narrow32:
// CHECK:       uzp1.8h
MAP(narrow32, u16, u32, x)
// CHECK-LABEL: _from_int:
// CHECK:       scvtf.4s
MAP(from_int, f32, i32, x)
// CHECK-LABEL: _from_uint:
// CHECK:       ucvtf.2d
MAP(from_uint, f64, u32, x)
// CHECK-LABEL: _to_uint:
// CHECK:       fcvtzu.4s
MAP(to_uint, u32, f32, x)
// CHECK-LABEL: _to_int:
// CHECK:       fcvtzs.2d
// CHECK:       uzp1.4s
MAP(to_int, i32, f64, x)
// CHECK-LABEL: _to_double:
// CHECK:       fcvtl
// CHECK:       fcvtl2
MAP(to_double, f64, f32, x)
// CHECK-LABEL: _to_float:
// CHECK:       fcvtn
// CHECK:       fcvtn2
MAP(to_float, f32, f64, x)
// CHECK-LABEL: _constants:
// CHECK-DAG:   ldr q{{[0-9]+}}, [x16, l_const.{{[0-9]+}}@PAGEOFF]
// CHECK-DAG:   movi.4s v{{[0-9]+}}, #0x55, lsl #8
// CHECK-DAG:   mvni.4s v{{[0-9]+}}, #0x1
// CHECK:       eor.16b
// CHECK-NEXT:  add.4s
// CHECK-NEXT:  and.16b
MAP(constants, u32, u32, ((x ^ 0x12345678) + 0x5500) & ~1)
// CHECK-LABEL: _reversed:
// CHECK:       rev64.8h v[[X:[0-9]+]], v{{[0-9]+}}
// CHECK-NEXT:  ext.16b v{{[0-9]+}}, v[[X]], v[[X]], #0x8
MAP(reversed, u16, u16, a[255 - i])
// CHECK-LABEL: _stride:
// CHECK:       mov.s v{{[0-9]+}}[1], w{{[0-9]+}}
MAP(stride, i32, i32, a[3 * i] * a[2 * i] + x)
// CHECK-LABEL: _long_products64:
// CHECK:       umull.2d
// CHECK:       umull2.2d
MAP(long_products64, u64, u32, (u64)x * y)
// CHECK-LABEL: _long_product_add:
// CHECK:       smlal2.4s
// CHECK:       smlal.4s
MAP(long_product_add, i32, i16, q[i] + x * y)
// CHECK-LABEL: _products:
// CHECK:       ldp q[[A:[0-9]+]], q[[B:[0-9]+]],
// CHECK:       uzp1.8h v[[EVEN:[0-9]+]], v[[A]], v[[B]]
// CHECK:       smull.4s v[[SUM:[0-9]+]], v[[EVEN]], v
// CHECK:       uzp2.8h v[[ODD:[0-9]+]], v[[A]], v[[B]]
// CHECK:       smlal.4s v[[SUM]], v[[ODD]], v
// CHECK:       ssra.4s v{{[0-9]+}}, v[[SUM]], #0x8
int products(const i16 *a, const i16 *b, int n) {
  int s = 0;
  for (int i = 0; i < n; i++) s += (a[2 * i] * b[2 * i] + a[2 * i + 1] * b[2 * i + 1]) >> 8;
  return s;
}
// CHECK-LABEL: _greatest:
// CHECK:       umax.16b
// CHECK:       dup.2d v{{[0-9]+}}, v{{[0-9]+}}[1]
// CHECK:       umov.b w0, v{{[0-9]+}}[0]
u8 greatest(const u8 *a) { u8 s = 0; for (long i = 0; i < 256; i++) s = a[i] > s ? a[i] : s; return s; }
// CHECK-LABEL: _scale:
// CHECK:       fmla.4s
// CHECK:       fmadd s
void scale(f32 *restrict y, f32 *restrict x, f32 a, int n) {
  for (int i = 0; i < n; i++)
    y[i] += a * x[i];
}
