// Mangled names of functions whose types have expressions: what is known is named as the entity that it is.
// RUN: env CXXFLAGS=-std=c++17 %S/Inputs/compare.sh %s %t
template <class T> T &&make();
template <class T> T min(T, T);
template <class T> constexpr T number = T(1);
template <class T> struct Yes {
  static constexpr bool value = true;
  static int get(T);
};
template <class A, class B> struct Same {
  static constexpr bool value = true;
};
template <bool> struct If {
  using type = void;
};
int one(int);
int two(int);
int two(long);
namespace n {
struct N {};
int by_argument(N);
int qualified(int);
} // namespace n
// Those with the parameters of a class whose arguments are given.
struct Callee {
  template <class... T> void operator()(T...) const;
};
template <class R, class... P> struct Call {
  template <class C>
  Call(C &&, typename If<Yes<R>::value || Same<decltype(make<C>()(make<P>()...)), R>::value>::type * = nullptr) {}
  template <class C> void variable(C, typename If<number<R> || sizeof(C)>::type * = nullptr) {}
  template <class C> auto deduced(C c) -> decltype(c + min(R(), 2)) { return c; }
  template <class C> auto size(C c) -> decltype(c + sizeof(make<R>())) { return c; }
};
#define FUNCTION(name, expression)                                                                                     \
  template <class C> auto name(C c) -> decltype(c + (expression)) { return c; }
FUNCTION(f1, one(1))
FUNCTION(f2, two(1))
FUNCTION(f3, two(c))
FUNCTION(f4, one(c))
FUNCTION(f5, min(1, 2))
FUNCTION(f6, min<C>(1, 2))
FUNCTION(f7, number<int>)
FUNCTION(f8, number<C>)
FUNCTION(f9, (*one)(1))
FUNCTION(f10, ::one(1))
FUNCTION(f11, by_argument(n::N()))
FUNCTION(f12, n::qualified(c))
FUNCTION(f13, Yes<int>::get(c))
FUNCTION(f14, Yes<C>::get(1))
FUNCTION(f15, __builtin_popcount(3))
struct Base {
  int m;
  Base *next;
  int f();
  int g(int);
  int o(int);
  int o(long);
  static int s(int);
  static int s2(int);
  static int data;
  struct Inner {
    int x;
    int f(int) const;
  } inner;
  union {
    int in_union;
  };
};
template <class T> struct Members : Base {
  T own;
  static T &reference;
  using Base::s2;
  static int s2(char *);
  int h(T);
  static int t(T);
  template <class U> int of(U);
  FUNCTION(m1, m)
  FUNCTION(m2, this->m)
  FUNCTION(m3, next->m)
  FUNCTION(m4, inner.x)
  FUNCTION(m5, f())
  FUNCTION(m6, g(c))
  FUNCTION(m7, o(1))
  FUNCTION(m8, o(c))
  FUNCTION(m9, s(1))
  FUNCTION(m10, data)
  FUNCTION(m11, inner.f(c))
  FUNCTION(m12, in_union)
  FUNCTION(m13, sizeof(Base::m))
  FUNCTION(m14, own)
  FUNCTION(m15, h(c))
  FUNCTION(m16, t(c))
  FUNCTION(m17, of(c))
  FUNCTION(m18, of<C>(c))
  FUNCTION(m19, reference)
  FUNCTION(m20, s2(c))
  template <class C> decltype(C() + own) m21(C c) { return c; }
  template <class C> void m22(C, C (*)[sizeof(C) + sizeof(own)] = nullptr) {}
};
// The type of a member function has no number that others can use.
template <class T> struct Pointer;
template <class R, class C> struct Pointer<R C::*> {
  void f(R, C, C *) {}
  void g(R C::*, R C::*, C) {}
};
// The GNU spellings have a name of their own.
template <class T> void align1(T, char (*)[alignof(T)]) {}
template <class T> void align1(T, char (*)[__alignof__(T)], int = 0) {}
template <class T> void align2(T, char (*)[__alignof(T) + 1], T *) {}
template <class T> void align3(T t, decltype(char(__alignof__(t))) *, decltype(char(__alignof__(3))) *, T *) {}
// Template arguments have the expression that is written, not its value.
template <int N, class T> T same(T t) { return t; }
template <int... N> int several(...) { return 0; }
template <class T, int N> struct Array {
  static constexpr int value = N;
  template <int M> static int get(T) { return M; }
};
constexpr int size = 7;
constexpr int square(int i) { return i * i; }
enum Number { four = 4 };
template <class T> void written1(T t, decltype(same<1 + 2>(t)) * = nullptr) {}
template <class T> void written1(T t, decltype(same<3>(t)) * = nullptr, int = 0) {}
template <class T> void written2(T t, decltype(same<size>(t)) *, decltype(same<-1>(t)) *) {}
template <class T> void written3(T t, decltype(same<square(2)>(t)) *, decltype(same<four>(t)) *) {}
template <class T> void written4(T t, decltype(Array<T, 1>::template get<1 + 2>(t)) *) {}
template <class T> void written5(T, char (*)[Array<T, 1 + 2>::value]) {}
template <class T> void written6(T t, decltype(several<1 + 1, 2, size>(t)) *) {}
template <class T> void written7(T t, decltype(same<Array<int, 2>::value>(t)) *) {}
template <class T, int N> struct Written {
  template <class U> void f(U u, decltype(same<N + 1>(u)) *, decltype(same<sizeof(T)>(u)) *) {}
};
// A class whose arguments are deduced is named as the template.
namespace n {
template <class T> struct Nested {
  Nested(T) {}
};
}
template <class T> struct Deduced {
  Deduced(T) {}
};
template <class T> void deduced1(T t, decltype(Deduced(t)) *, decltype(Deduced{t}, n::Nested(t)) *, Deduced<T>) {}
template <class T> void deduced2(T t, decltype(n::Nested(t), n::Nested<T>(t)) *, decltype(new Deduced(t))) {}
int main() {
  int i = 0;
  char c, c4[4], c5[5];
  align1(1, &c4, 1), align2(1, &c5, &i), align3(1, &c, &c, &i);
  Call<int, int &> call{Callee()};
  call.variable(1), call.deduced(1), call.size(1);
  f1(1), f2(1), f3(1), f4(1), f5(1), f6(1), f7(1), f8(1), f9(1), f10(1), f11(1), f12(1), f13(1), f14(1), f15(1);
  Members<int> m{};
  m.m1(1), m.m2(1), m.m3(1), m.m4(1), m.m5(1), m.m6(1), m.m7(1), m.m8(1), m.m9(1), m.m10(1), m.m11(1), m.m12(1);
  m.m13(1), m.m14(1), m.m15(1), m.m16(1), m.m17(1), m.m18(1), m.m19(1), m.m20(1), m.m21(1), m.m22(1);
  Pointer<int (Base::*)(int)> p;
  p.f(nullptr, m, nullptr), p.g(nullptr, nullptr, m);
  written1<int>(1, &i, 1), written2(1, &i, &i), written3(1, &i, &i), written4(1, &i), written5(1, nullptr);
  written6(1, &i), written7(1, &i), Written<int, 2>().f(1, &i, &i);
  deduced1(1, nullptr, nullptr, Deduced<int>(1)), deduced2(1, nullptr, nullptr);
}

// The qualifiers of a class are not in the names of its members.
struct Scope { using x = int; template <class> struct y {}; };
template <class T> using Const = const T;
template <class T> void qualified1(typename Const<T>::x) {}
template <class T> void qualified2(typename Const<T>::template y<int>) {}
template <class T> void qualified3(T (*)[sizeof(typename Const<T>::x)]) {}
template void qualified1<Scope>(int);
template void qualified2<Scope>(Scope::y<int>);
template void qualified3<Scope>(Scope (*)[4]);

// In Outer<int>, the type of `t` depends on nothing.
int any(...);
template <class T, class... P> struct Outer {
  template <class U> static auto known1(T t, U) -> decltype(any(t)) { return 0; }
  template <class U> static auto known2(U, T t) -> decltype(t + 1) { return 0; }
  template <class U> static auto known3(U, P... p) -> decltype(any(p...)) { return 0; }
  template <class U> static auto known4(U, int (*p)(T) noexcept) -> decltype(p) { return p; }
  template <class U> static auto unknown(U u, T t) -> decltype(u, any(t)) { return 0; }
};
template int Outer<int>::known1<char>(int, char);
template int Outer<int>::known2<char>(char, int);
template int Outer<int, int, long>::known3<char>(char, int, long);
template auto Outer<int>::known4<char>(char, int (*)(int) noexcept) -> int (*)(int) noexcept;
template int Outer<int>::unknown<char>(char, int);

// decltype of an id-expression is told from that of another expression.
template <class T, T N> void kinds1(decltype(N), decltype((N)), decltype(N + 1)) {}
template <class T, int... N> void kinds2(T, decltype(N)...) {}
template <class... T> void kinds3(decltype((0 + ... + int(sizeof(T)))), decltype((int(sizeof(T)) + ... + 0))) {}
template void kinds1<int, 1>(int, int, int);
template void kinds2<int, 1, 2>(int, int, int);
template void kinds3<char, int>(int, int);

// Operands that only have a dependent value: overload resolution finds the function that is named.
int fits(unsigned long), fits(bool), fits(int *);
template <class T> int fits(char, T);
struct Holder {
  static constexpr bool fits(unsigned long) { return true; }
};
template <class T, int N> auto value1(T) -> decltype(fits(sizeof(T) * 2), fits(noexcept(T())), fits(!N)) { return 0; }
template <class T, class... P> auto value2(T, P...) -> decltype(fits(sizeof...(P)), fits((char)sizeof(T), -1)) { return 0; }
template <class T, int N> auto value3(T t) -> decltype(any(N, t), (any)(N), any(static_cast<char>(N), int(N))) { return 0; }
template <class T> T value4(T (*)[Holder::fits(sizeof(T))]) { return 0; }
template int value1<int, 1>(int);
template int value2<int, char>(int, char);
template int value3<int, 1>(int);
template int value4<int>(int (*)[1]);
