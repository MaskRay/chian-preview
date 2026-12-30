// Smart pointers, tuples, variants, functions, times and exceptions of the C++ library.
// RUN: %S/Inputs/compare.sh %s %t output
#include <any>
#include <chrono>
#include <cstdio>
#include <iomanip>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <variant>
struct B {
  virtual ~B() { puts("~B"); }
  virtual int f() const = 0;
};
struct D : B {
  int x;
  D(int x) : x(x) {}
  ~D() { puts("~D"); }
  int f() const override { return x; }
};
struct Point {
  int x, y;
};
struct N : std::enable_shared_from_this<N> {
  std::weak_ptr<N> w;
};
int main() {
  std::unique_ptr<B> u = std::make_unique<D>(4);
  printf("%d\n", u->f());
  u = std::make_unique<D>(5);
  std::shared_ptr<B> s = std::move(u), t = s;
  printf("%d %ld\n", t->f(), s.use_count());
  s.reset();
  t.reset();
  auto n = std::make_shared<N>();
  n->w = n->shared_from_this();
  printf("%ld %d\n", n.use_count(), !n->w.expired());
  std::tuple<int, std::string, double> tp{1, "two", 3.5};
  auto [a, b, c] = tp;
  std::get<0>(tp) = 9;
  printf("%d %s %g %d\n", a, b.c_str(), c, std::get<int>(tp));
  printf("%d\n", std::tie(a, c) < std::make_tuple(1, 4.0));
  printf("%d\n", std::apply([](auto... x) { return int(sizeof...(x)); }, tp));
  std::optional<Point> point;
  point = {1, 2};
  printf("%d\n", point->x + point->y);
  std::optional<std::string> o;
  printf("%d %s\n", o.has_value(), o.value_or("none").c_str());
  o = "some";
  o->append("thing");
  puts(o->c_str());
  try {
    std::optional<int>().value();
  } catch (const std::bad_optional_access &e) {
    puts(e.what());
  }
  std::variant<int, std::string, double> v = 3;
  auto show = [](const auto &x) { std::cout << x << '\n'; };
  std::visit(show, v);
  v = "text";
  std::visit(show, v);
  v = 2.5;
  std::visit(show, v);
  std::cout << v.index() << std::holds_alternative<double>(v) << std::get_if<int>(&v) << '\n';
  std::any an = 5;
  an = std::string("any");
  std::cout << std::any_cast<std::string>(an) << an.has_value() << '\n';
  std::ostringstream os;
  os << std::setw(6) << std::setfill('*') << 42 << std::hex << 255 << std::fixed << std::setprecision(3) << 3.14159
     << std::boolalpha << true;
  std::cout << os.str() << '\n';
  std::istringstream is("12 abc 3.5\nline two");
  int i;
  std::string w;
  double d;
  is >> i >> w >> d;
  std::string line;
  std::getline(is, line);
  std::getline(is, line);
  std::cout << i << w << d << line << '\n';
  std::string_view sv = "string view";
  std::cout << sv.substr(7) << sv.find('v') << '\n';
  try {
    throw std::runtime_error("oops");
  } catch (std::exception &e) {
    std::cout << e.what() << '\n';
  }
  try {
    std::string("x").at(5);
  } catch (std::out_of_range &e) {
    std::cout << e.what() << '\n';
  }
  using namespace std::chrono_literals;
  std::cout << std::chrono::duration_cast<std::chrono::milliseconds>(2s + 30ms).count() << '\n';
}
