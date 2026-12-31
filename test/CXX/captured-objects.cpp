// Lambdas with a copy of the object, whose operator is a template or not, and with variable arrays and their bounds.
// RUN: env CXXFLAGS=-std=c++23 %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
template <class T, class U> constexpr bool same = __is_same(T, U);
struct S {
  int s;
  void a() { [*this] { static_assert(same<decltype(this), const S *>); static_assert(same<decltype((s)), const int &>); }(); }
  void b() { [*this]() mutable { static_assert(same<decltype(this), S *>); static_assert(same<decltype((s)), int &>); }(); }
  void c() { [*this](auto) { static_assert(same<decltype(this), const S *>); static_assert(same<decltype((s)), const int &>); }(1); }
  void d() { [*this](auto) mutable { static_assert(same<decltype(this), S *>); static_assert(same<decltype((s)), int &>); }(1); }
  void e() { [this] { static_assert(same<decltype(this), S *>); static_assert(same<decltype((s)), int &>); }(); }
  void f() const { [*this]() mutable { static_assert(same<decltype(this), const S *>);  static_assert(same<decltype((s)), const int &>); }(); }
  void g() { [*this] { [&] { static_assert(same<decltype(this), const S *>); s; }(); }(); }
  void h() { [*this](auto) { [=](auto) mutable { static_assert(same<decltype(this), const S *>); s; }(1); }(1); }
  void i() { [*this](auto) mutable { [this] { static_assert(same<decltype(this), S *>); s = 1; }(); }(1); }
  auto j() { return [*this](auto) { return [this](auto) { static_assert(same<decltype(this), const S *>); return s; }; }; }
  auto k() { return [*this](this auto) { return s; }; }
  // The copy of a copy is not constant.
  int inner() { return [*this] { return [*this]() mutable { return ++s; }() + s; }(); }
  int innermost() { return [*this](auto) { return [=] { return [*this](auto) mutable { return ++s; }(1) + s; }(); }(1); }
  auto l() { return [*this](this auto &&) { static_assert(same<decltype(this), S *>); static_assert(same<decltype((s)), int &>); return s; }; }
  auto sum(S o) { return [*this, o](auto a) { return s + o.s + a.s; }; }
  auto count() { return [*this](auto a) mutable { s += a; return s; }; }
  auto nested() { return [*this](auto a) { return [=](auto b) { return s + a + b; }; }; }
  auto variable() { return [v = s](this auto) { return v; }; }
  constexpr auto constant(S o) { return [*this, o](auto a) { return s + o.s + a.s; }; }
};
constexpr auto constant = S{5}.constant(S{10});
static_assert(constant(S{100}) == 115);
namespace variable_arrays {
template <class T> int byReference(int n) {
  T a[n];
  for (T &t : a) t = 1;
  auto add = [&] {
    int sum = 0;
    for (T &t : a) sum += int(t++);
    return sum + int(sizeof(a));
  };
  const int first = add();
  return first * 1000 + add();
}
int twoBounds(int n, int m) {
  int a[n][m];
  a[n - 1][m - 1] = 23, a[1][0] = 4;
  auto at = [&a](int i, int j) { return a[i][j]; };
  auto row = [&] { return [&] { return int(sizeof(a[0])); }(); };
  return at(n - 1, m - 1) * 100 + at(1, 0) + row();
}
// The bound is the value at the declaration.
int changedBound(int n) {
  typedef int T[n++];
  T a;
  a[0] = n;
  auto f = [&] {
    T b;
    b[0] = a[0] + 1;
    return b[0] * 100 + int(sizeof(b));
  };
  n = 50;
  return f();
}
int boundInLambda(int n) {
  auto f = [n](int m) {
    long a[n * m];
    return [&a] { return int(sizeof(a)); }();
  };
  return f(3);
}
} // namespace variable_arrays
// Each function has its own copy of an array that a lambda indexes.
template <int... I> int indexed(int i) {
  constexpr int list[] = {I...};
  return [&] { return list[i]; }();
}

// Reading a constant needs no capture, unless the expression depends on a parameter of the lambda.
namespace read_constants {
template <int I> struct Value {
  static const int v = I;
};
template <int I> int get() { return I; }
int h(int i) { return i; }
int r(const int &i) { return i; }
#define SIZE(...) (void)printf("%d ", (int)sizeof([&](auto a) { __VA_ARGS__; }))
template <class T> void sizes() {
  constexpr int dim = 2;
  const T num = 3;
  constexpr int list[] = {1, 2};
  int var = 1;
  SIZE(int n[dim]), SIZE(T k = dim), SIZE(h(dim + num)), SIZE(get<dim>()), SIZE(h(list[1])), SIZE(if (var > dim){});
  SIZE(int k = a, m = dim), SIZE(h(Value<dim>::v + a)), SIZE(switch (a) { case dim:; });
  printf("read\n");
  SIZE(h(dim + a)), SIZE(get<dim>() + a), SIZE(r(dim)), SIZE(h(*list)), SIZE(return dim), SIZE(h(list[var]));
  SIZE([&] { return r(dim); }()), SIZE([&](auto b) { return b + dim; }(1));
  SIZE([&] { return dim + var; }()), SIZE([&] { h(dim + num); }()), SIZE(return [=] { return dim + num; }());
  SIZE(return [=](auto b) { return b + dim + num; }(1)), SIZE([&] { return r(dim + num) + r(num); }());
  printf("captured\n");
  auto all = [&](auto a) {
    int own[dim] = {dim, num};
    return [&](auto b) { return r(dim) + own[b] * 10 + list[a] * 100 + h(num) * 1000; }(1);
  };
  printf("%d %d\n", all(1), (int)sizeof([&] { return *list; }));
}
} // namespace read_constants

int main() {
  printf("%d %d\n", indexed<1, 2>(1), indexed<3, 4, 5>(1));
  read_constants::sizes<int>();
  S s{3};
  s.a(), s.b(), s.c(), s.d(), s.e(), s.f(), s.g(), s.h(), s.i();
  printf("%d %d %d\n", s.inner(), s.innermost(), s.s);
  auto count = s.count();
  int first = count(2), second = count(3);
  printf("%d %d %d %d %d\n", s.s, s.j()(1)(2), s.k()(), s.l()(), s.sum(S{4})(S{5}));
  printf("%d %d %d %d\n", s.variable()(), first, second, s.nested()(5)(6));
  using namespace variable_arrays;
  printf("%d %d %d %d %d\n", byReference<int>(5), byReference<double>(3), twoBounds(3, 4), changedBound(3), boundInLambda(2));
}
