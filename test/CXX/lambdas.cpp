// Lambda expressions: captures, their order and lifetime, conversions, names.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
struct T { int i; T(int i) : i(i) { printf("T%d ", i); } T(const T &o) : i(o.i) { printf("copy%d ", i); } T(T &&o) : i(o.i) { o.i = -1; printf("move%d ", i); } ~T() { printf("~T%d ", i); } };
int global = 1; static int apply(int (*f)(int), int i) { return f(i); } auto at_file = [](int i) { return i + global; }; int (*pointer)(int) = nullptr;
void captures() {
  pointer = +[](int i) -> decltype(i) { return i * 2; };
  int a = 1, b = 2; double c = 3; T t(4); const int k = 5; static int s = 6; int array[3] = {7, 8, 9}; int &r = a; const int constants[2] = {1, 2};
  auto none = [] { return global + s + k; }; auto copy = [=] { return a + b + c + r; }; auto ref = [&] { a += 10, r += 100; return b++ + k; }; auto mixed = [=, &b] { return b += a; }; auto other = [&, a] { return b += a + c; };
  a = 50; printf("%d %g %d %d %d %d %d\n", none(), copy(), ref(), a, b, other(), mixed()); printf("%zu %zu %zu %zu %zu\n", sizeof(none), sizeof(copy), sizeof(ref), sizeof(mixed), sizeof(other));
  auto counter = [n = 0, step = 2L]() mutable { return n += step; }; counter(); auto twice = counter; counter(); printf("%d %d\n", counter(), twice()); auto held = [t, u = T(8), &x = t.i, array] { return t.i + u.i + ++x + array[2]; }; auto moved = static_cast<decltype(held) &&>(held); printf("%d %d %zu\n", moved(), t.i, sizeof(moved));
  auto address = [=] { return *&k + (&k != nullptr) + constants[1]; }; auto odd = [&](bool c) { const int &x = c ? k : b; return x; }; printf("%d %d %zu\n", address(), odd(true), sizeof(odd)); struct Two { int p; T q; }; auto [p, q] = Two{1, 2}; printf("%d\n", [&] { ++p; return p + q.i; }() + [=] { return p; }());
}
struct S {
  int m = 3; T t{9}; int value = [this] { return m * 2; }();
  int get(int i) { auto f = [=] { return m + i; }; auto g = [this, i] { m += i; return other(m); }; auto h = [*this, i]() mutable { m = 100; return m + i + t.i; }; auto n = [&] { return [&] { return [=] { return m + this->m + i; }(); }(); }; return f() + g() + h() + n(); }
  int other(int i) const { return [&] { return S::m + i; }(); } static int constant() { return [] { return sizeof(m); }(); }
};
void nesting() {
  int a = 1; T t(2); const int k = 3; auto f = [=]() mutable { a += 1; auto g = [&] { a += 10; auto h = [a, &t = t] { return a + t.i + k; }; return h(); }; return g() + a; }; printf("%d %d %d\n", f(), f(), a);
  auto outer = [&](int x) { return [=](int y) { return [=, &a](int z) { return a * 1000 + x * 100 + y * 10 + z; }; }; }; printf("%d\n", outer(2)(3)(4)); auto by = [t] { return [&] { return &t; }(); }; printf("%d\n", by()->i);
}
T make(int i) { return [i] { T t(i); return t; }(); } int &reference(int &i) { return [&]() -> int & { return i; }(); } void take(T t, const T &u, int n) { printf("take%d,%d,%d ", t.i, u.i, n); }
void conversions() {
  printf("%d %d %d\n", apply([](int i) { return i + 1; }, 2), pointer(4), at_file(5)); void (*f)(T, const T &, int) = [](T t, const T &u, int n) { take(static_cast<T &&>(t), u, n); }; f(T(1), T(2), 3); printf("\n"); T (*g)(int) = [](int i) { return T(i); }; printf("%d\n", g(7).i); int n = 1; reference(n) = 4; printf("%d %d\n", n, make(5).i);
  struct Big { long a[4]; }; Big (*big)(Big, char) = [](Big b, char c) { b.a[1] += c; return b; }; Big four = {{1, 2, 3, 4}}; printf("%ld\n", big(four, 5).a[1]); auto e = [](int i) noexcept { return i; }; static_assert(noexcept(e(1))); bool set = [] {}; auto v = [](const char *s, ...) { return 0.5; }; printf("%g %d\n", v("", 1), set); [](int i = 6, T t = 7) { printf("%d %d\n", i, t.i); }();
}
void throwing() { try { T a(1), b(2); [a, b, c = T(3), d = (throw 1, 4)] {}; } catch (int) { printf("caught\n"); } try { auto f = [t = T(4)](int i) { if (i) throw t; }; f(0), f(1); } catch (T &t) { printf("caught%d\n", t.i); } auto stop = [](int i) { try { if (i) throw i; return 1; } catch (int e) { return e; } }; printf("%d %d\n", stop(0), stop(3)); }
inline int shared(int i) { static auto count = [n = 0]() mutable { return ++n; }; auto f = [](int i) { return i + 1; }; auto g = [&i] { static int calls = 0; return i + ++calls; }; auto h = [](int i) { struct Local { int f() { return [] { return 2; }(); } }; return Local().f() + i; }; auto k = [=] { return i; }; return f(i) + g() + h(i) + k() + count(); }
struct Inline { static int f(int i) { return [&](long, ...) { return [i] { return i; }(); }(1); } auto g() { return [this](Inline *) { return this; }; } void h(int = [] { return 1; }()) { [] {}(); [] { printf("h\n"); }(); } int d = [] { return 5; }(); Inline() { d += [] { return 6; }(); } }; struct Overloaded : decltype(at_file) { using B = decltype(at_file); using B::operator(); int operator()(const char *s) { return s[0]; } };
// What needs no capture: unevaluated members, static functions among overloads, references to global objects.
struct Free {
  int m = 3;
  int size = [] { return (int)sizeof(m) + decltype(m)(); }();
  static int f() { return 1; }
  int f(int i) { return m + i; }
  void run() {
    auto a = [] { return sizeof(m) + sizeof(f(1)) + f(); };
    auto b = [=] { return sizeof(m) + f(); };
    auto c = [=] { return f(1) + [&] { return f(2); }(); };
    printf("%d %d %d %d %zu %zu %zu\n", size, (int)a(), (int)b(), c(), sizeof(a), sizeof(b), sizeof(c));
  }
};
template <class T> int *refer() {
  T r = global;
  auto l = [] { return &r; };
  struct A { static int *f() { return &r; } };
  return l() == A::f() ? l() : nullptr;
}
// Defaults see the names around their lambda, function or class, also when these are gone or hidden.
template <class T> int later() { const int n = 9; static int k = 30; T t{}; return n * 10000 + t.id * 100 + t.kk; }
int defaults() {
  const int n = 3; static int k = 2; enum { e = 6 }; struct Tag { int q = e; char c[5]; }; constexpr int a[] = {7, 8}; const int &r = k;
  struct A { int id = n, kk = k++, q = r; Tag t; struct In { int z = n + e; } in; int f(int i = a[1], int j = n) { return i + j + in.z; } static int g() noexcept(n == 3) { return e; } };
  auto l = [](int i = n, int z = sizeof(Tag), int q = a[1]) { return i * 1000 + z * 10 + q; }; auto g = [](auto x, int i = n) { return x + i; }; int block(int = sizeof(Tag) - n);
  { const int n = 8, m = n; struct Tag {}; { A b{}; printf("%d %d %d %d %d %d %d %d ", l(), g(1), b.id, b.t.q, b.q, A().f(), A::g() + noexcept(A::g()), block()); } printf("%d ", m); }
  return later<A>() + n;
}
int block(int i) { return i; }
// Constant pointers and members of bases need no capture.
struct Base { int a; const char *s; }; struct Constant : Base { int b; constexpr Constant(int i, const char *s) : Base{i, s}, b(i + 1) {} };
int numbers[3] = {1, 2, 3}; constexpr const char *file = "file"; int increment(int i) { return i + 1; }
void constants() {
  constexpr const char *p = "abc", *q = p + 1, *f = file; constexpr int *r = &numbers[1]; constexpr int (*fn)(int) = increment; constexpr Constant m(4, "xyz"); constexpr const char *none = nullptr;
  struct Local { static void run() { constexpr const char *z = p; printf("%s %s %s %s %d %d %d %d %s %d\n", p, q, f, z, *r, fn(1), m.a, m.b, m.s, none == nullptr); } }; Local::run();
  auto l = [] { printf("%s %c %d %d %s\n", q, p[2], r[1], m.a + m.b, m.s + 1); return p; }; auto k = [=] { return &p; }; auto n = [](auto x) { return x + m.a + *q; };
  printf("%s %d %d %d %d\n", l(), (int)sizeof(l), (int)sizeof(k), n(1), l() == p);
}
// 32 levels, each of which would take two or four times as long as the one in it.
#define NEST1(x) [&] { return 1 + x; }()
#define NEST2(x) NEST1(NEST1(x))
#define NEST4(x) NEST2(NEST2(x))
#define LOCAL1(x) [] { struct A { struct B { int get() { return 1 + x; } }; }; return A::B().get(); }()
#define LOCAL2(x) LOCAL1(LOCAL1(x))
#define LOCAL4(x) LOCAL2(LOCAL2(x))
#define THIRTY_TWO(X, x) X(X(X(X(X(X(X(X(x))))))))
int nested(int i) { return THIRTY_TWO(NEST4, i) + THIRTY_TWO(LOCAL4, 0); }
#if __cplusplus >= 201703L
// The conversion to a pointer has the exception specification of the lambda, also a dependent one.
template <bool N> struct Holds { int (*plain)(int) noexcept(N) = nullptr; int (*generic)(int) noexcept(N) = nullptr; Holds() { plain = [](int i) noexcept(N) { return i + 1; }; generic = [](auto i) noexcept(N) { return i + 2; }; static_assert(noexcept(plain(0)) == N); } };
void specified() { Holds<true> t; Holds<false> f; printf("%d %d %d %d\n", t.plain(1), t.generic(1), f.plain(1), f.generic(1)); }
#else
void specified() {}
#endif
// The type of a captured binding does not need the object that the binding is a part of.
struct Triple { int a, b; long c; };
void bindings() {
  Triple t{1, 2, 3};
  auto [a, b, c] = t;
  auto &[d, e, f] = t;
  auto copied = [=]() -> decltype(auto) { return b; };
  auto named = [a]() -> decltype(auto) { return a; };
  auto variable = [=] { decltype(auto) x = e; return x; };
  auto referred = [&]() -> decltype(auto) { return d; };
  printf("%d %d %d %d\n", int(sizeof copied), int(sizeof named), int(sizeof variable), int(sizeof referred));
  printf("%d %d %d %d\n", copied(), named(), variable(), referred());
}
int main() {
  bindings();
  specified();
  printf("%d\n", nested(5)); constants(); printf("%d\n", defaults()); Free().run(); printf("%d\n", refer<int &>() == &global);
  captures(); { S s; printf("%d %d %d\n", s.get(1), s.value, S::constant()); } nesting(); conversions(); throwing(); printf("%d %d\n", shared(1), shared(2)); Inline i; i.h(); printf("%d %d %d\n", Inline::f(3), i.g()(0) == &i, i.d); Overloaded o{at_file}; printf("%d %d\n", o(1), o("a"));
}
