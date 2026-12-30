// Algorithms and numbers of the C++ library.
// RUN: %S/Inputs/compare.sh %s %t output
#include <algorithm>
#include <array>
#include <cstdio>
#include <functional>
#include <iterator>
#include <numeric>
#include <random>
#include <string>
#include <vector>
struct P {
  int a;
  std::string b;
  bool operator<(const P &o) const { return a < o.a; }
};
int main() {
  std::vector<int> v(1000);
  std::iota(v.begin(), v.end(), 0);
  std::mt19937 g(42);
  std::shuffle(v.begin(), v.end(), g);
  printf("%d %d %d\n", v[0], v[1], v[999]);
  std::sort(v.begin(), v.end(), std::greater<>());
  printf("%d %d\n", v[0], std::is_sorted(v.rbegin(), v.rend()));
  std::nth_element(v.begin(), v.begin() + 10, v.end());
  printf("%d %d\n", v[10], std::accumulate(v.begin(), v.end(), 0));
  std::vector<P> p{{3, "c"}, {1, "a"}, {2, "b"}, {1, "z"}};
  std::stable_sort(p.begin(), p.end());
  for (auto &x : p)
    printf("%d%s ", x.a, x.b.c_str());
  puts("");
  v.erase(std::remove_if(v.begin(), v.end(), [](int x) { return x % 7; }), v.end());
  printf("%zu %td\n", v.size(), std::count_if(v.begin(), v.end(), [](int x) { return x > 500; }));
  std::array<int, 6> a{4, 2, 6, 1, 3, 5};
  do {
  } while (std::next_permutation(a.begin(), a.end()) && a[0] < 5);
  for (int x : a)
    printf("%d", x);
  puts("");
  std::vector<int> o;
  std::transform(a.begin(), a.end(), std::back_inserter(o), [](int x) { return x * x; });
  std::partial_sum(o.begin(), o.end(), o.begin());
  printf("%d %d\n", o.back(), *std::max_element(a.begin(), a.end()));
  std::make_heap(o.begin(), o.end());
  std::pop_heap(o.begin(), o.end());
  printf("%d %d\n", o.back(), std::binary_search(a.begin(), a.end(), 3));
  std::function<int(int)> f = [&](int n) { return n < 2 ? n : f(n - 1) + f(n - 2); };
  auto h = std::bind(std::plus<int>(), std::placeholders::_1, 10);
  printf("%d %d\n", f(15), h(5));
  std::string s = "hello world";
  std::reverse(s.begin(), s.end());
  std::replace(s.begin(), s.end(), 'l', 'L');
  auto it = std::unique(s.begin(), s.end());
  s.erase(it, s.end());
  puts(s.c_str());
  std::uniform_int_distribution<int> u(1, 6);
  std::normal_distribution<> nd;
  double t = 0;
  int k = 0;
  for (int i = 0; i != 100; ++i)
    k += u(g), t += nd(g);
  printf("%d %.6f\n", k, t);
}
