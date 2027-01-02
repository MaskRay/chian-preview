// The elements that a blend masks are unspecified in its shuffles, but must not be poison in the IR for LLVM.
// RUN: lamvil -fno-clang -O2 -S -emit-llvm %s -o %t.ll && FileCheck %s < %t.ll && clang -w -O2 %t.ll -o %t && %t
typedef float V __attribute__((vector_size(16)));
// CHECK:      %[[V:v[0-9]+]].lanes = shufflevector <4 x float> {{.*}} poison
// CHECK-NEXT: %[[V]] = freeze <4 x float> %[[V]].lanes
__attribute__((noinline)) V blend(V a, V b) { return __builtin_shufflevector(a, b, 4, 1, 2, 3); }
int main(void) {
  V r = blend((V){1, 2, 3, 4}, (V){5, 6, 7, 8});
  return r[0] != 5 || r[1] != 2 || r[2] != 3 || r[3] != 4;
}
