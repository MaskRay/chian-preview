// Threads, regular expressions and streams of the C++ library.
// RUN: %S/Inputs/compare.sh %s %t output
#include <atomic>
#include <bitset>
#include <complex>
#include <condition_variable>
#include <future>
#include <iostream>
#include <mutex>
#include <regex>
#include <thread>
#include <valarray>
#include <vector>
int main() {
  std::atomic<int> n{0};
  std::mutex m;
  long sum = 0;
  std::vector<std::thread> t;
  for (int i = 0; i != 4; ++i)
    t.emplace_back([&, i] {
      for (int k = 0; k != 1000; ++k) {
        ++n;
        std::lock_guard<std::mutex> g(m);
        sum += i;
      }
    });
  for (auto &x : t)
    x.join();
  std::cout << n << ' ' << sum << '\n';
  std::future<int> f = std::async(std::launch::async, [](int x) { return x * 2; }, 21);
  std::cout << f.get() << '\n';
  std::promise<std::string> p;
  auto pf = p.get_future();
  std::thread([&] { p.set_value("done"); }).join();
  std::cout << pf.get() << '\n';
  std::once_flag o;
  for (int i = 0; i != 3; ++i)
    std::call_once(o, [] { std::cout << "once\n"; });
  std::regex r("([a-z]+)([0-9]+)");
  std::smatch sm;
  std::string s = "foo42 bar7";
  while (std::regex_search(s, sm, r)) {
    std::cout << sm[1] << '-' << sm[2] << '\n';
    s = sm.suffix();
  }
  std::complex<double> c(1, 2);
  c *= c;
  std::cout << c << abs(c) << '\n';
  std::bitset<10> b("1011");
  std::cout << b << b.count() << (b << 2) << '\n';
  std::valarray<int> v{1, 2, 3};
  v = v * 2 + 1;
  std::cout << v.sum() << '\n';
}
