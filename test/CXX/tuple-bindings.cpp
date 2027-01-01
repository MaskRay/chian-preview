// Structured bindings through std::tuple_size, std::tuple_element and get.
// RUN: %S/Inputs/compare.sh %s %t output
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t.20 output
#include <map>
#include <string>
#include <tuple>
#include <utility>
extern "C" int printf(const char *, ...);
struct P {
  int a;
  long b;
  template <int I> auto &get() {
    if constexpr (I == 0)
      return a;
    else
      return b;
  }
  template <int I> auto &get() const {
    if constexpr (I == 0)
      return a;
    else
      return b;
  }
};
namespace std {
template <> struct tuple_size<P> {
  static constexpr int value = 2;
};
template <> struct tuple_element<0, P> {
  using type = int;
};
template <> struct tuple_element<1, P> {
  using type = long;
};
} // namespace std
#if __cplusplus >= 202002L
// The index deduces the class of the parameter of get(). An overload for whose class it cannot be is no candidate.
template <class T> struct Index {
  T value;
  constexpr Index(T value) : value(value) {}
};
struct Name {
  constexpr Name(const char (&)[2]) {}
};
struct Indexed {
  template <Index I> int get() const { return 10 + int(I.value); }
};
struct Named {
  template <unsigned long I> int get() const { return 20 + int(I); }
  template <Name N> int get() const { return 0; }
};
namespace std {
template <> struct tuple_size<Indexed> {
  static constexpr int value = 2;
};
template <> struct tuple_size<Named> {
  static constexpr int value = 2;
};
template <size_t I> struct tuple_element<I, Indexed> {
  using type = int;
};
template <size_t I> struct tuple_element<I, Named> {
  using type = int;
};
} // namespace std
#endif
std::tuple<int, std::string> make() { return {7, "seven"}; }
auto [ga, gb] = make();
static auto &[ha, hb] = ga == 7 ? *new P{1, 2} : *new P{3, 4};
// The inline variable in front of them is initialized first.
inline int before = printf("before\n");
static auto [ia, ib] = P{printf("bindings\n"), 2};
// What get() returns by value lives as long as the names.
struct Traced {
  int n;
  Traced(int n) : n(n) { printf("Traced %d\n", n); }
  ~Traced() { printf("~Traced %d\n", n); }
};
template <class T> struct Values {
  int n;
  template <std::size_t I> friend constexpr T get(Values v) { return T(v.n + I); }
};
template <class T> struct std::tuple_size<Values<T>> {
  static constexpr size_t value = 2;
};
template <std::size_t I, class T> struct std::tuple_element<I, Values<T>> {
  using type = T;
};
auto [va, vb] = Values<Traced>{1};
static auto [vc, vd] = Values<int>{3};
const int &second() {
  static auto [ve, vf] = Values<int>{5};
  return vf;
}
int main() {
  std::tuple<int, std::string, double> tp{1, "two", 3.5};
  auto [a, b, c] = tp;
  auto &[x, y, z] = tp;
  x = 5;
  y += "!";
  printf("%d %s %g %d %s\n", a, b.c_str(), c, std::get<0>(tp), std::get<1>(tp).c_str());
  auto &&[m, n] = make();
  printf("%d %s\n", m, n.c_str());
  static_assert(__is_same(decltype(a), int));
  static_assert(__is_same(decltype((a)), int &));
  static_assert(__is_same(decltype(n), std::string));
  P p{8, 9};
  auto [pa, pb] = p;
  auto &[qa, qb] = p;
  qa = 80;
  const auto &[ra, rb] = p;
  printf("%d %ld %d %ld %d\n", pa, pb, p.a, qb, ra);
  static_assert(__is_same(decltype(pb), long));
  int i = 1, j = 2;
  auto [ri, rj] = std::tie(i, j);
  ri = 10;
  static_assert(__is_same(decltype(ri), int &));
  auto f = [ri = ri, &rj] { rj = ri + 1; };
  f();
  printf("%d %d\n", i, j);
  std::map<int, std::string> mp{{1, "a"}, {2, "b"}};
  for (auto &[k, v] : mp)
    printf("%d=%s\n", k, v.c_str());
  if (auto [it, ok] = mp.insert({3, "c"}); ok)
    printf("%d\n", it->first);
  auto [q, r] = std::pair(1, 'x');
  printf("%d %c %d %s %d %ld\n", q, r, ga, gb.c_str(), ha, hb);
  // Elements of an array are no references, members can be.
  int array[] = {1, 2};
  auto [s, t] = array;
  decltype(t) copy = t;
  copy = 50;
  printf("%d\n", t);
  const auto &[u, w] = array;
  static_assert(__is_same(decltype(s), int) && __is_same(decltype((s)), int &) && __is_same(decltype(w), const int));
  struct R { int &a; const int b; } object{i, 1};
  auto &[ma, mb] = object;
  static_assert(__is_same(decltype(ma), int &) && __is_same(decltype(mb), const int));
#if __cplusplus >= 202002L
  auto [da, db] = Indexed();
  auto [na, nb] = Named();
  printf("%d %d %d %d\n", da, db, na, nb);
#endif
  const int &kept = second();
  printf("%d %d %d %d %d\n", va.n, vb.n, vc, vd, kept);
}
