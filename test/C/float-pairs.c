// Two floats in eight bytes are passed as a vector, which the passes take apart
// so that no value goes through memory. Other eight bytes are a double.
// RUN: lamvil -fno-clang -O2 -verify -emit-llvm %s -o - | FileCheck %s --implicit-check-not=alloca

struct Vec { float v[4]; };
struct Mixed { union { float f[2]; double d; }; float last; };

// CHECK: define dso_local { <2 x float>, <2 x float> } @scale(
__attribute__((noinline)) struct Vec scale(struct Vec a, float s) {
  return (struct Vec){{a.v[0] * s, a.v[1] * s, a.v[2] * s, 0}};
}
// CHECK: define dso_local { double, double } @mixed(
struct Mixed mixed(const struct Mixed *p) { return *p; }

static struct Vec add(struct Vec a, struct Vec b) {
  return (struct Vec){{a.v[0] + b.v[0], a.v[1] + b.v[1], a.v[2] + b.v[2], 0}};
}
// CHECK: define dso_local float @sum(
// CHECK-NOT: call
// CHECK: ret float
float sum(const struct Vec *p) {
  struct Vec r = add(p[0], p[1]);
  return r.v[0] + r.v[1] + r.v[2];
}
