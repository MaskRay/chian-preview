// Structured bindings through std::tuple_size, std::tuple_element and get.
// RUN: %S/Inputs/compare.sh %s %t output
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
std::tuple<int, std::string> make() { return {7, "seven"}; }
auto [ga, gb] = make();
static auto &[ha, hb] = ga == 7 ? *new P{1, 2} : *new P{3, 4};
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
}
