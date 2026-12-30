// Copies and assignments of arrays of objects, also of more than one dimension.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
struct A {
  int v;
  A(int v = 0) : v(v) {}
  A(const A &a) : v(a.v + 1) {}
  A &operator=(const A &a) {
    v = a.v + 10;
    return *this;
  }
  A &operator=(A &&a) {
    v = a.v + 100;
    a.v = -1;
    return *this;
  }
  A(A &&a) : v(a.v + 1000) { a.v = -2; }
  ~A() {}
};
struct P {
  int x;
  P() : x(3) {}
};
struct S {
  A a[3];
  int n;
  A b[2][2];
  P p[2];
  const char *s[2];
};
struct T {
  S s[2];
  T &operator=(const T &) = default;
};
constexpr int sum() {
  struct C {
    int v;
    constexpr C(int v = 1) : v(v) {}
    constexpr C(const C &c) : v(c.v * 2) {}
  };
  struct D {
    C c[2][3];
    int n = 1;
  } d;
  D e = d;
  int r = 0;
  for (auto &x : e.c)
    for (auto &y : x)
      r += y.v;
  return r;
}
static_assert(sum() == 12);
void show(const S &s) {
  printf("%d %d %d | %d | %d %d %d %d | %d\n", s.a[0].v, s.a[1].v, s.a[2].v, s.n, s.b[0][0].v, s.b[0][1].v, s.b[1][0].v,
         s.b[1][1].v, s.p[1].x);
}
int main() {
  S x = {{1, 2, 3}, 4, {{5, 6}, {7, 8}}, {}, {"a", "b"}}, y;
  y.n = 0;
  show(y);
  y = x;
  show(y);
  S z = y;
  show(z);
  z = static_cast<S &&>(y);
  show(z);
  show(y);
  S w = static_cast<S &&>(z);
  show(w);
  show(z);
  T t, u;
  u.s[1] = x;
  t = u;
  show(t.s[1]);
  auto l = [x] { show(x); };
  l();
  auto m = l;
  m();
  A arr[2][2] = {{1, 2}, {3, 4}};
  auto [p, q] = arr;
  printf("%d %d\n", p[1].v, q[0].v);
  printf("%s\n", w.s[1]);
}
