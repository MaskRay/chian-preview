// The arguments of a class template from an initializer.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
#include <initializer_list>

namespace kinds {
template <class A, class B> struct Pair {
  A a;
  B b;
  Pair(const A &a, const B &b) : a(a), b(b) {}
  template <class C> explicit Pair(C *p) : a(*p), b(0) {}
};
template <class A, class B> Pair(A, B) -> Pair<A, B>;
template <class T, class Alloc = int> struct Vec {
  typedef T value_type;
  typedef unsigned long size_type;
  using Self = Vec;
  T d[8];
  int n = 0;
  Vec() {}
  explicit Vec(size_type c) : n(c) {}
  Vec(size_type c, const value_type &v, const Alloc &a = Alloc()) {
    for (; n < (int)c; ++n)
      d[n] = v;
  }
  Vec(std::initializer_list<value_type> l) {
    for (auto &x : l)
      d[n++] = x;
  }
  Vec(const Vec &o) : n(o.n) {
    for (int i = 0; i < n; ++i)
      d[i] = o.d[i];
  }
  template <class I, class = decltype(*I())> Vec(I b, I e) {
    for (; b != e; ++b)
      d[n++] = *b;
  }
  T sum() {
    T s = 0;
    for (int i = 0; i < n; ++i)
      s += d[i];
    return s;
  }
};
template <class T> struct RR {
  using type = T;
};
template <class T> struct RR<T &> {
  using type = T;
};
template <class I, class = decltype(*I())> Vec(I, I) -> Vec<typename RR<decltype(*I())>::type>;
template <class T> struct Box {
  T v;
  Box(T v) : v(v) {}
};
Box(char) -> Box<unsigned long>;
template <class T> struct Plain {
  T t;
};
template <class T> Plain(T) -> Plain<T *>;
template <class F> struct Fn;
template <class R, class... A> struct Fn<R(A...)> {
  R (*f)(A...);
  Fn(R (*f)(A...)) : f(f) {}
};
template <class R, class... A> Fn(R (*)(A...)) -> Fn<R(A...)>;
template <class... F> struct Over : F... {
  using F::operator()...;
};
template <class... F> Over(F...) -> Over<F...>;
template <class T, class U> constexpr bool same = __is_same(T, U);
template <class T> struct Guard {
  T &m;
  explicit Guard(T &m) : m(m) { ++m; }
  ~Guard() { --m; }
};
int add(int a, int b) { return a + b; }
template <class T, int N> struct Arr {
  T a[N];
};
template <class T, class... U> Arr(T, U...) -> Arr<T, 1 + sizeof...(U)>;
Pair gp(1, 2.5);
static_assert(same<decltype(gp), Pair<int, double>>);
template <class T> int inside(T t) {
  Box b(t);
  Pair p{b, 1};
  return p.a.v + p.b;
}
int run() {
  Pair p(1, 'c');
  static_assert(same<decltype(p), Pair<int, char>>);
  Pair q = p;
  static_assert(same<decltype(q), decltype(p)>);
  Vec v{1, 2, 3};
  static_assert(same<decltype(v), Vec<int>>);
  Vec w(3, 1.5);
  static_assert(same<decltype(w), Vec<double>>);
  Vec x{v};
  static_assert(same<decltype(x), Vec<int>>);
  const Vec y = {2L};
  static_assert(same<decltype(y), const Vec<long>>);
  int raw[] = {4, 5};
  Vec z(raw, raw + 2);
  static_assert(same<decltype(z), Vec<int>>);
  printf("%d %g %d %d\n", v.sum(), w.sum(), x.sum(), z.sum());
  Box b(char(1));
  Box c(7);
  Box d(b);
  static_assert(same<decltype(b), Box<unsigned long>>);
  static_assert(same<decltype(d), decltype(b)>);
  printf("%d\n", c.v);
  Fn f(add);
  printf("%d\n", f.f(1, 2));
  int m = 0;
  {
    Guard g(m);
    printf("%d ", m);
  }
  printf("%d\n", m);
  Over o{[](int i) { return i + 1; }, [](const char *s) { return (int)__builtin_strlen(s); }};
  printf("%d %d\n", o(1), o("four"));
  auto n = new Pair(3, 4);
  static_assert(same<decltype(n), Pair<int, int> *>);
  printf("%d %d\n", n->b, Pair(5, 6).a);
  delete n;
  printf("%d\n", inside(9));
  Arr a{1, 2, 3};
  printf("%d\n", (int)sizeof a);
  if (Box t(1); t.v)
    printf("ok %d\n", Box{8}.v);
  return 0;
}
} // namespace kinds

namespace order {
template <class T, class U> constexpr bool same = __is_same(T, U);
namespace a {
template <class T> struct A {
  A(T, int *) {}
  A(A<T> &, int *) {}
  enum { value };
};
template <class T, int N = T::value> A(T &&, int *) -> A<T>;
A x{1, 0};
A y{x, 0};
static_assert(same<decltype(y), A<int>>);
} // namespace a
namespace b {
template <class T> struct A {
  using V = T;
  A(V) {}
  A(const A &) {}
  A(T, T, int) {}
  template <class U> A(int, T, U) {}
};
A x(1, 2, 3);
template <class T> A(T) -> A<T>;
A y(42);
A z = y;
static_assert(same<decltype(z), A<int>>);
} // namespace b
namespace c {
template <class T> struct A {
  struct B {
    struct C {};
  };
  A(T, typename B::C) {}
};
A x(0, {});
static_assert(same<decltype(x), A<int>>);
} // namespace c
int run() { return a::y.value; }
} // namespace order

// A designator is the value behind it: a reference member refers to the object.
namespace designators {
struct Counted {
  Counted() {}
  Counted(const Counted &) { printf("copy\n"); }
};
template <class T, class U = int> struct A {
  T object;
  U other;
};
template <class T, class U = int> A(T &&, U = 0) -> A<T &&, U>;
int run() {
  Counted c;
  A a{.object = c, .other = 'a'};
  A b{.object = c};
  static_assert(__is_same(decltype(a), A<Counted &, char>));
  return (&a.object == &c) + 2 * (&b.object == &c);
}
} // namespace designators

// The constructors of a base that does not depend on the parameters.
namespace inherited {
template <class T> struct Base {
  Base(T) : n(1) {}
  explicit Base(char, int = 0) : n(2) {}
  Base() : n(3) {}
  int n;
};
using Ints = Base<int>;
template <class T = void> struct A : Ints {
  using Ints::Ints;
  A(T *) {}
};
template <class T = char> struct B : A<int> {
  using A<int>::A;
  B(long) {}
};
int run() {
  A a = 0;
  static_assert(__is_same(decltype(a), A<void>));
  A b('a');
  A c = "a";
  static_assert(__is_same(decltype(c), A<const char>));
  B d = 0, e(&a.n);
  static_assert(__is_same(decltype(e), B<char>));
  return a.n + b.n * 10 + c.n * 100 + d.n * 1000 + e.n * 10000;
}
} // namespace inherited

// Also the variable of a range-for.
namespace loop {
template <class T> struct Box {
  T v;
  Box(T v) : v(v) {}
};
template <class T> int digits(T (&q)[2]) {
  int n = 0;
  for (Box x : q)
    n = n * 10 + x.v;
  return n;
}
int run() {
  int q[] = {1, 2};
  char c[] = {3, 4};
  for (Box x : q)
    x.v++;
  return digits(q) * 100 + digits(c);
}
} // namespace loop

// The first parameter does not fit, so that the class of the second one is not instantiated.
namespace no_needless_instances {
template <class T> struct Invalid { typename T::type member; Invalid(int); };
template <class T> struct A { A(const int *, Invalid<int> &&); A(T, int) {} };
struct S {}; int function(int i) { return i; }
A of_function(function, 1); A of_class(S(), 1);
}
int main() {
  printf("inherited %d\n", inherited::run());
  printf("kinds %d\n", kinds::run());
  printf("order %d\n", order::run());
  printf("designators %d\n", designators::run());
  printf("loop %d\n", loop::run());
}
