// Loops with the vector instructions of SSE4 give what those of SSE2 give.
// RUN: lamvil -fno-clang -march=x86-64-v2 -O2 -S %s -o - | FileCheck %s
// RUN: lamvil -fno-clang -verify -O2 %s -o %t.1 && %t.1 > %t.expected
// RUN: lamvil -fno-clang -verify -march=x86-64-v2 -O2 %s -o %t.2 && %t.2 | diff %t.expected -
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define LOOP(name, To, From, value)                                                                                    \
  __attribute__((noinline)) void name(void *restrict to, const void *restrict l, const void *restrict r, int n) {      \
    To *a = to;                                                                                                        \
    const From *b = l, *c = r;                                                                                         \
    for (int i = 0; i < n; ++i)                                                                                        \
      a[i] = value;                                                                                                    \
  }
#define ARITHMETIC(type)                                                                                               \
  LOOP(mul_##type, type##_t, type##_t, b[i] * c[i])                                                                    \
  LOOP(min_##type, type##_t, type##_t, b[i] < c[i] ? b[i] : c[i])                                                      \
  LOOP(max_##type, type##_t, type##_t, c[i] >= b[i] ? c[i] : b[i])
#define EXTENSION(to, from) LOOP(to##_from_##from, to##_t, from##_t, b[i] + (to##_t)c[i])

// CHECK-LABEL: min_int8:
// CHECK: pminsb
// CHECK-LABEL: max_int8:
// CHECK: pmaxsb
ARITHMETIC(int8)
// CHECK-LABEL: min_uint16:
// CHECK: pminuw
// CHECK-LABEL: max_uint16:
// CHECK: pmaxuw
ARITHMETIC(uint16)
// CHECK-LABEL: mul_int32:
// CHECK: pmulld
// CHECK-LABEL: min_int32:
// CHECK: pminsd
// CHECK-LABEL: max_int32:
// CHECK: pmaxsd
ARITHMETIC(int32)
// CHECK-LABEL: min_uint32:
// CHECK: pminud
// CHECK-LABEL: max_uint32:
// CHECK: pmaxud
ARITHMETIC(uint32)

// CHECK-LABEL: int16_from_int8:
// CHECK: pmovsxbw
// CHECK-LABEL: int32_from_int8:
// CHECK: pmovsxbd
// CHECK-LABEL: uint32_from_uint8:
// CHECK: pmovzxbd
// CHECK-LABEL: int32_from_int16:
// CHECK: pmovsxwd
// CHECK-LABEL: int64_from_int8:
// CHECK: pmovsxbd
// CHECK: pmovsxdq
// CHECK-LABEL: int64_from_int16:
// CHECK: pmovsxwq
// CHECK-LABEL: uint64_from_uint16:
// CHECK: pmovzxwq
// CHECK-LABEL: int64_from_int32:
// CHECK: pmovsxdq
EXTENSION(int16, int8)
EXTENSION(int32, int8)
EXTENSION(uint32, uint8)
EXTENSION(int32, int16)
EXTENSION(int64, int8)
EXTENSION(int64, int16)
EXTENSION(uint64, uint16)
EXTENSION(int64, int32)

// CHECK-LABEL: select_equal:
// CHECK: pcmpeqq
// CHECK: pblendvb
// CHECK-LABEL: select_greater:
// CHECK: pcmpgtq
// CHECK: pblendvb
LOOP(select_equal, int64_t, int64_t, b[i] == c[i] ? b[i] + 1 : c[i])
LOOP(select_greater, int64_t, int64_t, b[i] > c[i] ? b[i] + 1 : c[i])

// Not a blend by the signs of bytes.
// CHECK-LABEL: min_with_zero:
// CHECK: pminsd
LOOP(min_with_zero, int32_t, int32_t, (b[i] < 0 ? b[i] : 0) + c[i])

typedef int32_t Ints __attribute__((vector_size(16)));
typedef int64_t Longs __attribute__((vector_size(16)));
typedef uint8_t Bytes __attribute__((vector_size(16)));
// CHECK-LABEL: elements:
// CHECK-DAG: pextrd {{.*}}, 2
// CHECK-DAG: pextrq {{r[a-z]+}}, xmm{{[0-9]}}, 1
// CHECK-DAG: pextrb {{.*}}, 7
__attribute__((noinline)) void elements(void *restrict to, const void *restrict l, const void *restrict r, int n) {
  const Ints *a = l;
  const Longs *b = r;
  const Bytes *c = l;
  int64_t *result = to;
  result[0] = (*a + 1)[2];
  result[1] = (*b + 1)[1] + n;
  result[2] = (*c + 1)[7];
}

int main(void) {
  static void (*const loops[])(void *, const void *, const void *, int) = {
      mul_int8,        min_int8,        max_int8,          mul_uint16,       min_uint16,      max_uint16,
      mul_int32,       min_int32,       max_int32,         mul_uint32,       min_uint32,      max_uint32,
      int16_from_int8, int32_from_int8, uint32_from_uint8, int32_from_int16, int64_from_int8, int64_from_int16,
      uint64_from_uint16, int64_from_int32, select_equal, select_greater, min_with_zero, elements};
  _Alignas(16) unsigned char l[256], r[256], result[512];
  for (unsigned i = 0, x = 1; i != 256; ++i) {
    x = x * 1103515245 + 12345;
    l[i] = x >> 16, r[i] = i % 9 ? x >> 23 : l[i];
  }
  for (unsigned i = 0; i != sizeof(loops) / sizeof(*loops); ++i) {
    uint64_t hash = 0;
    memset(result, 0, sizeof(result));
    loops[i](result, l, r, 31);
    for (unsigned j = 0; j != sizeof(result); ++j)
      hash = hash * 1099511628211 + result[j];
    printf("%u %llx\n", i, (unsigned long long)hash);
  }
}
