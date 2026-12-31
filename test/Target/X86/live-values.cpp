// The number of values that are live across blocks at -O2.
// RUN: lamvil++ -fno-clang -verify -O2 %s -o %t && %t | FileCheck %s --check-prefix=OUT
// RUN: llvm-objdump -d --no-show-raw-insn %t | FileCheck %s
#include <cstdio>
#define N __attribute__((noinline))
N int next(int x) { return x * 5 & 255; }
N void use(int x) {
  if (x == 1000)
    throw x;
}
struct Cleanup {
  N ~Cleanup() { use(1); }
};
static bool test(int expected, int x) {
  if (x == expected)
    return false;
  use(x);
  return true;
}

// Each `or` stays with the result of its test, so that only `failed` is live
// across the calls.
// CHECK-LABEL: <_Z5testsv>:
// CHECK:         orb
// CHECK:         callq {{.*}}<_Z4nexti>
// CHECK:         orb
// CHECK:         callq {{.*}}<_Z4nexti>
// CHECK:         orb
N bool tests() {
  bool failed = false;
  failed |= test(5, next(1));
  failed |= test(10, next(2));
  failed |= test(15, next(3));
  failed |= test(20, next(4));
  return failed;
}

// The result of a call that may throw only exists in the block that it
// returns to.
// CHECK-LABEL: <_Z8cleanupsv>:
// CHECK:         orl
// CHECK:         callq {{.*}}<_Z4nexti>
// CHECK:         orl
// CHECK:         callq {{.*}}<_Z4nexti>
// CHECK:         orl
N int cleanups() {
  Cleanup c;
  int bits = next(1);
  use(1);
  bits |= next(2);
  use(2);
  bits |= next(3);
  use(3);
  bits |= next(4);
  use(4);
  return bits;
}

// CHECK-LABEL: <main>:
int main() {
  // OUT: 0 31
  printf("%d %d\n", tests(), cleanups());
}
