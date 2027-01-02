// AVX2 shifts each element by a count of its own.
// RUN: lamvil -fno-clang -verify -O2 -mavx2 -S %s -o %t.s && FileCheck %s --implicit-check-not=.byte < %t.s
// RUN: lamvil -fno-clang -O2 -mavx2 -c %s -o %t.1.o && clang -c %t.s -o %t.2.o
// RUN: llvm-objdump -d --no-addresses %t.1.o | grep -v nop | tail -n +3 > %t.expected && llvm-objdump -d --no-addresses %t.2.o | grep -v nop | tail -n +3 | diff %t.expected -
#define LOOP(NAME, TYPE, OP)                                                                                           \
  void NAME(TYPE *restrict r, const TYPE *x, const TYPE *n) {                                                          \
    for (int i = 0; i < 64; i++)                                                                                       \
      r[i] = x[i] OP n[i];                                                                                             \
  }
// CHECK-LABEL: left4:
// CHECK:       vpsllvd xmm{{[0-9]+}}, xmm{{[0-9]+}}, xmmword ptr [
// CHECK-LABEL: right4:
// CHECK:       vpsrlvd
// CHECK-LABEL: signed4:
// CHECK:       vpsravd
LOOP(left4, int, <<)
LOOP(right4, unsigned, >>)
LOOP(signed4, int, >>)
// CHECK-LABEL: left8:
// CHECK:       vpsllvq
// CHECK-LABEL: right8:
// CHECK:       vpsrlvq
// The sign is shifted, too.
// CHECK-LABEL: signed8:
// CHECK:       vpsrlvq [[SIGN:xmm[0-9]+]], [[SIGN]], xmm
// CHECK:       vxorps
// CHECK:       vpsubq
LOOP(left8, long, <<)
LOOP(right8, unsigned long, >>)
typedef long Longs __attribute__((vector_size(16)));
Longs signed8(Longs x, Longs n) { return x >> n; }
