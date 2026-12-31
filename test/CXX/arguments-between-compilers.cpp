// Arguments between functions that clang and lamvil compile.
// RUN: clang++ -w -c %s -o %t.ref-f.o && clang++ -w -c -DCALLER %s -o %t.ref.o
// RUN: lamvil -w -fno-clang -verify -c %s -o %t.f.o && lamvil -w -fno-clang -verify -O2 -c -DCALLER %s -o %t.o
// RUN: clang++ %t.ref.o %t.ref-f.o -o %t.ref && %t.ref > %t.expected
// RUN: clang++ %t.ref.o %t.f.o -o %t.out && %t.out | diff %t.expected -
// RUN: clang++ %t.o %t.ref-f.o -o %t.out && %t.out | diff %t.expected -
extern "C" int printf(const char *, ...);
struct Empty {};
// The second half is only padding, but needs its place on the stack.
struct LowHalf {
  alignas(16) float f;
  short s;
};
struct HighHalf {
  alignas(8) Empty e;
  long n;
};
struct Large {
  long a[3];
};
void onStack(int, int, int, int, int, int, Large l, LowHalf a, int i, HighHalf b, LowHalf c);
#ifndef CALLER
void onStack(int, int, int, int, int, int, Large l, LowHalf a, int i, HighHalf b, LowHalf c) {
  printf("%ld, %g %d, %d, %ld, %g %d\n", l.a[2], a.f, a.s, i, b.n, c.f, c.s);
}
#else
int main() {
  onStack(1, 2, 3, 4, 5, 6, {1, 2, 3}, {4.5, 5}, 6, {{}, 7}, {8.5, 9});
}
#endif
