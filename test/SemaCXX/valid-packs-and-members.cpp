// RUN: %S/Inputs/verify.py %s -std=c++20
// Packs of known length, specializations of member templates, noexcept of generic lambdas.
// expected-no-diagnostics
namespace a {
void w(...);
template <class... T> void h(T... t) {
  { int t = 0; w(t); }
  struct X { int t; } x{1};
  w(x.t);
  auto l = [](int t) { return t; };
  w(l(sizeof...(t)));
  w(t...);
  if (int t = 3; t) w(t);
  w(T{}...);
  w(new T(t)...);
  w(T(*t)...);
  w(new int[]{int(*t)...}, new const int *[]{&t...}, 2 * [&] { return 1; }());
  w([] { struct alignas(T) S {}; return sizeof(S); }()...);
}
}
namespace b {
struct Foo {};
template <int, Foo> struct Arr {};
template <class T, class U> constexpr bool same = false; template <class T> constexpr bool same<T, T> = true;
constexpr void foo() {
  constexpr Foo f;
  [&]<int is>() { [&](Arr<is, f>) {}({}); }.template operator()<42>();
  [=](auto x) { Arr<sizeof(x), f> a; return a; }(1);
  constexpr int n = 3;
  [=](auto x) { int a[n]; return a[n - 1]; }(1);
  []<int is>() { constexpr Foo g; return Arr<is, g>(); }.template operator()<42>();
}
void bar() { constexpr Foo f; [&](Arr<1, f>) {}({}); [&] { Arr<1, f> x; }(); }
}
namespace c {
int g(int fn) { return [f = fn](auto tpl) noexcept(noexcept(f)) { return f; }(0); }
int g2(int fn) { return [f = fn](int tpl) noexcept(noexcept(f)) { return f; }(0); }
int g3(int fn) { return [f = fn](auto tpl) noexcept(noexcept(fn)) { return f; }(0); }
int g4(int fn) { return [f = fn](auto tpl) requires (sizeof(f) == 4) { return f; }(0); }
int g5(int fn) { return [f = fn](auto tpl) -> decltype(f) { return f; }(0); }
int g6(int fn) { return [=](auto tpl) noexcept(noexcept(tpl + fn)) { return fn; }(0); }
}
namespace d {
template<typename T> struct D {
  template<typename U> static constexpr int f(U);
  template<typename U> static constexpr int f(U) requires (sizeof(T) == 1);
  template<> constexpr int f(int) { return 1; }
};
template<> template<typename U>
constexpr int D<signed char>::f(U) requires (sizeof(signed char) == 1) { return 0; }
static_assert(D<char>::f(0) == 1);
static_assert(D<signed char>::f(0) == 1);
static_assert(D<signed char>::f(0.0) == 0);
}
namespace e {
template<typename...> struct TypeList;
template<typename T> struct TypeWrapper { template<unsigned> using AsTemplate = T; };
template<typename ...N> struct Splitter {
  template<template<N> class ...L, template<unsigned> class ...R> struct Split {
    using Left = TypeList<L<0>...>;
    using Right = TypeList<R<0>...>;
  };
};
using X = Splitter<unsigned, unsigned>::Split<TypeWrapper<int>::AsTemplate, TypeWrapper<char>::AsTemplate, TypeWrapper<long>::AsTemplate>;
using A = X::Left; using A = TypeList<int, char>;
using B = X::Right; using B = TypeList<long>;
}
namespace f {
template<typename T> struct A {
  template<typename U> struct B { static constexpr int y = 0; };
  template<typename U> struct B<U*> { static constexpr int y = 1; };
  template<typename U> static constexpr int x = 0;
  template<typename U> static constexpr int x<U*> = 1;
};
template<> template<typename U> struct A<int>::B { static constexpr int y = 3; };
template<> template<typename U> struct A<int>::B<U&> { static constexpr int y = 4; };
template<> template<typename U> struct A<long>::B<U&> { static constexpr int y = 5; };
template<> template<typename U> constexpr int A<int>::x = 3;
template<> template<typename U> constexpr int A<int>::x<U&> = 4;
template<> template<typename U> constexpr int A<long>::x<U&> = 5;
static_assert(A<int>::B<int>::y == 3);
static_assert(A<int>::B<int*>::y == 3);
static_assert(A<int>::B<int&>::y == 4);
static_assert(A<int>::x<int> == 3);
static_assert(A<int>::x<int*> == 3);
static_assert(A<int>::x<int&> == 4);
static_assert(A<long>::B<int*>::y == 1);
static_assert(A<long>::B<int&>::y == 5);
static_assert(A<long>::x<int*> == 1);
static_assert(A<long>::x<int&> == 5);
}
namespace g {
template<typename T> struct D {
  template<typename U> static constexpr int f(U);
  template<typename U> static constexpr int f(U) requires (sizeof(T) == 1);
  template<> constexpr int f(int) { return 1; }
};
static_assert(D<char>::f(0) == 1);
static_assert(D<char[2]>::f(0) == 1);
}
namespace h {
template<typename...> struct TypeList;
template<class ...T> struct A { template<T ...N> struct B { using X = TypeList<TypeList<int[N + 1]>...>; }; };
using A1 = A<int, char>::B<1, 'a'>::X;
template<class ...T> struct C { template<template<T> class ...L> struct D { using X = TypeList<L<0>...>; }; };
template<int> struct I1; template <char> struct C1;
using C2 = C<int, char>::D<I1, C1>::X; using C2 = TypeList<I1<0>, C1<0>>;
template<class ...T> struct E { template<template<T> class ...L, template<int> class ...M> struct D { using X = TypeList<L<0>..., M<1>...>; }; };
using E2 = E<int, char>::D<I1, C1, I1, I1>::X; using E2 = TypeList<I1<0>, C1<0>, I1<1>, I1<1>>;
}
