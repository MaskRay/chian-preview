// RUN: lamvil -fno-clang --target=arm64-apple-macosx15 -O2 -emit-llvm %s -o - | FileCheck %s
// RUN: not lamvil -fno-clang --target=arm64-apple-macosx15 -DERRORS -ferror-limit=0 -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=ERR
// RUN: not lamvil -fno-clang -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=X86
typedef __attribute__((neon_vector_type(8))) signed char int8x8_t;
typedef __attribute__((neon_vector_type(16))) signed char int8x16_t;
typedef __attribute__((neon_vector_type(4))) unsigned uint32x4_t;
typedef __fp16 float16_t;
typedef __attribute__((neon_vector_type(4))) float16_t float16x4_t;
// X86: error: 'neon_vector_type' attribute is not supported on targets missing 'neon'

// What they compute: CXX/neon-values.cpp.
// CHECK-LABEL: @load(
// CHECK: load <16 x i8>, ptr %{{.*}}, align 1
int8x16_t load(const void *p) { return __builtin_neon_vld1q_v(p, 50); }
// CHECK-LABEL: @store(
// CHECK: store <8 x i8> %{{.*}}, ptr %{{.*}}, align 1
void store(void *p, int8x8_t v) { __builtin_neon_vst1_v(p, v, 0); }
// An intrinsic that exists for many types.
// CHECK-LABEL: @add_product(
// CHECK: call <4 x float> @llvm.fmuladd.v4f32(<4 x float>
typedef __attribute__((neon_vector_type(4))) float float32x4_t;
float32x4_t add_product(float32x4_t a, float32x4_t b, float32x4_t c) { return a * b + c; }
__attribute__((target("v8.3a,neon"))) int targeted(void) { return 0; }
// __fp16 is float in arithmetic.
_Static_assert(sizeof(float16_t) == 2 && sizeof(+(float16_t)0) == 4 && sizeof(float16x4_t) == 8, "");

#ifdef ERRORS
// ERR: error: invalid vector element type '_Bool'
typedef __attribute__((neon_vector_type(16))) _Bool wrong_element;
// ERR: error: invalid vector element type 'signed char'
typedef __attribute__((neon_polyvector_type(16))) signed char wrong_poly;
// ERR: error: Neon vector size must be 64 or 128 bits
typedef __attribute__((neon_vector_type(3))) int wrong_size;
// ERR: error: argument value 16 is outside the valid range [0, 15]
int outside(int8x16_t v) { return __builtin_neon_vgetq_lane_i8(v, 16); }
// ERR: error: argument to '__builtin_neon_vshlq_n_v' must be a constant integer
int8x16_t variable(int8x16_t v, int n) { return __builtin_neon_vshlq_n_v(v, n, 32); }
#endif
