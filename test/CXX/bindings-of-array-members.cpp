// The initializer of structured bindings for an array is evaluated once, and its temporaries live until all are copied.
// RUN: env CXXFLAGS=-std=c++17 %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
struct T {
  int v;
  T(int v) : v(v) { printf("+%d ", v); }
  T(const T &o) : v(o.v) { printf("copy%d ", v); }
  T(T &&o) : v(o.v) { printf("move%d ", v); }
  ~T() { printf("-%d ", v); }
};
struct A {
  T x[2]{1, 2};
};
struct B {
  T x[2][2]{{3, 4}, {5, 6}};
};
using Array = T[2];
A make() { printf("make "); return A(); }
A &get() { printf("get "); static A a; return a; }
auto [global, other] = make().x;
template <class X> void dependent() {
  int i = 0;
  X x;
  const auto [a, b] = x.x[i++];
  printf("%d %d | ", i, b[0].v + a[0].v);
}
int main() {
  printf("%d\n", other.v);
  { auto [a, b] = make().x; printf("| "); }
  { const auto [a, b](get().x); printf("| "); }
  { auto [a, b] = static_cast<A &&>(get()).x; printf("| "); }
  { auto [a, b] = B().x; printf("| "); }
  { auto [a, b] = Array{7, 8}; printf("| "); }
  for (int i = 0; i < 2; ++i) {
    static auto [a, b] = make().x;
    printf("%d\n", a.v);
  }
  if (auto [a, b] = (global.v ? get() : get()).x; a.v)
    [] { auto [c, d] = make().x; printf("%d\n", d.v); }();
  struct D {
    T x[2][2][1]{{{1}, {2}}, {{3}, {4}}};
  };
  dependent<D>();
}
