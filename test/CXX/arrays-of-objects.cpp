// Copies and assignments of arrays of objects, also of more than one dimension, and variable arrays of them.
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
namespace variable_arrays {
int alive = 0, made = 0, limit = 1000;
struct Loud {
  int i;
  Loud(int from = 10) : i(from + made++) {
    if (made > limit) throw 1;
    ++alive;
  }
  ~Loud() {
    printf("~%d ", i);
    --alive;
  }
};
struct OnlyDestroyed {
  int i;
  ~OnlyDestroyed() { printf("-%d ", i); }
};
struct OnlyMade {
  int i = made++;
};
int bounds(int n, int m) {
  Loud a[n][m], b[2][n], c[n][2];
  return a[n - 1][m - 1].i * 10000 + b[1][n - 1].i * 100 + c[n - 1][1].i + alive;
}
int parts(int n) {
  OnlyDestroyed a[n];
  OnlyMade b[n];
  for (int i = 0; i < n; ++i) a[i].i = i;
  return b[n - 1].i - b[0].i;
}
int leaves(int n) {
  int sum = 0;
  for (int i = 0; i < n; ++i) {
    Loud a[i];
    if (i == 1) continue;
    if (i == 3) break;
    for (Loud &x : a) sum += x.i;
  }
  return sum;
}
int throws(int n, int at) {
  made = 0, limit = at;
  try {
    Loud a[n];
    Loud b[n];
    throw 2;
  } catch (int i) {
    return i * 10 + alive;
  }
}
template <class T> int captured(int n) {
  T a[n];
  return [&] { return a[n - 1].i; }();
}
void run() {
  printf("%d\n", bounds(2, 3)), printf("%d\n", parts(3)), printf("%d\n", leaves(5));
  printf("%d\n", throws(3, 2)), printf("%d\n", throws(3, 5)), printf("%d\n", throws(2, 5));
  printf("%d\n", captured<Loud>(1));
}
} // namespace variable_arrays
// Arrays of arrays: the number in front of them is that of the innermost elements, and "delete" is "delete[]".
namespace nested {
struct Counted {
  static int live;
  Counted() { ++live; }
  ~Counted() { --live; }
};
int Counted::live;
typedef Counted Pair[2];
template <class T> void destroy(T *p) { delete p; }
unsigned long stored(void *p) { return static_cast<unsigned long *>(p)[-1]; }
void run(int n) {
  Pair *a = new Pair[3], *b = new Pair[n];
  Counted *c = new Pair;
  Counted(*d)[3][2] = new Counted[n][3][2];
  printf("%lu %lu %lu %lu %d\n", stored(a), stored(b), stored(c), stored(d), Counted::live);
  delete a;
  printf("%d\n", Counted::live);
  destroy(b);
  printf("%d\n", Counted::live);
  delete[] c;
  delete[] d;
  printf("%d\n", Counted::live);
}
} // namespace nested
int main() {
  nested::run(4);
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
  variable_arrays::run();
}
