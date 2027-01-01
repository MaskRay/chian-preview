// The arguments of an alias template are deduced with the guides of its class; guides that are members.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
template <class T, class U> constexpr bool same = __is_same(T, U);
template <class A, class B> struct P {
  A a;
  B b;
  P(A a, B b) : a(a), b(b) {}
  P(A *a, B b) : a(*a), b(b) {}
};
template <class A, class B> P(A *, B) -> P<A, B>;
char c = 'c';

// The argument that the alias fixes takes a conversion.
template <class T> using WithInt = P<T, int>;
template <class T> using Swapped = P<int, WithInt<T>>;
template <class T> using Pointers = P<T *, T *>;
static_assert(same<decltype(WithInt(1.5, 2.5)), P<double, int>>);
static_assert(same<decltype(WithInt(&c, 'a')), P<char, int>>);
static_assert(same<decltype(Swapped(1, WithInt<long>(2, 3))), P<int, P<long, int>>>);
int i;
static_assert(same<decltype(Pointers(&i, &i)), P<int *, int *>>);

// Aggregates, packs, default arguments, copies, objects of derived classes, constraints.
template <class T, class U> struct Aggregate {
  U u;
  T t;
};
template <class T> using IntFirst = Aggregate<T, int>;
template <bool, class... T> struct Pack {
  Pack(T...) {}
};
template <class... T> using False = Pack<false, T...>;
template <class T = long> struct Default {
  Default() {}
};
template <class T = char> using DefaultAlias = Default<T>;
struct Derived : P<short, int> {
  using P::P;
};
template <class T>
concept Integral = __is_integral(T);
template <Integral T> using Constrained = P<T, T>;
template <class T>
concept Works = requires(T t) { Constrained(t, t); };
static_assert(same<decltype(IntFirst{1, 2.5f}), Aggregate<float, int>>);
static_assert(same<decltype(False(1, 'a')), Pack<false, int, char>> && same<decltype(False{}), Pack<false>>);
static_assert(same<decltype(DefaultAlias()), Default<char>>);
static_assert(same<decltype(WithInt(P<char, int>('a', 1))), P<char, int>>);
static_assert(same<decltype(WithInt(Derived(1, 2))), P<short, int>>);
static_assert(Works<int> && !Works<float>);
template <class = void> using Fixed = P<int, char>;
static_assert(same<decltype(Fixed(1, 2)), P<int, char>>);

template <class Outer> struct Members {
  template <class T> struct C {
    C(T);
    C(const void *);
  };
  C(decltype(nullptr)) -> C<Outer>;
  template <class T> C(T *) -> C<P<T, Outer>>;
};
int *null = nullptr;
static_assert(same<decltype(Members<char>::C(nullptr)), Members<char>::C<char>>);
static_assert(same<decltype(Members<char>::C(null)), Members<char>::C<P<int, char>>>);
static_assert(same<decltype(Members<char>::C(1)), Members<char>::C<int>>);
static_assert(same<decltype(Members<char>::C(0)), Members<char>::C<int>>);

// A guide for the class itself goes before the copy.
template <class T> struct Nested {
  Nested(T);
};
template <class T> Nested(Nested<T>) -> Nested<Nested<T>>;
static_assert(same<decltype(Nested(Nested<int>(1))), Nested<Nested<int>>>);

// A constructor that makes no sense for the arguments in the alias gives no guide, and is no error.
namespace senseless_constructors {
template <class T, class U = int> struct B {
  B(T, typename U::type);
  template <class V> B(V, V, typename U::type);
  B(T);
};
template <class T> using L = B<T *>;
template <class T> concept Deduces = requires(T t) { L(t); };
static_assert(!Deduces<int>);
template <class T> char f(T t, decltype(L(t)) * = 0);
template <class T> int f(...);
static_assert(sizeof(f<int>(1)) == sizeof(int));
}

// Nor is it an error if the members of an aggregate make no sense for the arguments.
namespace senseless_members {
template <class T> struct Identity { using type = T; };
template <class T> using Id = typename Identity<T>::type;
template <class T> struct A { T a; typename T::type b; };
template <class T> concept Deduces = requires(T t) { A{t, 2}; };
static_assert(!Deduces<int>);
template <class T> struct F { T *a; Id<T> b; };
template <class T> concept DeducesF = requires(T t) { F{t, 2}; };
static_assert(!DeducesF<int (*)(int)> && DeducesF<int *>);
// These need the other members.
template <class T> struct Own { enum { n = 2 }; T a; decltype(a) b[n]; };
static_assert(__is_same(decltype(Own{1, {2, 3}}), Own<int>));
}

// The guides of the program take what the alias says about their parameters.
namespace guides_for_aliases {
template <class... T> struct A { A(...) {} };
template <class T> A(T) -> A<T>;
template <class T, class U> A(T, U) -> A<U, T>;
template <class T, class U> A(T, U, U) -> A<T, U>;
template <class T> using Constant = A<const T>;
template <class T> using IntAnd = A<int, T>;
template <class T> using Pointer = A<T *>;
static_assert(__is_same(decltype(Constant(1)), A<const int>));
static_assert(__is_same(decltype(IntAnd('c', 1.5)), A<int, char>));
static_assert(__is_same(decltype(IntAnd(2.5, 1L, 1L)), A<int, long>));
static_assert(__is_same(decltype(Pointer(new int)), A<int *>));
template <class T> concept Deduces = requires(T t) { Pointer(t); };
static_assert(!Deduces<int>);
template <class... T> struct P { P(...) {} };
template <class... T> P(T...) -> P<T...>;
template <class... T> using Constants = P<const T...>;
template <class... T> using IntAndMore = P<int, T...>;
static_assert(__is_same(decltype(Constants(1, 'c')), P<const int, const char>));
static_assert(__is_same(decltype(IntAndMore('c', 1L, 2)), P<int, long, int>));
// These say nothing about the parameter of the alias.
template <class T> struct N { N(...) {} };
template <class T> N(T) -> N<int>;
template <class T> using Same = N<T>;
static_assert(__is_same(decltype(Same('c')), N<int>));
// Of the guide of the alias, C(const long &), and the constructor C(long) neither is more specialized.
template <class T> struct Id { using Type = T; };
template <class T, class U> struct C { C(U) {} };
template <class T> C(const T &) -> C<typename Id<T>::Type, T>;
template <class T = int> using WithLong = C<T, long>;
static_assert(__is_same(decltype(WithLong(5L)), C<long, long>));
}

int main() {
  WithInt a(1.5, 2.9), b = a;
  auto *p = new WithInt{'x', 7L == 7};
  printf("%g %d %g %c %d\n", a.a, a.b, b.a, p->a, p->b);
}
