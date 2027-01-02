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
