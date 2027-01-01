// At -O2, few values are live across blocks, and a function with too many of
// them goes to the direct generator.
// RUN: lamvil++ -fno-clang -verify -stats -O2 %s -o %t 2>&1 | FileCheck %s --check-prefix=STATS
// RUN: %t | FileCheck %s --check-prefix=OUT
// RUN: llvm-objdump -d --no-show-raw-insn %t | FileCheck %s
// STATS: too many values live across blocks{{[[:space:]]+}}1{{$}}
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

// Each `or` stays in the block of its operands, so that only `failed` is live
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

// The calls are invokes, whose results are only available in the normal
// destination.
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

// 800 variables are live across 800 branches.
#define TEN(m, i) m(i##0) m(i##1) m(i##2) m(i##3) m(i##4) m(i##5) m(i##6) m(i##7) m(i##8) m(i##9)
#define HUNDRED(m, i) \
  TEN(m, i##0) \
  TEN(m, i##1) TEN(m, i##2) TEN(m, i##3) TEN(m, i##4) TEN(m, i##5) TEN(m, i##6) TEN(m, i##7) TEN(m, i##8) TEN(m, i##9)
#define ALL(m) \
  HUNDRED(m, 1) HUNDRED(m, 2) HUNDRED(m, 3) HUNDRED(m, 4) HUNDRED(m, 5) HUNDRED(m, 6) HUNDRED(m, 7) HUNDRED(m, 8)
#define DEFINE(i) int x##i = next(i);
#define BRANCH(i) \
  if (next(i + 1) == 0) \
    use(i);
#define ADD(i) sum = sum * 3 + x##i;
// CHECK-LABEL: <_Z4manyv>:
N unsigned many() {
  unsigned sum = 0;
  ALL(DEFINE)
  ALL(BRANCH)
  ALL(ADD)
  return sum;
}

// The product is the last use of two values, too, but it is not needed if the loop ends.
// CHECK-LABEL: <_Z7guardedPKiS0_d>:
// CHECK:         cmpl $0x7,
// CHECK-NEXT:    jg
// CHECK:         addsd
// CHECK-NEXT:    mulsd
N void use(double x) {
  if (x == 1000)
    throw x;
}
N void guarded(const int *p, const int *end, double scale) {
  for (; p != end; ++p) {
    if (*p > 7)
      break;
    use((*p + 0.5) * scale);
  }
}

int main() {
  unsigned sum = 0;
  for (int i = 100; i < 900; ++i)
    sum = sum * 3 + next(i);
  const int numbers[] = {1, 9};
  guarded(numbers, numbers + 2, 2);
  // OUT: 0 31 1
  printf("%d %d %d\n", tests(), cleanups(), many() == sum);
}
