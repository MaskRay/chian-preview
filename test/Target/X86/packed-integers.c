// Products, sums of differences and saturating conversions of integers: one instruction each.
// RUN: mkdir -p %t && cd %t
// RUN: lamvil -fno-clang -O2 -w -c %s -o a.o && llvm-objdump -d --no-show-raw-insn a.o | FileCheck %s
// RUN: clang -O0 -w %s -o clang && ./clang > expected
// RUN: lamvil -fno-clang -O0 -w %s -o O0 && ./O0 | diff expected -
// RUN: lamvil -fno-clang -O2 -w %s -o O2 && ./O2 | diff expected -
// RUN: lamvil -fno-clang -O2 -w -emit-llvm -S %s -o a.ll && clang a.ll -o llvm && ./llvm | diff expected -
#include <emmintrin.h>
#include <stdio.h>
#define N __attribute__((noinline))

// CHECK-LABEL: <mulhi_epi16>:
// CHECK-NEXT:  pmulhw (%rdi), %xmm0
// CHECK-NEXT:  retq
N __m128i mulhi_epi16(__m128i a, __m128i *b) { return _mm_mulhi_epi16(a, *b); }
// CHECK-LABEL: <mulhi_epu16>:
// CHECK-NEXT:  pmulhuw (%rdi), %xmm0
// CHECK-NEXT:  retq
N __m128i mulhi_epu16(__m128i a, __m128i *b) { return _mm_mulhi_epu16(a, *b); }
// CHECK-LABEL: <mul_epu32>:
// CHECK-NEXT:  pmuludq %xmm1, %xmm0
// CHECK-NEXT:  retq
N __m128i mul_epu32(__m128i a, __m128i b) { return _mm_mul_epu32(a, b); }
// CHECK-LABEL: <madd_epi16>:
// CHECK-NEXT:  pmaddwd (%rdi), %xmm0
// CHECK-NEXT:  retq
N __m128i madd_epi16(__m128i a, __m128i *b) { return _mm_madd_epi16(a, *b); }
// CHECK-LABEL: <sad_epu8>:
// CHECK-NEXT:  psadbw %xmm1, %xmm0
// CHECK-NEXT:  retq
N __m128i sad_epu8(__m128i a, __m128i b) { return _mm_sad_epu8(a, b); }
// CHECK-LABEL: <packs_epi16>:
// CHECK-NEXT:  packsswb %xmm1, %xmm0
// CHECK-NEXT:  retq
N __m128i packs_epi16(__m128i a, __m128i b) { return _mm_packs_epi16(a, b); }
// CHECK-LABEL: <packs_epi32>:
// CHECK-NEXT:  packssdw %xmm1, %xmm0
// CHECK-NEXT:  retq
N __m128i packs_epi32(__m128i a, __m128i b) { return _mm_packs_epi32(a, b); }
// CHECK-LABEL: <packus_epi16>:
// CHECK-NEXT:  packuswb %xmm1, %xmm0
// CHECK-NEXT:  retq
N __m128i packus_epi16(__m128i a, __m128i b) { return _mm_packus_epi16(a, b); }

static void show(__m128i v) {
  unsigned char c[16];
  _mm_storeu_si128((__m128i *)c, v);
  for (int i = 0; i < 16; i++)
    printf("%02x", c[i]);
  puts("");
}
int main() {
  // The limits of bytes, of 16 and of 32 bits, and their neighbours.
  static const short v[][8] = {{-32768, -32768, 32767, 32767, -1, 1, 0, 255}, {-128, -129, 127, 128, 256, 254, -2, 3},
                               {-1, 32767, 0, -32768, -32768, -1, 32767, 0}, {12345, -4321, 777, -7, 99, 1000, -1000, 42}};
  for (int i = 0; i < 4; i++)
    for (int j = 0; j < 4; j++) {
      __m128i a = _mm_loadu_si128((const __m128i *)v[i]), b = _mm_loadu_si128((const __m128i *)v[j]);
      show(mulhi_epi16(a, &b)), show(mulhi_epu16(a, &b)), show(mul_epu32(a, b));
      show(madd_epi16(a, &b)), show(sad_epu8(a, b)), show(packs_epi16(a, b)), show(packs_epi32(a, b)), show(packus_epi16(a, b));
    }
}
