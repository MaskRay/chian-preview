// Calls with the attribute musttail need no stack, also in functions that are inlined
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t output
#include <cstdio>
#define TAIL [[clang::musttail]]
struct S {
  long a, b;
};
struct D {
  double a;
  int b;
};
struct V {
  virtual int odd(int n);
  virtual int even(int n);
  int k = 0;
};
int V::odd(int n) {
  if (!n)
    return 0;
  TAIL return even(n - 1);
}
int V::even(int n) {
  if (!n)
    return 1 + k;
  TAIL return odd(n - 1);
}
int even(int);
int odd(int n) {
  if (!n)
    return 0;
  TAIL return even(n - 1);
}
int even(int n) {
  if (!n)
    return 1;
  TAIL return odd(n - 1);
}
// Inlined into others.
static int wrap(int n) { TAIL return even(n); }
int two(int n) { return wrap(n) + wrap(n + 1) * 2; }
S s(S x, int n) {
  if (!n)
    return x;
  TAIL return s({x.b, x.a + 1}, n - 1);
}
D d(D x, int n) {
  if (!n)
    return x;
  TAIL return d({x.a + 0.5, x.b + 1}, n - 1);
}
void v(int &r, int n) {
  if (!n) {
    r = 7;
    return;
  }
  TAIL return v(r, n - 1);
}
int &ref(int &r, int n) {
  if (!n)
    return r;
  TAIL return ref(r, n - 1);
}
bool b(bool x, int n) {
  if (!n)
    return x;
  TAIL return b(!x, n - 1);
}
short sh(short x, int n) {
  if (!n)
    return x;
  TAIL return sh(x - 1, n - 1);
}
float f(float x, double y, int n) {
  if (!n)
    return x + y;
  TAIL return f(y, x, n - 1);
}
int vla(int n) {
  if (n < 2)
    return n;
  int a[n % 7 + 1];
  a[n % 7] = n;
  TAIL return vla(a[n % 7] - 2);
}
using Op = int (*)(const unsigned char *, int, int *);
int add(const unsigned char *, int, int *), jnz(const unsigned char *, int, int *),
    stop(const unsigned char *, int, int *);
constexpr Op ops[] = {add, jnz, stop};
int add(const unsigned char *p, int a, int *r) {
  a += p[1];
  TAIL return ops[p[2]](p + 2, a, r);
}
int jnz(const unsigned char *p, int a, int *r) {
  p = --*r ? p - p[1] : p + 2;
  TAIL return ops[*p](p, a, r);
}
int stop(const unsigned char *, int a, int *) { return a; }
int five(int a, int b, int c, int e, int g, int h) {
  if (a <= 0)
    return b * 10000 + c * 1000 + e * 100 + g * 10 + h;
  TAIL return five(a - 1, c, e, g, h, b);
}
int (V::*pmf)(int) = &V::odd;
struct W : V {
  int go(int);
  int (W::*p)(int);
};
int W::go(int n) {
  if (!n)
    return 42;
  p = &W::go;
  TAIL return (this->*p)(n - 1);
}
int ne(int n) noexcept {
  if (!n)
    return 3;
  TAIL return ne(n - 1);
}
int c() {
  int n = 0;
  {
    S x{1, 2};
    n += x.a;
  }
  auto l = []() { return 12; };
  TAIL return (+l)();
}
template <class X> X t(X x, int n) {
  if (!n)
    return x;
  TAIL return t(X(x + 1), n - 1);
}
// Results in memory.
struct Big {
  long a[5];
};
struct Copied {
  int x = 0;
  Copied() = default;
  Copied(const Copied &o) : x(o.x + 1) {}
};
Big big(int n, long x) {
  if (!n)
    return {{x, 1, 2, 3, x}};
  TAIL return big(n - 1, x + 1);
}
Copied copied(int n) {
  if (!n)
    return Copied();
  TAIL return copied(n - 1);
}
struct T {
  long k;
  Big m(int n) {
    if (!n)
      return big(3, k);
    TAIL return m(n - 1);
  }
};
int main() {
  const int M = 3000000;
  V o;
  o.k = 4;
  printf("%d %d %d\n", even(M), o.even(M), two(M));
  S x = s({1, 2}, M);
  D y = d({1, 2}, M);
  printf("%ld %ld %g %d\n", x.a, x.b, y.a, y.b);
  int r = 0;
  v(r, M);
  ref(r, M)++;
  printf("%d %d %d %g %d\n", r, b(true, M + 1), sh(5, M), f(1, 2, M), vla(M + 1));
  const unsigned char code[] = {0, 3, 1, 2, 2};
  int count = M;
  printf("%d %d %d\n", add(code, 0, &count), five(M, 1, 2, 3, 4, 5), ne(M));
  W w;
  printf("%d %d %g %d\n", w.go(M), c(), t(1.5, M), t<char>(1, 20));
  printf("%ld %d %ld\n", big(M, 1).a[4], copied(M).x, T{9}.m(M).a[0]);
}
