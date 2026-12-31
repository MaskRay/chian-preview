// A static variable of a function is kept if it is marked as used, though nothing refers to it.
// RUN: lamvil -O0 -c %s -o %t.O0.o && llvm-nm %t.O0.o | FileCheck %s
// RUN: lamvil -O2 -c %s -o %t.O2.o && llvm-nm %t.O2.o | FileCheck %s
// CHECK-NOT: plain
// CHECK: d f.kept
// CHECK-NEXT: d f.named
// CHECK-NOT: plain
void f(void) {
  static int plain = 1, kept __attribute__((used)) = 2, named __attribute__((used, section("named"))) = 3;
}
