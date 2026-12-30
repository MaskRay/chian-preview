// Names of lambdas and arguments, and the order of their captures: objects of clang can have the same inline functions.
// RUN: env CXXFLAGS=-std=c++20 LAMVILFLAGS=-fnew-frontend %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);

namespace numbers {
template <class L> int size(const L &) { return sizeof(L); }
template <class T> int results(T *x, long *y) {
  auto a = [=](auto i) -> decltype(x[i]) { return x[i]; };
  auto b = [=](auto i) -> long { return x[i] + y[i]; };
  auto c = [=]<class U>(U i) -> U { return y[i]; };
  auto d = [=](auto... i) -> int { return (i + ...) + x[0] + y[0]; };
  return size(a) * 1000 + size(b) * 100 + size(c) * 10 + size(d);
}
template <int> struct Int {};
template <class L, int N> int get(const L &l, Int<N>) { return N; }
template <int... N> inline int folds() {
  int log = 0;
  (get([] { return N; }, Int<N>()), ...);
  (..., get([] { return N; }, Int<N>()));
  log += (get([] { return N; }, Int<N>()) - ... - 1);
  log += (1 - ... - get([](auto) { return N; }, Int<N>()));
  int list[] = {get([] { return N; }, Int<N>())...};
  return log * 10 + list[1];
}
int same(int x) noexcept { return x; }
template <class T> struct Static {
  static inline int x = same(sizeof(T)) + [] { return same(10); }() + [] { return same(200); }();
  template <class> static inline int y = same(1) + [] { return same(20); }() + [] { return same(300); }();
};
int members() { return Static<char>::x + Static<char>::y<int>; }
// Templates of lambdas that differ in the result only, and what they convert to.
inline int pointers() {
  auto l = []<class T>(int) -> T { return sizeof(T); };
  char (*a)(int) = l;
  long (*b)(int) = l;
  unsigned long (*c)(int, char) = [](auto... x) noexcept { return sizeof...(x); };
  return a(0) * 100 + b(0) * 10 + c(1, 2);
}
} // namespace numbers

namespace objects {
struct S {
  int v;
};
template <const S &R> int reference() { return R.v; }
template <const S *P> int pointer() { return P->v; }
template <S V> int both() { return reference<V>() * 10 + pointer<&V>(); }
} // namespace objects

namespace captures {
int get(const int &a, int b) { return a; }
template <class L> void show(const L &l, const void *x, const void *y, const void *z, const void *object) {
  for (unsigned i = 0; i != sizeof(L) / sizeof(void *); ++i) {
    const void *p = reinterpret_cast<const void *const *>(&l)[i];
    printf("%c", p == x ? 'x' : p == y ? 'y' : p == z ? 'z' : p == object ? 't' : '?');
  }
  printf(" ");
}
struct A {
  int m = 1;
  int id(int a) { return a; }
  template <class... P> void f(int *x, int *y, int *z, P... p) {
    const int c = 3;
    auto print = [&](const auto &l) { show(l, &x, &y, &z, this); };
    print([&](auto a) { return x[a] + m + y[a]; });
    print([&](int a) { return x[a] + m + y[a]; });
    print([&](int a) { return [&](auto b) { return x[a] + y[b] + m; }(1); });
    print([&](auto a) {
      int k = x[0];
      if (m)
        return y[a] + k;
      for (int i = z[a]; i < k;)
        ;
      return 0;
    });
    print([&](auto a) { return z[a] + [&] { return x[a], m; }() + y[a]; });
    print([&](auto a) { return z[a] + [x, this] { return x[0] + m; }() + y[a]; });
    print([&](auto a) { return z[a] + [&, k = x[0]] { return k + m + y[a]; }(); });
    print([&](auto a) { return new int[]{x[a], id(y[a])}; });
    show([&](auto a) { return get(c, a) + x[a]; }, &x, &c, nullptr, this);
    const void *q[] = {&p...};
    show([&](auto a) { return (a(p), ...) + x[a]; }, &x, q[0], q[1], this);
    show([&](auto a) { return (..., a(p)) + x[a]; }, &x, q[0], q[1], this);
    show([&](int a) { return (p + ...) + x[a]; }, &x, q[0], q[1], this);
  }
};
} // namespace captures

int main() {
  printf("%d %d\n", numbers::results((int *)0, 0), numbers::folds<1, 2, 3>());
  printf("%d %d %d %d\n", numbers::members(), numbers::pointers(), objects::both<objects::S{4}>(),
         objects::both<objects::S{5}>());
  captures::A().f(0, 0, 0, 1, 2);
}
