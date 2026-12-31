// C++26: constexpr and constinit structured bindings.
// RUN: %S/Inputs/verify.py %s -std=c++26
#include <tuple>
struct B {
  int a, b;
};
struct N {
  int a[2];
  B b;
};
constexpr B make() { return {1, 2}; }
int run();
constexpr auto [a, b] = B{1, 2};
static constexpr auto [c, d] = make();
constexpr N n = {{1, 2}, {3, 4}};
constexpr auto &[e, f] = n;
constexpr int numbers[] = {1, 2};
constexpr auto [g, h] = numbers;
static_assert(a == 1 && b == 2 && c + d == 3 && e[1] == 2 && f.b == 4 && g + h == 3);
constinit auto [i, j] = B{3, 4};
int array[b];
template <int I> struct X {};
X<a> x;
template <class T> constexpr int in(T t) {
  constexpr auto [x, y] = T{5, 6};
  return x + t.a;
}
static_assert(in(B{1, 2}) == 6);
constexpr auto [k, l] = B{3, run()}; // expected-error {{constexpr variable '[k, l]' must be initialized by a constant expression}}
constinit auto [m, o] = B{3, run()}; // expected-error {{variable does not have a constant initializer}}
int function() {
  static constexpr auto [p, q] = B{3, 4};
  static_assert(p == 3);
  constexpr auto [r, s] = B{3, run()}; // expected-error {{constexpr variable '[r, s]' must be initialized by a constant expression}}
  i = 1;
  a = 1; // expected-error {{}}
  return p + r;
}
// What get() returns is no reference to a temporary.
struct Tuple {
  template <std::size_t I> constexpr int get() const { return I + 6; }
};
template <> struct std::tuple_size<const Tuple> : std::integral_constant<size_t, 2> {};
template <std::size_t I> struct std::tuple_element<I, const Tuple> {
  using type = const int;
};
constexpr int constants() {
  constexpr auto [a, b] = Tuple();
  static_assert(b == 7);
  return a + b;
}
static_assert(constants() == 13);
