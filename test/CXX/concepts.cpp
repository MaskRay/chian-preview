// Concepts, requires clauses and expressions, constrained auto and functions with parameters
// of the type auto.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);

template <class T, class U> concept Same = __is_same(T, U);
template <class T> concept Small = sizeof(T) <= 4;
template <class T> concept Tiny = Small<T> && sizeof(T) == 1;
template <class T> concept Class = __is_class(T);
template <class T> concept Either = Class<T> || Tiny<T>;
namespace n {
template <class T> concept Addable = requires(T a, const T &b) {
  a + b;
  { a + b } -> Same<T>;
};
template <class T> concept HasType = requires { typename T::type; };
template <class T> concept Quiet = requires(T t) {
  { t.f() } noexcept;
  requires Class<T>;
};
template <class T, class... A> concept Callable = requires(T t, A... a) { t(a...); };
} // namespace n
struct Num {
  using type = int;
  int v;
  Num operator+(const Num &o) const { return {v + o.v}; }
  int f() noexcept { return v; }
};
struct Loud {
  int f() { return 1; }
};

namespace values {
static_assert(Small<int> && !Small<long> && Tiny<char> && !Tiny<int> && Small<char &>);
static_assert(n::Addable<int> && n::Addable<Num> && !n::Addable<Loud> && !n::Addable<char>);
static_assert(n::HasType<Num> && !n::HasType<int> && n::Quiet<Num> && !n::Quiet<Loud> && !n::Quiet<int>);
template <class T> concept Steps = requires(T t) { ++t; };
static_assert(Steps<int> && Steps<char *> && !Steps<void *> && !Steps<Num> && requires(int i) { ++i; });
template <class... T> constexpr int count = (0 + ... + Small<T>);
static_assert(count<int, long, char, char> == 3);
template <class T> constexpr bool has_x = requires(T t) { t.x; };
static_assert(!has_x<Num> && !has_x<int>);
} // namespace values

namespace functions {
template <class T> int f(T) { return 1; }
template <Small T> int f(T) { return 2; }
template <Tiny T> int f(T) { return 3; }
template <class T> int g(T) requires Class<T> { return 1; }
template <class T> int g(T) requires(!Class<T>) { return 2; }
template <class T> requires Class<T> || Tiny<T> int h(T) { return 1; }
template <class T> requires Class<T> int h(T) { return 2; }
int h(...) { return 3; }
template <Same<int>... T> int all(T... t) { return sizeof...(t); }
int all(...) { return -1; }
template <Same<int> auto N> int value() { return N; }
template <class T> requires requires(T t, int i) {
  { t.f() } -> Same<int>;
  t.v + i;
} int body(T t) { return t.f(); }
template <class T> int late(T a) requires requires(T b) { b + a; } { return a + a; }
// An argument of a concept that makes no sense matters only where the concept uses it.
template <class T, class U> concept IntOr = Same<T, int> || Same<U, int>;
template <class T, class U> requires IntOr<T, typename U::Type> int either(T, U) { return 1; }
template <class T, IntOr<typename T::Type> U> int either(T, U) { return 2; }
int either(...) { return 3; }
template <class T> struct Members {
  template <IntOr<typename T::Type> U> int f(U) { return 1; }
  template <class U> requires IntOr<U, typename T::Type> int g(U) { return 2; }
  static int h() requires IntOr<int, typename T::Type> { return 3; }
  int f(...) { return 4; }
  int g(...) { return 5; }
};
void run() {
  printf("%d %d %d\n", f(1L), f(1), f('a'));
  printf("%d %d\n", g(Num{}), g(1));
  printf("%d %d %d\n", h(Num{}), h('a'), h(1L));
  printf("%d %d %d\n", all(1, 2, 3), all(1, 2L), value<7>());
  printf("%d %d\n", body(Num{4}), late(21));
  Members<int> m;
  printf("%d %d %d ", either(1, 2.0), either(1.0, 2), either(1.0, 2.0));
  printf("%d %d %d %d %d\n", m.f(1), m.f(1.0), m.g(1), m.g(1.0), m.h());
}
} // namespace functions

namespace classes {
template <class T> struct A {
  static constexpr int v = 0;
};
template <Small T> struct A<T> {
  static constexpr int v = 1;
};
template <class T> requires Small<T> && Same<T, int> struct A<T> {
  static constexpr int v = 2;
};
template <class T> requires Class<T> struct A<T *> {
  int f();
};
template <class T> requires Class<T> int A<T *>::f() { return sizeof(T); }
template <Small T> using Alias = T *;
template <Small T> constexpr int var = 5;
template <class T> concept Valid = requires { typename Alias<T>; };
static_assert(A<long>::v == 0 && A<char>::v == 1 && A<int>::v == 2 && Valid<int> && !Valid<long>);

template <class T> struct M {
  T t;
  M(T t) : t(t) {}
  M(int, int) requires Class<T> : t{7} {}
  int g() requires Small<T> { return 1; }
  int g() requires(!Small<T>) { return 2; }
  int k() requires Small<T>;
  int k();
  operator bool() requires Small<T> { return true; }
  int both(auto x) requires Small<T> { return x + 1; }
};
template <class T> int M<T>::k() { return 10; }
template <class T> int M<T>::k() requires Small<T> { return 20; }
template struct M<short>;

// The destructor and the copy are trivial if those of the member are.
template <class T> struct Optional {
  union {
    T t;
  };
  Optional(T x) : t(x) {}
  Optional(const Optional &) requires(__is_trivially_copyable(T)) = default;
  Optional(const Optional &o) : t(o.t) { printf("copy\n"); }
  ~Optional() requires(__is_trivially_destructible(T)) = default;
  ~Optional() { t.~T(), printf("destroy\n"); }
};
struct D {
  int v;
  ~D() { printf("~D %d\n", v); }
};
static_assert(__is_trivially_destructible(Optional<int>) && !__is_trivially_destructible(Optional<D>));
static_assert(__is_trivially_copyable(Optional<int>) && !__is_trivially_copyable(Optional<D>));

template <class T> struct Guide {
  int n;
  Guide(T) requires Small<T> : n(1) {}
  template <class U> requires Class<U> Guide(T, U) : n(2) {}
};
void run() {
  A<Num *> a;
  M<int> m(1);
  M<long> l(1);
  printf("%d %d %d %d %d %d\n", a.f(), m.g(), l.g(), m.k(), l.k(), m ? 1 : 0);
  printf("%d %d %d\n", m.both(4), M<Num>(1, 2).t.v, var<int>);
  Optional<int> i(1), j(i);
  Optional<D> d(D{2}), e(d);
  printf("%d %d %d\n", j.t, Guide(1).n, Guide(1L, Num{}).n);
}
} // namespace classes

namespace abbreviated {
int f(auto x) { return sizeof(x); }
int f(Small auto x, auto... y) { return 100 * sizeof(x) + (0 + ... + y); }
template <class T> T g(T t, const Class auto &c) { return t + c.v; }
Small auto h(int x) { return x + 1; }
struct S {
  static int s(auto *p) { return *p; }
  int m(Same<char> auto) const { return 1; }
  int m(auto) const { return 2; }
};
int declared(auto x);
int declared(auto x) { return x * 2; }
void run() {
  Small auto i = h(1);
  const Class auto &c = Num{9};
  auto lambda = [](Small auto x) { return x; };
  auto clause = []<class T> requires Class<T> (T t) { return t.v; };
  printf("%d %d %d %d\n", f(1L), f(1, 2, 3), g(i, c), S::s(&i));
  printf("%d %d %d %d\n", S().m('a'), S().m(1), declared(3), lambda(3) + clause(c));
  printf("%d %d\n", n::Callable<decltype(lambda), int>, n::Callable<decltype(lambda), long>);
}
} // namespace abbreviated

// The clause ends before the parameters of the lambda.
namespace lambdas {
template <class T> concept Small = sizeof(T) < 8;
void run() {
  auto a = []<class T> requires Small<T> (T t) { return t + 1; };
  auto b = []<class T = char> requires Small<T> () { return int(sizeof(T)); };
  auto c = []<class T> requires Small<T> && (sizeof(T) > 1) (T t) mutable -> int { return t + 2; };
  printf("%d %d %d\n", a(1), b(), c(3));
}
} // namespace lambdas

// Constraints that name members of the class around the template: the symbols have them.
namespace members {
template <class T> struct S {
  using value = T;
  using pointer = value *;
  typedef T old;
  template <Same<value> U> S(U) {}
  template <Same<pointer> U> int f(U) { return 1; }
  template <class U> requires Same<U, value> int g(U) { return 2; }
  template <class U> int h(U) requires Same<U, value> { return 3; }
  template <Same<old> U> int i(U) { return 4; }
  int j(Same<value> auto) { return 5; }
  template <class V> struct Inner {
    using both = T;
    template <Same<both> U> int f(U) { return 6; }
    template <Same<value> U> int g(U) { return 7; }
  };
};
template <class T> struct S<T *> {
  using value = T;
  template <Same<value> U> int f(U) { return 8; }
};
void run() {
  int x = 0;
  S<int> s(1);
  printf("%d %d %d %d %d\n", s.f(&x), s.g(1), s.h(1), s.i(1), s.j(1));
  printf("%d %d %d\n", S<int>::Inner<char>().f(1), S<int>::Inner<char>().g(1), S<int *>().f(1));
}
} // namespace members

// Conversion functions with constraints, and one of them by its name.
namespace conversions {
template <bool c, bool m> struct To;
template <bool c, bool m> struct From {
  template <bool a, bool b> operator To<a, b>() requires m { return {}; }
  template <bool a, bool b> operator To<a, b>() const requires c { return {}; }
  operator int *() const { return nullptr; }
  operator void *() const requires (!m) { return nullptr; }
};
template <bool c, bool m> struct To {
  To() = default;
  To(const To &) = default;
  template <bool a, bool b> To(const From<a, b> &) requires c {}
  template <bool a, bool b> To(From<a, b> &&) requires m {}
};
template <class T, class F> int ways() {
  return __is_constructible(T, const F &) + 2 * __is_convertible(const F &, T) + 4 * __is_constructible(T, F) + 8 * __is_convertible(F, T);
}
template <class T> void row() { printf("%d %d %d %d\n", ways<T, From<0, 0>>(), ways<T, From<0, 1>>(), ways<T, From<1, 0>>(), ways<T, From<1, 1>>()); }
void run() {
  row<To<0, 0>>(), row<To<0, 1>>(), row<To<1, 0>>(), row<To<1, 1>>();
  const From<0, 0> f;
  static_assert(Same<decltype(f.operator int *()), int *> && Same<decltype(f.operator void *()), void *>);
}
} // namespace conversions

// A constraint does not make the constructor better than the guide: their parameters differ.
namespace guides {
template <class T> struct Time {};
template <class T, class Zone = int *> struct Zoned {
  Zoned(const Time<T> &) requires (sizeof(Zone) == 8) {}
  explicit Zoned(Zone);
};
template <class T> Zoned(Time<T>) -> Zoned<T>;
template <class Zone> Zoned(Zone &&) -> Zoned<int, Zone>;
Zoned z{Time<long>{}};
static_assert(Same<decltype(z), Zoned<long>>);
} // namespace guides

// Partial specializations that differ in constraints, with members outside of the class.
namespace partial {
template <class T> struct A { static int f() { return 0; } };
template <Tiny T> struct A<T *> { static int f(); };
template <Tiny T> int A<T *>::f() { return 1; }
template <class T> struct A<T *> { static int f(); };
template <class T> int A<T *>::f() { return 2; }
template <class T> struct B { static int f(); };
template <class T> requires Tiny<T> struct B<T> { static int f(); };
template <class T> requires Tiny<T> int B<T>::f() { return 3; }
template <class T> int B<T>::f() { return 4; }
void run() { printf("%d %d %d %d\n", A<char *>::f(), A<int *>::f(), B<char>::f(), B<int>::f()); }
} // namespace partial

// Definitions outside of the class whose only parameters of a template are "auto".
namespace outside {
template <class T> struct A {
  A(auto);
  void f(int);
  void f(auto);
  void f(Tiny auto);
  template <class U> void f(U *, auto);
  static constexpr auto g(auto... x);
  struct B { void h(auto, T); };
};
template <class T> A<T>::A(auto x) { printf("%d ", int(sizeof(x))); }
template <class T> void A<T>::f(int) { printf("int "); }
template <class T> void A<T>::f(auto) { printf("auto "); }
template <class T> void A<T>::f(Tiny auto) { printf("Tiny "); }
template <class T> template <class U> void A<T>::f(U *, auto) { printf("U * "); }
template <class T> constexpr auto A<T>::g(auto... x) { return sizeof...(x); }
template <class T> void A<T>::B::h(auto, T) { printf("h\n"); }
// The comma in the arguments of the class ends no declarator.
template <class T, int N> struct Two {
  int f(auto);
  template <class U> static int g(U, Tiny auto...);
  int operator()(auto) const;
};
template <class T, int N> int Two<T, N>::f(auto x) { return N + sizeof(x); }
template <class T, int N> template <class U> int Two<T, N>::g(U, Tiny auto... x) { return N + sizeof...(x); }
template <class T, int N> int Two<T, N>::operator()(auto x) const { return N * x; }
void run() { A<int> a(1.5); a.f(1), a.f(1.5), a.f('a'), a.f(&a, 1); static_assert(a.g(1, 2) == 2); A<int>::B().h('a', 1);
  Two<int, 5> t; printf("%d %d %d\n", t.f('a'), t.g(1, 'a', 'b'), t(3)); }
} // namespace outside
// Constraints on the parameters of a class are compared as written, also where its arguments are the same.
namespace same_arguments {
template <class T> concept Small = sizeof(T) <= 2;
template <int N> concept Positive = N > 0;
template <class T, class S, int N, int M> struct A {
  friend int f(A) requires Small<T> && Small<S> { return 1; }
  friend int f(A) requires Small<T> { return 2; }
  friend int g(A) requires Positive<N> { return 1; }
  friend int g(A) requires Positive<N> && Positive<M> { return 2; }
  template <class U> friend int h(A, U) requires Small<T> { return 1; }
  template <class U> friend int h(A, U) requires Small<T> && Small<U> { return 2; }
  template <class U> struct B { static const int value = 0; };
  template <class U> requires Small<T> struct B<U *> { static const int value = 1; };
  template <class U> requires Small<T> && Small<S> struct B<U *> { static const int value = 2; };
  template <class U> static const int v = 0;
  template <class U> requires Small<S> static const int v<U *> = 1;
  template <class U> requires Small<S> && Small<U> static const int v<U *> = 2;
};
template <class T> concept Ambiguous = !requires(T t) { k(t); };
template <class T, class S> struct C {
  friend int k(C) requires Small<T> && Positive<1> { return 1; }
  friend int k(C) requires Small<S> { return 2; }
};
static_assert(Ambiguous<C<char, char>>);
// To compare these declarations does not say whether the class, which is incomplete then, is small.
template <class T> struct D {
  friend int m(D) requires Small<D> && Small<T> { return 1; }
  friend int m(D) requires Small<D> { return 2; }
  friend int o(D) requires Small<T> { return 1; }
  friend int o(D) { return 2; }
};
void run() {
  using X = A<char, char, 3, 3>;
  X x;
  printf("%d %d %d %d %d %d\n", f(x), g(x), h(x, 'a'), h(x, 1), X::B<char *>::value, X::v<char *>);
  printf("%d %d %d %d\n", m(D<char>()), m(D<int>()), o(D<char>()), o(D<int>()));
}
} // namespace same_arguments
int main() {
  functions::run();
  classes::run();
  abbreviated::run();
  lambdas::run();
  members::run();
  conversions::run();
  partial::run();
  outside::run();
  same_arguments::run();
}
