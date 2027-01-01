// A product and a sum in the same expression are one operation, as in clang.
// REQUIRES: aarch64-objdump
// RUN: lamvil -fno-clang -verify -stats -O2 --target=arm64-apple-macosx15 -c %s -o %t.o 2>&1 | FileCheck %s --check-prefix=STATS
// RUN: %aarch64-objdump --macho -d --no-show-raw-insn %t.o | FileCheck %s
// RUN: lamvil -fno-clang -O2 -ffp-contract=off --target=arm64-apple-macosx15 -c %s -o %t.off.o
// RUN: %aarch64-objdump --macho -d --no-show-raw-insn %t.off.o | FileCheck %s --check-prefix=OFF
// STATS-NOT: select:
// OFF-NOT: {{fn?m(add|sub)|fml[as]}}
typedef __attribute__((neon_vector_type(4))) float V;
typedef __attribute__((neon_vector_type(2))) double D;
// CHECK-LABEL: _scalar:
// CHECK-NEXT:  fmadd s0, s1, s2, s0
float scalar(float a, float b, float c) { return a + b * c; }
// CHECK-LABEL: _sum:
// CHECK-NEXT:  fmla.4s v0, v1, v2
// CHECK-NEXT:  ret
V sum(V a, V b, V c) { return a + b * c; }
// CHECK-LABEL: _difference:
// CHECK-NEXT:  fmls.4s v0, v1, v2
// CHECK-NEXT:  ret
V difference(V a, V b, V c) { return a - b * c; }
// CHECK-LABEL: _negated:
// CHECK-NEXT:  fneg.2d v0, v0
// CHECK-NEXT:  fmla.2d v0, v1, v2
// CHECK-NEXT:  ret
D negated(D a, D b, D c) { return b * c - a; }
// CHECK-LABEL: _update:
// CHECK-NEXT:  fmla.2d v0, v1, v2
// CHECK-NEXT:  ret
D update(D a, D b, D c) { a += b * c; return a; }
// The first product is the fused one.
// CHECK-LABEL: _products:
// CHECK-NEXT:  fmul.4s v0, v0, v2
// CHECK-NEXT:  fmla.4s v0, v1, v2
// CHECK-NEXT:  ret
V products(V a, V b, V c) { return b * c + a * c; }
// CHECK-LABEL: _negated_product:
// CHECK-NEXT:  fmls.4s v0, v1, v2
// CHECK-NEXT:  ret
V negated_product(V a, V b, V c) { return a + -(b * c); }
// CHECK-LABEL: _half:
// CHECK-NEXT:  fmla.4s v0, v1, v2
// CHECK-NEXT:  ret
typedef __attribute__((neon_vector_type(2))) float V2;
V2 half(V2 a, V2 b, V2 c) { return a + b * c; }
// Assignments round the product.
// CHECK-LABEL: _variable:
// CHECK-NEXT:  fmul.4s v1, v1, v2
// CHECK-NEXT:  fadd.4s v0, v0, v1
// CHECK-NEXT:  ret
V variable(V a, V b, V c) { V t = b * c; return a + t; }
// CHECK-LABEL: _assignment:
// CHECK-NEXT:  fmul.4s v1, v1, v2
// CHECK-NEXT:  fadd.4s v0, v1, v0
// CHECK-NEXT:  ret
V assignment(V a, V b, V c) { V t; return (t = b * c) + a; }
