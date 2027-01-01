// Arguments between functions that clang and lamvil compile.
// RUN: clang++ -w -c %s -o %t.ref-f.o && clang++ -w -c -DCALLER %s -o %t.ref.o
// RUN: lamvil -w -fno-clang -verify -c %s -o %t.f.o
// RUN: lamvil -w -fno-clang -verify -O2 -stats -c -DCALLER %s -o %t.o 2>&1 | FileCheck %s
// RUN: clang++ %t.ref.o %t.ref-f.o -o %t.ref && %t.ref > %t.expected
// RUN: clang++ %t.ref.o %t.f.o -o %t.out && %t.out | diff %t.expected -
// RUN: clang++ %t.o %t.ref-f.o -o %t.out && %t.out | diff %t.expected -
#include <stdarg.h>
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
struct HighFloat {
  alignas(8) Empty e;
  double d;
};
struct PointerAndDouble {
  void *p;
  double d;
};
struct Aligned {
  alignas(16) long a;
  long b;
};
struct Large {
  long a[3];
};
// The alignment of a typedef has no effect on where the caller puts it.
typedef long AlignedLong __attribute__((aligned(16)));
void onStack(int, int, int, int, int, int, Large l, LowHalf a, int i, HighHalf b, LowHalf c);
void variable(int n, ...);
// In memory on x86-64, although a vector of two floats is in a register.
struct OneDouble {
  double v __attribute__((vector_size(8)));
};
void vectorOfOne(OneDouble a, double b);
// A caller of this function is optimized.
// CHECK-NOT: select:
template <int N> struct Bytes {
  unsigned char c[N];
  void print() {
    unsigned hash = 0;
    for (unsigned char x : c)
      hash = hash * 31 + x;
    printf("%d %x\n", N, hash);
  }
};
void large(Bytes<129> a, int b, Bytes<300> c, Bytes<512> d);
#ifndef CALLER
void onStack(int, int, int, int, int, int, Large l, LowHalf a, int i, HighHalf b, LowHalf c) {
  printf("%ld, %g %d, %d, %ld, %g %d\n", l.a[2], a.f, a.s, i, b.n, c.f, c.s);
}
void variable(int n, ...) {
  va_list l;
  va_start(l, n);
  // Four of the six registers for numbers in the first round. Later ones are on the stack.
  while (n--) {
    auto a = va_arg(l, PointerAndDouble);
    auto b = va_arg(l, HighHalf);
    auto c = va_arg(l, HighFloat);
    auto d = va_arg(l, LowHalf);
    auto e = va_arg(l, Aligned);
    auto f = va_arg(l, AlignedLong);
    auto g = va_arg(l, AlignedLong);
    printf("%ld %g, %ld, %g, %g %d, %ld %ld, %ld %ld\n", (long)a.p, a.d, b.n, c.d, d.f, d.s, e.a, e.b, f, g);
  }
  va_end(l);
}
void vectorOfOne(OneDouble a, double b) { printf("%g %g\n", a.v[0], b); }
void large(Bytes<129> a, int b, Bytes<300> c, Bytes<512> d) {
  a.print();
  printf("%d\n", b);
  c.print();
  d.print();
}
#else
struct AllBytes {
  Bytes<129> a;
  Bytes<300> c;
  Bytes<512> d;
};
int main() {
  AllBytes all;
  for (int i = 0; i != sizeof all; ++i)
    ((unsigned char *)&all)[i] = i * 7 + i / 256;
  large(all.a, 1, all.c, all.d);
  onStack(1, 2, 3, 4, 5, 6, {1, 2, 3}, {4.5, 5}, 6, {{}, 7}, {8.5, 9});
  PointerAndDouble a{(void *)1, 2.5};
  HighHalf b{{}, 3};
  HighFloat c{{}, 4.5};
  LowHalf d{5.5, 6};
  Aligned e{7, 8};
  variable(3, a, b, c, d, e, 9L, 10L, a, b, c, d, e, 11L, 12L, a, b, c, d, e, 13L, 14L);
  vectorOfOne({{1.5}}, 2.5);
}
#endif
