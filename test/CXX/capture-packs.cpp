// Captures with an initializer that declare a pack: by value, by reference, moved, empty, of generic lambdas and nested.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
struct Unique {
  int *p;
  explicit Unique(int v) : p(new int(v)) {}
  Unique(Unique &&o) : p(o.p) { o.p = nullptr; }
  ~Unique() {
    if (p)
      printf("delete %d\n", *p);
    delete p;
  }
};
template <class... T> int sums(T... t) {
  auto by_value = [... x = t] { return (x + ... + 0); };
  auto by_reference = [&... x = t](auto... y) { return ((x += y) + ... + 0); };
  auto generic = [... x = t * 2]<class... U>(U... u) mutable {
    ((x += 1), ...);
    return (0 + ... + x) + int(sizeof...(x)) * 100 + int(sizeof...(u)) * 1000;
  };
  const int r = by_reference(t...);
  return by_value() * 1000000 + r + generic(1, 2) + (0 + ... + t);
}
template <class F, class... A> auto bind(F f, A &&...a) {
  return [f, ... a = static_cast<A &&>(a)](auto &&...b) { return f(a..., b...); };
}
template <class... T> auto keep(T &&...t) {
  return [... x = static_cast<T &&>(t), n = sizeof...(T)] {
    auto inner = [&, ... y = x.p] { return (*y + ... + int(n)) + int(sizeof...(x)); };
    return inner();
  };
}
template <int... I> int twice() {
  return ([... j = I, k = I] { return (j * ... * k); }() + ... + 0);
}
int main() {
  printf("%d %d %d\n", sums(), sums(1), sums(1, 2, 3));
  printf("%d\n", bind([](int a, int b, int c) { return a * b - c; }, 6, 7)(2));
  printf("%d\n", bind([](auto &...x) { return int(sizeof...(x)); })());
  printf("%d\n", keep(Unique(3), Unique(4))());
  printf("%d\n", twice<2, 3>());
}
