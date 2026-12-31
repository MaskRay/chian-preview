// Structured bindings with a pack.
// RUN: env CXXFLAGS=-std=c++26 %S/Inputs/compare.sh %s %t output
#include <cstdio>
#include <tuple>
struct S {
  int a;
  long b;
  char c;
  double d;
};
struct Bits {
  int a : 4, b : 4, c : 8;
};
struct None {};
struct Get {
  template <size_t I> constexpr int get() const { return I * 3; }
};
template <> struct std::tuple_size<Get> : std::integral_constant<size_t, 3> {};
template <size_t I> struct std::tuple_element<I, Get> {
  using type = int;
};
template <class... T> void show(const char *name, T &&...t) {
  std::printf("%s:", name);
  (std::printf(" %g", double(t)), ...);
  std::puts("");
}
template <class T> constexpr auto sum(const T &t) {
  auto &[... x] = t;
  return (0 + ... + x);
}
static_assert(sum(S{1, 2, 3, 4}) == 10 && sum(Get()) == 9 && sum(None()) == 0);
template <class T> void parts(T t) {
  auto &[first, ... middle, last] = t;
  auto [... all] = t;
  show("parts", first, middle..., last, sizeof...(middle), sizeof(all)...);
  show("one", middle...[0], alignof(decltype(all...[1])));
}
template <class T> void change(T &t) {
  auto &[... x, y] = t;
  ((x += 1), ...);
  y = 7;
  [&] { ((x += 1), ...); }();
  [=] mutable { ((x += 100), ...); }();
  [... z = x, &y] { y += (0 + ... + z); }();
  auto &[... after] = t;
  show("changed", +after...);
}
template <class T> void loops() {
  T a[2] = {{1, 2, 3}, {4, 5, 6}};
  for (auto &[... x] : a)
    show("loop", x...);
  for (auto [first, ... x] : a)
    ([&] { show("each", x, first); }(), ...);
}
template <class T> int kept(int n) {
  static auto [k, ... x] = std::tuple(n, n + 1L, T(n + 2));
  ((x += 1), ...);
  return k + int((x + ...));
}
template <int... N> void two() {
  int a[] = {N...};
  auto [... x] = a;
  auto [... y] = std::pair(1, 2);
  show("two", (x * N)..., y...);
}
template <class F, class T> decltype(auto) apply(F f, T &&t) {
  auto &&[... x] = std::forward<T>(t);
  return f(std::forward<decltype(x)>(x)...);
}
int main() {
  S s{1, 2, 3, 4.5};
  Bits b{1, 2, 3};
  std::tuple<int, short, long> t(1, 2, 3);
  show("sum", sum(s), sum(b), sum(std::tuple(1, 2.5)), sum(Get()));
  parts(s), parts(t), parts(Get());
  change(s), change(t);
  loops<int[3]>(), loops<std::tuple<int, int, long>>();
  show("kept", kept<int>(1), kept<int>(1), kept<short>(5));
  two<4, 5, 6>(), two<1>();
  show("apply", apply([](int a, long b, char c, double d) { return a + b + c + d; }, s));
  auto generic = [](auto v) {
    auto [... x] = v;
    return sizeof...(x);
  };
  show("generic", generic(s), generic(b), generic(None()));
}
