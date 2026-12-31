// Operators on vectors and SSE intrinsics are whole operations at -O2.
// RUN: clang -w -O1 %s -o %t.ref && %t.ref > %t.expected
// RUN: lamvil -w -fno-clang -verify %s -o %t.O0 && %t.O0 | diff %t.expected -
// RUN: lamvil -w -fno-clang -verify -O2 %s -o %t.O2 && %t.O2 | diff %t.expected -
// RUN: lamvil -w -fno-clang -O2 -c %s -o %t.o && llvm-objdump -d --no-print-imm-hex --no-show-raw-insn %t.o | FileCheck %s
// RUN: lamvil -w -fno-clang -verify -O2 -DX87 %s -o %t.x87 && %t.x87 | diff %t.expected -
#include <emmintrin.h>
#include <stdio.h>
#define N __attribute__((noinline))
typedef unsigned char u8 __attribute__((vector_size(16)));
typedef unsigned long u64 __attribute__((vector_size(16)));
typedef int i4 __attribute__((vector_size(16)));
typedef int i8 __attribute__((vector_size(32)));

// CHECK-LABEL: <end>:
// CHECK-NOT:     (%rsp)
// CHECK:         pcmpeqb
// CHECK:         pmovmskb
N int end(const char *p) { int n = 0; for (;; n += 16) { int m = _mm_movemask_epi8(_mm_cmpeq_epi8(_mm_loadu_si128((__m128i *)(p + n)), _mm_set1_epi8('\n'))); if (m) return n + __builtin_ctz(m); } }
// CHECK-LABEL: <letters>:
// CHECK-NOT:     setb
// CHECK-COUNT-2: pcmpgtb
// CHECK:         ret
N u8 letters(u8 c) { return (u8)(((c | 32) - 'a') < 26) | (u8)(c >= 0xc0); }
// Integers of 64 bits have no comparison in SSE2.
// CHECK-LABEL: <greater>:
// CHECK-NOT:     cmpq
// CHECK:         pcmpgtd
// CHECK:         ret
N u64 greater(u64 a, u64 b) { return (u64)(a > b); }
// CHECK-LABEL: <wide>:
// CHECK-COUNT-2: paddd
N i8 wide(i8 a, i8 b) { return (a + b) << 2 ^ ~a; }
// CHECK-LABEL: <less>:
// CHECK:         cmpltps
// CHECK:         movmskps
N int less(__m128 a, __m128 b) { return _mm_movemask_ps(_mm_cmplt_ps(a, b)) + 16 * _mm_movemask_pd(_mm_cmpnlt_pd((__m128d)a, (__m128d)b)); }
// CHECK-LABEL: <mixed>:
// CHECK-NOT:     (%rsp)
// CHECK:         ret
N i4 mixed(i4 a, i4 b) { return __builtin_shufflevector(a, b, 1, 4, 7, 2); }
// The halves of the operand of a product of 64 bits are constants.
N u64 product(u64 a, u64 b) { return a * (u64)__builtin_shufflevector(b, (u64){7, 9}, 2, 3) * (u64)__builtin_shufflevector((u64){3, 4}, b, 0, 2); }
// Products of numbers of 16 bits. The upper half of one factor is cleared, if it is not 0 already.
// CHECK-LABEL: <signed16>:
// CHECK:         psrld $16
// CHECK:         pmaddwd
// CHECK-LABEL: <by_byte>:
// CHECK-NOT:     {{andps|psrld}}
// CHECK:         pmaddwd
// CHECK-LABEL: <signed8>:
// CHECK:         andps
// CHECK:         pmaddwd
// CHECK-LABEL: <unsigned16>:
// CHECK:         pmuludq
#define PRODUCTS(NAME, T, S) N void NAME(int *restrict q, const T *a, const S *b, int n) { for (int i = 0; i < n; i++) q[i] = a[i] * b[i]; }
PRODUCTS(signed16, short, short) PRODUCTS(by_byte, unsigned char, short) PRODUCTS(signed8, signed char, signed char) PRODUCTS(unsigned16, unsigned short, short)
// One element is replaced after the other, and the vector is used in between.
N i4 row(i4 a, int x) { a[0] = x; i4 b = a * a; a[1] = 7; return a + b; }

// A variable whose elements are read through a pointer stays in a register, also in a loop.
// CHECK-LABEL: <count_up>:
// CHECK-NOT:     rsp
// CHECK:         divpd
// CHECK-NOT:     rsp
// CHECK-LABEL: <sum>:
typedef double d2 __attribute__((vector_size(16)));
N double count_up(d2 from, d2 step, double end) { d2 s = {0, 0}; for (d2 i = from; *(double *)&i <= end; i += step) s += step / i; return s[0] + s[1]; }

// The direct code generator compiles functions with x87 values, and has no vectors.
#ifdef X87
typedef long double real;
#else
typedef double real;
#endif
N real sum(i4 a, real x) { i4 b = a * 3 + (a > 1); return x + b[0] + b[1] + b[2] + b[3]; }

// Shifts have a function for a count that is not constant.
// CHECK-LABEL: <by_five>:
// CHECK-NEXT:    psllw $5, %xmm0
// CHECK-NEXT:    ret
// CHECK-LABEL: <by_word>:
// CHECK-NOT:     pextrw
// CHECK:         psllw %xmm1, %xmm0
// CHECK-LABEL: <halves>:
// CHECK-NEXT:    pshuflw $177, %xmm0, %xmm0
// CHECK-NEXT:    pshufhw $27, %xmm0, %xmm0
// CHECK-NEXT:    ret
// CHECK-LABEL: <bytes>:
// CHECK-NEXT:    pslldq $3, %xmm0
// CHECK-NEXT:    psrldq $5, %xmm0
// CHECK-NEXT:    ret
// CHECK-LABEL: <joined>:
// CHECK-NEXT:    psrldq $3, %xmm0
// CHECK-NEXT:    pslldq $13, %xmm1
// CHECK-NEXT:    orps %xmm1, %xmm0
// CHECK-NEXT:    ret
typedef __m128i V;
N V by_five(V a) { return _mm_slli_epi16(a, 5); }
N V by_word(V a, int n) { return _mm_slli_epi16(a, n); }
N V halves(V a) { return _mm_shufflehi_epi16(_mm_shufflelo_epi16(a, 0xb1), 0x1b); }
N V bytes(V a) { return _mm_srli_si128(_mm_slli_si128(a, 3), 5); }
N V joined(u8 a, u8 b) { return (V)__builtin_shufflevector(a, b, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18); }
void show(V v) { u64 a = (u64)v; printf("%lx %lx\n", a[0], a[1]); }
N void shifts(V a, int n) {
  show(by_word(a, n)); show(_mm_slli_epi32(a, n)); show(_mm_slli_epi64(a, n)); show(_mm_srli_epi16(a, n));
  show(_mm_srli_epi32(a, n)); show(_mm_srli_epi64(a, n)); show(_mm_srai_epi16(a, n)); show(_mm_srai_epi32(a, n));
}
N void shuffles(V a, V b) {
  show(by_five(a)); show(halves(a)); show(bytes(a)); show(joined((u8)a, (u8)b)); show(_mm_slli_si128(a, 16)); show(_mm_srli_si128(a, 16)); show(_mm_srli_epi32(a, 40)); show(_mm_srai_epi16(a, 40));
  show(_mm_shuffle_epi32(a, 0x1b)); show((V)_mm_shuffle_ps((__m128)a, (__m128)b, 0x1b)); show((V)_mm_shuffle_pd((__m128d)a, (__m128d)b, 1)); show((V)_mm_shuffle_pd((__m128d)a, (__m128d)b, 2));
}

int main(void) {
  char text[80]; for (int i = 0; i < 80; i++) text[i] = i * 7 + 1; text[37] = '\n'; printf("%d\n", end(text));
  u8 c; for (int i = 0; i < 16; i++) c[i] = i * 17 + 3; c = letters(c); for (int i = 0; i < 16; i++) printf("%d ", c[i]);
  u64 a = {1ul << 63, 5}, b = {7, 5ul << 32 | 9}; a = greater(a, b) + greater(b, a) * 2; printf("\n%ld %ld\n", a[0], a[1]);
  short s[16] = {-32768, -1, 32767, -7, 1, 2, 255, 256}; int p[4][16];
  signed16(p[0], s, s, 16); by_byte(p[1], (unsigned char *)s, s, 16); signed8(p[2], (signed char *)s, (signed char *)s, 16); unsigned16(p[3], (unsigned short *)s, s, 16); for (int i = 0; i < 64; i++) printf("%d\n", p[i / 16][i % 16]);
  a = product((u64){3, 5}, b); printf("%ld %ld\n", a[0], a[1]);
  i8 w = {1, -2, 3, -4, 5, -6, 7, -8}; w = wide(w, w * w); for (int i = 0; i < 8; i++) printf("%d ", w[i]);
  i4 m = mixed((i4){1, 2, 3, 4}, (i4){5, 6, 7, 8}); printf("\n%d %d %d %d\n", m[0], m[1], m[2], m[3]);
  m = row(m, 9); printf("%d %d %d %d\n", m[0], m[1], m[2], m[3]);
  printf("%g\n", count_up((d2){1, 2}, (d2){2, 2}, 9));
  printf("%d %g\n", less(_mm_set_ps(1, 2, 3, 4), _mm_set_ps(2, 2, __builtin_nanf(""), 5)), (double)sum(m, 0.5));
  V v = _mm_set_epi32(0x8fedcba9, 0x76543210, 0xfedc8765, 0x12349abc); shuffles(v, _mm_set1_epi32(0x01020304));
  for (int i = 0; i < 9; i++) shifts(v, (int[]){0, 5, 15, 16, 31, 32, 63, 64, -1}[i]);
  return 0;
}
