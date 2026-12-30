// Lambdas with a copy of the object, whose operator is a template or not.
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
  auto l() { return [*this](this auto &&) { static_assert(same<decltype(this), S *>); static_assert(same<decltype((s)), int &>); return s; }; }
  auto sum(S o) { return [*this, o](auto a) { return s + o.s + a.s; }; }
  auto count() { return [*this](auto a) mutable { s += a; return s; }; }
  auto nested() { return [*this](auto a) { return [=](auto b) { return s + a + b; }; }; }
  auto variable() { return [v = s](this auto) { return v; }; }
  constexpr auto constant(S o) { return [*this, o](auto a) { return s + o.s + a.s; }; }
};
constexpr auto constant = S{5}.constant(S{10});
static_assert(constant(S{100}) == 115);
int main() {
  S s{3};
  s.a(), s.b(), s.c(), s.d(), s.e(), s.f(), s.g(), s.h(), s.i();
  auto count = s.count();
  int first = count(2), second = count(3);
  printf("%d %d %d %d %d\n", s.s, s.j()(1)(2), s.k()(), s.l()(), s.sum(S{4})(S{5}));
  printf("%d %d %d %d\n", s.variable()(), first, second, s.nested()(5)(6));
}
