// RUN: lamvil++ -fno-clang --target=arm64-apple-macosx15 -emit-llvm %s -o - | FileCheck %s
// The types of arm_neon.h differ from each other and from vector_size.
typedef __attribute__((neon_vector_type(16))) unsigned char uint8x16_t;
typedef __attribute__((neon_polyvector_type(16))) unsigned char poly8x16_t;
typedef __attribute__((vector_size(16))) unsigned char plain;

// CHECK-DAG: @_Z1f17__simd128_uint8_tS_(
void f(uint8x16_t, uint8x16_t) {}
// CHECK-DAG: @_Z1f17__simd128_poly8_t(
void f(poly8x16_t) {}
// CHECK-DAG: @_Z1fDv16_h(
void f(plain) {}
// CHECK-DAG: @_Z1f17__simd64_uint64_t(
void f(__attribute__((neon_vector_type(1))) unsigned long long) {}
// CHECK-DAG: @_Z1f19__simd128_float64_t(
void f(__attribute__((neon_vector_type(2))) double) {}

// They convert to each other without a cast.
plain same(uint8x16_t v) { return v; }
// CHECK-DAG: @_Z1tI17__simd128_uint8_tEvT_(
template <class T> void t(T) {}
void use(uint8x16_t v) { t(v), f(v + v, v); }
