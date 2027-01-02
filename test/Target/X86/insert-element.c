// An element is inserted without taking the vector apart.
// RUN: lamvil -fno-clang -verify -O2 -S %s -o - | FileCheck %s --check-prefixes=CHECK,SSE2
// RUN: lamvil -fno-clang -verify -O2 -msse4.1 -S %s -o %t.s && FileCheck %s --check-prefixes=CHECK,SSE41 --implicit-check-not=.byte < %t.s
// RUN: lamvil -fno-clang -verify -O2 -mavx -S %s -o %t.avx.s && clang -c %t.avx.s -o /dev/null && FileCheck %s --check-prefix=AVX --implicit-check-not=.byte < %t.avx.s
typedef char Bytes __attribute__((vector_size(16)));
typedef short Shorts __attribute__((vector_size(16)));
typedef int Ints __attribute__((vector_size(16)));
typedef long long Longs __attribute__((vector_size(16)));
typedef float Floats __attribute__((vector_size(16)));

// In half of an element of 16 bits.
// CHECK-LABEL: byte:
// SSE2:        pextrw {{e[a-z]+}}, xmm1, 2
// SSE2:        pinsrw xmm0, {{.*}}, 2
// SSE2-NEXT:   ret
// SSE41:       pinsrb xmm0, edi, 5
// SSE41-NEXT:  ret
// AVX-LABEL:   byte:
// AVX:         vpinsrb xmm0, xmm1, edi, 5
// CHECK-LABEL: loaded_byte:
// SSE41:       pinsrb xmm0, byte ptr [rdi], 14
Bytes byte(Bytes w, Bytes v, int x) { return __builtin_ia32_vec_set_v16qi(v, x, 5); }
Bytes loaded_byte(Bytes v, char *x) { return __builtin_ia32_vec_set_v16qi(v, *x, 14); }

// CHECK-LABEL: half:
// CHECK:       pinsrw xmm0, edi, 3
// CHECK-NEXT:  ret
// CHECK-LABEL: loaded_half:
// CHECK:       pinsrw xmm0, word ptr [rdi], 3
// CHECK-NEXT:  ret
// AVX-LABEL:   loaded_half:
// AVX:         vpinsrw xmm0, xmm1, word ptr [rdi], 3
Shorts half(Shorts v, int x) { return __builtin_ia32_vec_set_v8hi(v, x, 3); }
Shorts loaded_half(Shorts w, Shorts v, short *x) { return __builtin_ia32_vec_set_v8hi(v, *x, 3); }

// CHECK-LABEL: word:
// SSE2:        movd
// SSE2-NEXT:   shufps
// SSE2-NEXT:   shufps
// SSE2-NEXT:   ret
// SSE41:       pinsrd xmm0, edi, 3
// CHECK-LABEL: number:
// SSE41:       insertps xmm0, xmm1, 32
Ints word(Ints v, int x) { return __builtin_ia32_vec_set_v4si(v, x, 3); }
Floats number(Floats v, float x) {
  v[2] = x;
  return v;
}

// CHECK-LABEL: low:
// CHECK:       movsd xmm0, xmm1
// CHECK-LABEL: high:
// CHECK:       punpcklqdq xmm0, xmm1
Longs low(Longs v, long long x) { return __builtin_ia32_vec_set_v2di(v, x, 0); }
Longs high(Longs v, long long x) { return __builtin_ia32_vec_set_v2di(v, x, 1); }

// The constant elements are one load.
// CHECK-LABEL: last:
// CHECK:       mov{{[au]}}ps xmm0, xmmword ptr [rip + {{.*}}]
// SSE41-NEXT:  pinsrd xmm0, edi, 3
// SSE41-NEXT:  ret
// CHECK-LABEL: halves:
// CHECK:       xorps xmm0, xmm0
// CHECK-NEXT:  pinsrw xmm0, edi, 1
// CHECK-NEXT:  pinsrw xmm0, esi, 6
// CHECK-NEXT:  ret
// CHECK-LABEL: first:
// CHECK:       xorps [[ZERO:xmm[0-9]+]], [[ZERO]]
// CHECK-NEXT:  movss [[ZERO]], xmm0
Ints last(int x) { return (Ints){1, 2, 3, x}; }
Shorts halves(short x, short y) { return (Shorts){0, x, 0, 0, 0, 0, y, 0}; }
Floats first(float x) { return (Floats){x, 0, 0, 0}; }

// CHECK-LABEL: low_half:
// SSE2:        punpckldq xmm0, xmm1
// SSE2-NEXT:   xorps xmm1, xmm1
// SSE2-NEXT:   punpcklqdq xmm0, xmm1
// SSE41:       movd xmm0, edi
// SSE41-NEXT:  pinsrd xmm0, esi, 1
// CHECK-NEXT:  ret
Ints low_half(int x, int y) { return (Ints){x, y, 0, 0}; }

// Two bytes are one element of 16 bits for SSE2.
// CHECK-LABEL: pair:
// SSE2:        shl esi, 8
// SSE2-NEXT:   or edi, esi
// SSE2:        pinsrw xmm0, edi, 2
// SSE41:       pinsrb xmm0, edi, 4
// SSE41-NEXT:  pinsrb xmm0, esi, 5
// CHECK-NEXT:  ret
Bytes pair(char x, char y) { return (Bytes){0, 0, 0, 0, x, y}; }

// movd, movq and the loads clear the other elements.
// CHECK-LABEL: only_first:
// CHECK-NEXT:  .cfi_startproc
// CHECK-NEXT:  movd xmm0, edi
// CHECK-NEXT:  ret
// CHECK-LABEL: only_loaded:
// CHECK-NEXT:  .cfi_startproc
// CHECK-NEXT:  movsd xmm0, qword ptr [rdi]
// CHECK-NEXT:  ret
Ints only_first(int x) { return (Ints){x, 0, 0, 0}; }
Longs only_loaded(long long *x) { return (Longs){*x, 0}; }

// The variable stays in a register, also if a memset or smaller elements initialize it.
// CHECK-LABEL: assigned:
// CHECK:       xorps xmm0, xmm0
// CHECK-NEXT:  pinsrw xmm0, edi, 3
// CHECK-NEXT:  ret
// CHECK-LABEL: filled:
// CHECK:       movsd xmm0, qword ptr [rip
// CHECK-NEXT:  ret
// CHECK-LABEL: filled_four:
// CHECK:       mov eax, 117901063
// CHECK-NEXT:  ret
Shorts assigned(short x) {
  Shorts v = {};
  v[3] = x;
  return v;
}
typedef short Shorts4 __attribute__((vector_size(8)));
Shorts4 filled(void) {
  Shorts4 v;
  __builtin_memset(&v, 1, sizeof v);
  return v;
}
typedef char Bytes4 __attribute__((vector_size(4)));
Bytes4 filled_four(void) {
  Bytes4 v;
  __builtin_memset(&v, 7, sizeof v);
  return v;
}
