// What -m options for extensions and the attribute target allow.
// RUN: lamvil -fno-clang -O2 -S %s -o - | FileCheck %s
// RUN: lamvil -fno-clang -O2 -emit-llvm -S %s -o - | FileCheck %s --check-prefix=LLVM
// RUN: not lamvil -fno-clang -c -DCALL %s -o %t.o 2>&1 | FileCheck %s --check-prefix=CALL
// RUN: not lamvil -fno-clang -c -DBUILTIN %s -o %t.o 2>&1 | FileCheck %s --check-prefix=BUILTIN
// RUN: lamvil -fno-clang -mssse3 -fsyntax-only -DCALL -DBUILTIN %s
// RUN: not lamvil -fno-clang -fsyntax-only -DAVX -DFMA %s 2>&1 | FileCheck %s --check-prefix=TARGET
// RUN: not lamvil -fno-clang -mavx -fsyntax-only -DFMA %s 2>&1 | FileCheck %s --check-prefix=TARGET
// RUN: lamvil -fno-clang -mavx -fsyntax-only -DAVX %s
// RUN: lamvil -fno-clang -mfma -fsyntax-only -DAVX -DFMA %s
// RUN: lamvil -fno-clang -O2 -mfma -S -DINTRINSICS %s -o - | FileCheck %s --check-prefix=INTRINSICS
// RUN: lamvil -mssse3 -dM -E -xc %s | FileCheck %s --check-prefix=SSSE3
// RUN: lamvil -mssse3 -mno-ssse3 -dM -E -xc %s | FileCheck %s --check-prefix=SSE3
// RUN: lamvil -msse3 -mno-sse3 -dM -E -xc %s | FileCheck %s --check-prefix=NONE
// RUN: lamvil -msse4.1 -dM -E -xc %s | FileCheck %s --check-prefix=SSE41
// RUN: lamvil -msse4.1 -mno-sse4 -dM -E -xc %s | FileCheck %s --check-prefix=SSSE3
// RUN: lamvil -msse4.1 -mno-ssse3 -mssse3 -dM -E -xc %s | FileCheck %s --check-prefix=SSSE3
// RUN: lamvil -msse4.1 -mno-sse3 -mssse3 -dM -E -xc %s | FileCheck %s --check-prefix=SSSE3
// RUN: lamvil -mcrc32 -mpclmul -maes -msha -mlzcnt -mbmi -mbmi2 -mno-ssse3 -dM -E -xc %s | FileCheck %s --check-prefix=CRC
// RUN: lamvil -march=x86-64-v2 -dM -E -xc %s | FileCheck %s --check-prefixes=V2,SSE42,POPCNT --implicit-check-not=__k8
// The base is that of the last -march=, and the options change it from anywhere.
// RUN: lamvil -mno-popcnt -march=x86-64 -march=x86-64-v2 -msse4.2 -dM -E -xc %s | FileCheck %s --check-prefixes=V2,SSE42 --implicit-check-not=__POPCNT__
// RUN: lamvil -march=x86-64-v3 -dM -E -xc %s | FileCheck %s --check-prefixes=V2,SSE42,POPCNT,V3 --implicit-check-not=__k8
// RUN: lamvil -march=x86-64-v3 -mno-avx -dM -E -xc %s | FileCheck %s --check-prefixes=V2,SSE42 --implicit-check-not='__{{AVX|AVX2|FMA|F16C}}__'
// RUN: lamvil -msse4 -dM -E -xc %s | FileCheck %s --check-prefixes=SSE42,POPCNT --implicit-check-not=__LAHF_SAHF__
// RUN: lamvil -march=x86-64-v2 -mno-sse4.2 -dM -E -xc %s | FileCheck %s --check-prefixes=V2,CRC32,POPCNT --implicit-check-not=__SSE4_2__
#include <tmmintrin.h>

// SSSE3-DAG: #define __SSE3__ 1
// SSSE3-DAG: #define __SSSE3__ 1
// SSSE3-NOT: __SSE4_1__
// SSE41-DAG: #define __SSE4_1__ 1
// SSE41-DAG: #define __SSSE3__ 1
// SSE3-NOT: __SSSE3__
// SSE3: #define __SSE3__ 1
// SSE3-NOT: __SSSE3__
// NONE-NOT: __SSE3__
// CRC-NOT: __SSE3__
// CRC-DAG: #define __CRC32__ 1
// CRC-DAG: #define __PCLMUL__ 1
// CRC-DAG: #define __AES__ 1
// CRC-DAG: #define __SHA__ 1
// CRC-DAG: #define __LZCNT__ 1
// CRC-DAG: #define __BMI__ 1
// CRC-DAG: #define __BMI2__ 1
// V2-DAG: #define __LAHF_SAHF__ 1
// V2-DAG: #define __GCC_HAVE_SYNC_COMPARE_AND_SWAP_16 1
// V2-DAG: #define __SSE4_1__ 1
// V3-DAG: #define __AVX2__ 1
// V3-DAG: #define __AVX__ 1
// V3-DAG: #define __BMI2__ 1
// V3-DAG: #define __BMI__ 1
// V3-DAG: #define __F16C__ 1
// V3-DAG: #define __FMA__ 1
// V3-DAG: #define __LZCNT__ 1
// V3-DAG: #define __MOVBE__ 1
// SSE42-DAG: #define __SSE4_2__ 1
// SSE42-DAG: #define __CRC32__ 1
// CRC32-DAG: #define __CRC32__ 1
// POPCNT-DAG: #define __POPCNT__ 1

#define SSSE3 __attribute__((target("ssse3")))
static SSSE3 __m128i shuffle(__m128i a, __m128i b) { return _mm_shuffle_epi8(a, b); }
static int one(int x) { return x + 1; }

// A function that lacks the feature does not get the instructions of its callee.
// CHECK-LABEL: plain:
// CHECK: jmp{{.*}}shuffle
// LLVM: define {{.*}}@plain({{.*}}) uwtable {
__m128i plain(__m128i a, __m128i b) { return shuffle(a, b); }

// CHECK-LABEL: with_it:
// CHECK: pshufb
// LLVM: define {{.*}}@with_it({{.*}}) uwtable "target-features"="+sse3,+ssse3"
SSSE3 __m128i with_it(__m128i a, __m128i b) { return shuffle(a, b); }

// A callee without the feature is inlined as always.
// CHECK-LABEL: takes_plain:
// CHECK-NOT: one
// CHECK: ret
__attribute__((target("sse4.1"))) int takes_plain(int x) { return one(x); }

// An instruction of the extension stays behind the condition, also where its callee is only found by inlining.
static SSSE3 void shuffle_into(__m128i *out, __m128i a, __m128i b) { *out = _mm_shuffle_epi8(a, b); }
static void apply(void (*f)(__m128i *, __m128i, __m128i), __m128i *out, __m128i a, __m128i b) { f(out, a, b); }
// Not before the loop, whose blocks have labels.
// CHECK-LABEL: guarded:
// CHECK-NOT: pshufb
// CHECK: {{^}}.LBB
// CHECK: pshufb
void guarded(int has, int n, __m128i *out, __m128i a, __m128i b) {
  for (int i = 0; i != n; ++i)
    if (has)
      apply(shuffle_into, &out[i], a, b);
}

// sse4.2 includes CRC32.
// CHECK-LABEL: checksum:
// CHECK: crc32
// LLVM: define {{.*}}@checksum({{.*}}) uwtable "target-features"="+sse3,+ssse3,+sse4.1,+crc32,+popcnt,+sse4.2"
__attribute__((target("sse4.2"))) unsigned checksum(unsigned c, unsigned x) { return __builtin_ia32_crc32si(c, x); }

#ifdef CALL
// CALL: a call of an always_inline function that needs a target feature the caller lacks is not supported
__m128i call(__m128i a) { return _mm_shuffle_epi8(a, a); }
#endif

#ifdef BUILTIN
typedef char V __attribute__((vector_size(16)));
// BUILTIN: a builtin in a function without its target feature is not supported
V builtin(V a) { return __builtin_ia32_pshufb128(a, a); }
#endif

// These change more than instructions, unless all functions have them.
// TARGET: attribute 'target' is not supported yet
#ifdef AVX
__attribute__((target("avx"))) int with_avx(int x) { return x; }
#endif
#ifdef FMA
__attribute__((target("avx,fma"))) double with_fma(double x, double y, double z) { return x * y + z; }
#endif
#ifdef INTRINSICS
#include <immintrin.h>
// INTRINSICS-LABEL: multiply_add:
// INTRINSICS:       vfmadd213ps xmm0, xmm1, xmm2
// INTRINSICS-NEXT:  ret
__m128 multiply_add(__m128 x, __m128 y, __m128 z) { return _mm_fmadd_ps(x, y, z); }
#endif
