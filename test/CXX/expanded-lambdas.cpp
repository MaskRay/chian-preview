// Lambdas called in an expansion, also in the initializer of a base.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
template <class... T> int sum(T... t) { return (t + ... + 0); }
template <class... T> void lambdas(T... a) {
  printf("%d", sum([&]() { return a; }()...));
  printf(" %d", sum([&]() -> decltype(auto) { return (a); }()...));
  printf(" %d", sum([&]() -> decltype(a) { return a; }()...));
  printf(" %d", sum([&]() noexcept(sizeof(a) > 1) { return a + 1; }()...));
  printf(" %d", sum([&](int x) { return a * x; }(2)...));
  printf(" %d\n", sum([]<class U>(U x) { return x + 1; }(a)...));
}
template <class... B> struct D : B... {
  int n;
  template <class... A> D(A... a) : B(a)..., n(sizeof...(A)) {}
  D(int) : B([] { return 7; }())... { n = -1; }
};
struct A1 {
  int x;
  A1(int v) : x(v) {}
};
struct A2 {
  int y;
  A2(int v) : y(v) {}
};
int main() {
  lambdas(1, 20, 300);
  D<A1, A2> d(4, 5), e(1);
  printf("%d %d %d %d %d %d\n", d.x, d.y, d.n, e.x, e.y, e.n);
}
