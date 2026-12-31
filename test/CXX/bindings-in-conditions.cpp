// Structured bindings as conditions, and those for prvalues, which are no references.
// RUN: env CXXFLAGS=-std=c++26 %S/Inputs/compare.sh %s %t output
#include <cstdio>
#include <tuple>
#include <utility>
struct Log {
  const char *n;
  int v = 0;
  Log(const char *n, int v = 0) : n(n), v(v) { printf("+%s%d ", n, v); }
  Log(const Log &o) : n(o.n), v(o.v) { printf("c%s%d ", n, v); }
  Log(Log &&o) : n(o.n), v(o.v) { printf("m%s%d ", n, v); }
  ~Log() { printf("-%s%d ", n, v); }
};
struct T {
  int n;
  explicit operator bool() const {
    printf("bool%d ", n);
    return n > 0;
  }
  template <size_t I> Log get() const {
    printf("get%zu ", I);
    return Log("e", n * 10 + int(I));
  }
  ~T() { printf("~T%d ", n); }
};
struct R {
  int n;
  int v[2] = {5, 6};
  operator int() const {
    printf("int%d ", n);
    return n;
  }
  template <size_t I> int &get() {
    printf("get%zu ", I);
    return v[I];
  }
};
template <> struct std::tuple_size<T> : std::integral_constant<size_t, 2> {};
template <size_t I> struct std::tuple_element<I, T> {
  using type = Log;
};
template <> struct std::tuple_size<R> : std::integral_constant<size_t, 2> {};
template <size_t I> struct std::tuple_element<I, R> {
  using type = int;
};
struct P {
  int a, b;
  constexpr explicit operator bool() const { return a < b; }
};
struct Yes {
  int a, b;
  constexpr operator bool() const { return true; }
};
enum class E { x, y };
struct Sc {
  int k;
  operator E() const { return E(k); }
};
template <class X> int cond(X x) {
  if (auto [... q] = x)
    return (q + ... + 0);
  else
    return -(q + ... + 0);
}
template <class X> constexpr int ce() {
  if constexpr (constexpr auto [a, b] = X{1, 2})
    return a + b;
  else
    return a - b;
}
constexpr int loop(int n) {
  int m = 1;
  while (auto [lo, hi] = P{1, n}) {
    m *= hi;
    if (--n > 100)
      continue;
  }
  for (int i = 0; auto [lo, hi] = P{i, 3}; ++i)
    m += lo;
  return m;
}
static_assert(loop(4) == 27);
int sw(int k) {
  switch (auto [a, b] = R{k}; k) { default:; }
  switch (auto &&[a, b] = R{k}) {
  case 1:
    return a;
  case 2:
    return b;
  default:
    return 0;
  }
}
int es(int k) {
  switch (auto [v] = Sc{k}) {
  case E::x:
    return v + 10;
  case E::y:
    return v + 20;
  }
  return 0;
}
template <class X> void stat() {
  static auto [a, b] = X{3};
  printf("%d %d\n", a.v, b.v);
}
int main() {
  for (int i : {0, 1}) {
    if (auto [a, b] = T{i})
      printf("then%d ", a.v);
    else
      printf("else%d ", b.v);
    puts("");
  }
  {
    auto [a, b] = T{2};
    a.v++;
    auto l = [=] { return a.v + b.v; };
    printf("| %d ", l());
    auto &x = a;
    puts(&x == &a ? "same" : "other");
  }
  puts("");
  int n = 2;
  while (auto [a, b] = T{n}) {
    if (n-- == 2)
      continue;
    printf("body%d ", b.v);
  }
  puts("");
  for (int i = 2; auto &&[a, b] = T{i}; i--)
    printf("for%d ", a.v);
  puts("");
  printf("%d %d %d\n", sw(1), sw(2), sw(3));
  printf("%d %d\n", es(0), es(1));
  printf("%d %d\n", cond(P{1, 2}), cond(P{2, 1}));
  printf("%d %d\n", ce<P>(), ce<Yes>());
  stat<T>();
  stat<T>();
  if (Log k("i"); auto [a, b]{P{1, 5}})
    printf("%d ", a + b);
  puts("");
  do {
    if (auto [a, b] = T{4})
      break;
  } while (0);
  puts("");
  int arr[2] = {1, 2};
  if (auto &[a, b] = arr)
    printf("%d\n", b);
  [&] {
    if (auto [a, b] = T{5})
      return;
  }();
  puts("");
}
