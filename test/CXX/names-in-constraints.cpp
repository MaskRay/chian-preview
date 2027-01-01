// Constraints of members that name what the class template around them declares. Their names contain that.
// RUN: env CXXFLAGS=-std=c++23 %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
template <class T, class I>
concept Valid = sizeof(T) >= sizeof(I);
template <class T, auto V>
concept Is = sizeof(T) >= V;
struct Base {
  using base_type = int;
  static constexpr int bn = 1;
  static constexpr int br() { return 1; }
};
template <class T> struct Box : Base {
  template <class U> struct Nest {
    template <Valid<U> O> int a(O) { return 1; }
    template <class A, Valid<A> O> int b(A, O) { return 1; }
    template <Valid<T> O> int c(O) { return 1; }
  };
  template <class A, Valid<A> O> int d(A, O) { return 1; }
  template <class A>
  int d2(A)
    requires Valid<A, T>
  {
    return 1;
  }
  struct In {
    using it = T *;
    template <Valid<it> O> int e(O) { return 1; }
    static constexpr int k = 4;
    template <class O>
      requires(sizeof(O) >= k)
    int f(O) {
      return 1;
    }
  };
  template <Valid<base_type> O> int g(O) { return 1; }
  template <class O>
    requires(sizeof(O) >= bn)
  int h(O) {
    return 1;
  }
  template <class O>
    requires(sizeof(O) >= br())
  int i(O) {
    return 1;
  }
  static constexpr int o() { return 1; }
  static constexpr int o(int) { return 1; }
  template <class O>
    requires(sizeof(O) >= o())
  int j(O) {
    return 1;
  }
  enum class Sc { a, b };
  template <class O>
    requires(sizeof(O) >= int(Sc::b))
  int l(O) {
    return 1;
  }
  template <class W> struct Tm {
    using type = W;
  };
  template <Valid<Tm<int>> O> int m(O) { return 1; }
  template <Valid<typename Tm<T>::type> O> int n(O) { return 1; }
  template <class W> using Al = W *;
  template <Valid<Al<T>> O> int p(O) { return 1; }
  template <class W> static constexpr bool vt = sizeof(W) > 1;
  template <class O>
    requires vt<O>
  int q(O) {
    return 1;
  }
  static constexpr T sn = 4;
  template <Is<sn> O> int r(O) { return 1; }
  template <Is<sizeof(T)> O> int s(O) { return 1; }
  template <Valid<Box *> O> int t(O) { return 1; }
  template <class O>
    requires Valid<O, typename Box<O>::In>
  int u(O) {
    return 1;
  }
};
template <class T> struct Box<T *> {
  using self = T;
  template <Valid<self> O> int v(O) { return 1; }
  template <Valid<Box> O> int w(O) { return 1; }
};
template <class T> struct Out {
  using t = T;
  template <Valid<t> O> int x(O);
  struct D;
};
template <class T> template <Valid<typename Out<T>::t> O> int Out<T>::x(O) { return 1; }
template <class T> struct Out<T>::D {
  using dt = T;
  template <Valid<dt> O> int y(O) { return 1; }
  template <Valid<t> O> int z(O) { return 1; }
};
template <class T> struct Bag {
  using index_type = T;
  using pointer = index_type *;
  typedef const T ct;
  struct Inner {};
  enum E { e1 };
  static constexpr int n = 1;
  static constexpr int rank() { return 1; }
  template <Valid<index_type> O> int f(O) { return 1; }
  template <Valid<pointer> O> int g(O) { return 2; }
  template <class O>
    requires Valid<O, index_type>
  int h(O) {
    return 3;
  }
  template <class O>
  int i(O)
    requires Valid<O, index_type>
  {
    return 4;
  }
  template <class O>
    requires(sizeof(O) >= n)
  int j(O) {
    return 5;
  }
  template <class O>
    requires(sizeof(O) >= rank())
  int k(O) {
    return 6;
  }
  template <Valid<Inner> O> int l(O) { return 7; }
  template <Valid<Bag> O> int m(O) { return 8; }
  template <Valid<ct> O> int o(O) { return 9; }
  int p()
    requires Valid<T, index_type>
  {
    return 10;
  }
  template <class U> struct Nest {
    using ut = U;
    template <Valid<ut> O> int q(O) { return 11; }
    template <Valid<index_type> O> int r(O) { return 12; }
    struct Deep {};
    template <Valid<Deep> O> int t(O) { return 14; }
    template <Valid<Inner *> O> int u(O) { return 15; }
  };
  template <Valid<E> O> int s(O) { return 13; }
  template <Valid<T> auto N> int v() { return N; }
};
struct Plain {
  using index_type = int;
  template <Valid<index_type> O> int f(O) { return 1; }
  static constexpr int rank() { return 1; }
  template <class O>
    requires(sizeof(O) >= rank())
  int k(O) {
    return 6;
  }
};
template <class T> int named(T t, Valid<decltype(t)> auto) { return 17; }
// Of a parameter whose type is known; constraints with such names are compared, too.
int known(int x, Valid<decltype(x)> auto);
int known(int x, Valid<decltype(x)> auto y) { return 18; }
int known(int, auto) { return 19; }
// Members of the class itself behind its name, and members of an argument for a template template parameter.
template <class T> struct OpenBase { static constexpr bool in_base = true; };
struct KnownBase { static constexpr bool known = true; };
template <class T> struct Current : KnownBase {
  static constexpr bool ok = true;
  static constexpr bool f() { return true; }
  static constexpr bool overloaded() { return true; }
  static constexpr bool overloaded(int) { return true; }
  using Self = Current;
  template <class U> static int a(U) requires(Current::ok && Self::ok && Current<T>::f() && Current<T *>::ok) { return 1; }
  static int b() requires(Current::overloaded() && Current::known) { return 1; }
  template <template <class> class X> static int c() requires(X<T>::in_base) { return 1; }
};
template <class T> struct WithOpenBase : OpenBase<T>, KnownBase {
  static int a() requires(WithOpenBase::in_base && WithOpenBase::known) { return 1; }
};
template <template <class> class X, class T> int member(T) requires(X<T>::ok && X<T>::f()) { return 1; }
template <template <class> class X, class T> requires(X<T>::Self::ok) int member(T *) { return 1; }
// The concept in front of auto is a part of the type, by which templates differ.
namespace placeholders {
template <class T> concept Any = true;
template <class T, class U> concept With = true;
template <class T> auto f(T) { return 1; }
template <class T> Any auto f(T) { return 2; }
template <class T> With<int> auto f1(T) { return 1; }
template <class T> const With<T *> auto &f2(T *p) { return *p; }
template <class T> Any decltype(auto) f3(T) { return 1; }
template <class T, class... U> auto f4(T, U...) -> placeholders::With<U...> auto * { return (T *)nullptr; }
auto f5(int i) -> With<decltype(i)> decltype(auto) { return i; }
inline auto f6 = [](auto x) -> With<decltype(x)> decltype(auto) { return x; };
template <class T> struct Member {
  Any auto plain() { return 1; }
  template <class U> With<T> auto g(U) { return 1; }
  operator Any auto() const { return 1; }
  operator auto *() const { return ""; }
  operator decltype(auto)() { return 2u; }
};
int test() {
  int i = 1;
  Member<char> m;
  const Member<char> &c = m;
  const char *text = c;
  return f1(1) + f5(2) + f6(3) + f2(&i) + f3(1) + !f4(1, 'c') + m.plain() + m.g(1) + int(c) + unsigned(m) + !text;
}
} // namespace placeholders
// A local type of a constrained function in the name of another entity: the name of the function there has the constraint,
// although nothing else names the function.
struct Makes {
  template <class T>
    requires Is<T, 1>
  auto closure(T x) const { return [x] { return x; }; }
  template <class T>
  auto trailing(T x) const requires Is<T, 1> { return [x] { return x; }; }
  template <class T>
    requires Is<T, 1>
  static auto local(T x) {
    struct X {
      T v;
    };
    return X{x};
  }
  template <class T>
  auto enumeration(T) const requires Is<T, 1> {
    enum E { e };
    return e;
  }
};
int takes_closure(decltype(Makes().closure(0)) *) { return 1; }
int takes_trailing(decltype(Makes().trailing(0)) *) { return 1; }
int takes_local(decltype(Makes::local(0)) *) { return 1; }
int takes_enumeration(decltype(Makes().enumeration(0)) *) { return 1; }

int main() {
  printf("%d\n", placeholders::test());
  Current<int>::a(1), Current<int>::b(), Current<int>::c<OpenBase>(), WithOpenBase<int>::a();
  member<Current>(1), member<Current>((int *)nullptr);

  Box<int> b;
  Box<int>::Nest<char> n;
  Box<int>::In i;
  Box<int *> p;
  Out<int> o;
  Out<int>::D od;
  Bag<int> c;
  Bag<int>::Nest<char> cn;
  Plain q;
  int sum = 0;
  sum += n.a(1);
  sum += n.b(1, 1);
  sum += n.c(1);
  sum += b.d(1, 1);
  sum += b.d2(1);
  sum += i.e(1l);
  sum += i.f(1);
  sum += b.g(1);
  sum += b.h(1);
  sum += b.i(1);
  sum += b.j(1);
  sum += b.l(1);
  sum += b.m(1);
  sum += b.n(1);
  sum += b.p(1l);
  sum += b.q(1);
  sum += b.r(1);
  sum += b.s(1);
  sum += b.t(1l);
  sum += b.u(1);
  sum += p.v(1);
  sum += p.w(1);
  sum += o.x(1);
  sum += od.y(1);
  sum += od.z(1);
  sum += c.f(1);
  sum += c.g(1l);
  sum += c.h(1);
  sum += c.i(1);
  sum += c.j(1);
  sum += c.k(1);
  sum += c.l(1);
  sum += c.m(c);
  sum += c.o(1);
  sum += c.p();
  sum += cn.q(1);
  sum += cn.r(1);
  sum += cn.t(1);
  sum += cn.u(1l);
  sum += c.s(1);
  sum += c.v<16>();
  sum += named('a', 1);
  sum += known(1, 2);
  sum += known(1, 'a');
  sum += [](int x, Valid<decltype(x)> auto... y) { return (x + ... + y); }(1, 2, 3l);
  sum += q.f(1);
  sum += q.k(1);
  sum += takes_closure(nullptr) + takes_trailing(nullptr) + takes_local(nullptr) + takes_enumeration(nullptr);
  printf("%d\n", sum);
}
