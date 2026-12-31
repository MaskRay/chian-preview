// The last iteration that fulfills a condition is the greatest or the least induction, if that does not wrap.
// RUN: lamvil -w -fno-clang -verify -O2 %s -o %t && %t
// RUN: lamvil -w -fno-clang -O2 -c -emit-llvm %s -o - | FileCheck %s
#define SEARCH(NAME, T, I, START, FROM, STEP) \
  __attribute__((noinline)) static I NAME(const T *a, I n, T x) { \
    I last = START; \
    for (I i = FROM; STEP > 0 ? i < n : i > n - 90; i += STEP) \
      if (a[STEP > 0 ? i : i + 90] < x) last = i; \
    return last; \
  } \
  static int check_##NAME(const T *a, I n, T x) { \
    volatile I last = START; \
    for (volatile I i = FROM; STEP > 0 ? i < n : i > n - 90; i += STEP) \
      if (a[STEP > 0 ? i : i + 90] < x) last = i; \
    return last != NAME(a, n, x); \
  }
// CHECK-LABEL: @up(
// CHECK: phi <4 x i32> [ splat (i32 -1),
// A match hides a poison condition before it.
// CHECK: freeze <4 x i32>
SEARCH(up, int, int, -1, 0, 1)
// CHECK-LABEL: @up_long(
// CHECK: phi <2 x i64> [ splat (i64 3),
SEARCH(up_long, double, long, 3, 3, 1)
// CHECK-LABEL: @down(
// CHECK: phi <4 x i32> [ splat (i32 0),
SEARCH(down, float, int, 0, 0, -1)
// The start is greater than the first i.
// CHECK-LABEL: @above(
// CHECK-NOT: phi <
// CHECK: ret
SEARCH(above, int, int, 5, 0, 1)
int main() {
  static int a[200];
  static float f[200];
  static double d[200];
  unsigned z = 1;
  for (int i = 0; i < 200; i++) z = z * 1103515245 + 12345, a[i] = f[i] = d[i] = z >> 16 & 63;
  int bad = 0;
  for (int n = 0; n < 90; n++)
    for (int x = 0; x < 64; x += 3) bad |= check_up(a, n, x) | check_up_long(d, n, x) | check_down(f, n, x) | check_above(a, n, x);
  return bad;
}
