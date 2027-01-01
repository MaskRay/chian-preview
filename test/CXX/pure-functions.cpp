// Calls of pure and const functions that may throw: they are merged, as they write no memory, and the exceptions stay.
// RUN: lamvil++ -fno-clang -O2 %s -o %t && %t
// RUN: lamvil++ -fno-clang -O2 -c %s -o %t.o && llvm-objdump -d --no-show-raw-insn %t.o | FileCheck %s
int table[4] = {1, 2, 3, 4};
__attribute__((pure, noinline)) int element(int i) {
  if (i > 3)
    throw i;
  return table[i];
}
__attribute__((const, noinline)) int twice(int i) {
  if (i < 0)
    throw -i;
  return i * 2;
}
// CHECK-LABEL: <_Z6mergedi>:
// CHECK:         callq
// CHECK-NOT:     callq
// CHECK:         retq
int merged(int i) { return twice(i) + twice(i); }
// CHECK-LABEL: <_Z6storedi>:
// CHECK-COUNT-2: callq
// CHECK:         retq
int stored(int i) {
  int before = element(i);
  table[i] = 50;
  return before + element(i);
}
__attribute__((noinline)) int sum(int i, int n) {
  int s = 0;
  while (n--)
    s += twice(i);
  return s;
}
int caught(int i) {
  int r = 1000;
  try {
    r = element(i);
  } catch (int x) {
    r = -x;
  }
  return r;
}
int main() {
  // A loop without a round calls nothing.
  if (merged(3) != 12 || stored(2) != 53 || sum(-1, 0) != 0 || sum(2, 3) != 12 || caught(0) != 1 || caught(9) != -9)
    return 1;
  try {
    sum(-5, 2);
  } catch (int x) {
    return x != 5;
  }
  return 2;
}
