// What a lambda demands of its template arguments is part of its name.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
template <class T>
concept C = true;
template <class T, class U>
concept C2 = true;
template <class T, int N>
concept Sized = sizeof(T) >= N;
namespace n {
template <class T>
concept D = true;
}
template <class...> struct Many {};
template <class, class> struct Two {};
template <auto> struct Value {};
inline auto a = []<C T, n::D<> U, C2<T> V>(T, U, V, C auto) { return 1; };
inline auto b = []<Sized<sizeof(int)> T, C2<T>... U>(T, U...) { return 1; };
inline auto c = []<C auto M, C2<int> auto... N>(Value<M>, Value<N>...) { return 1; };
inline auto d = []<template <class T, C2<T>> class TT, template <C...> class UU>(TT<int, char>, UU<int>) { return 1; };
inline auto e = []<class T>
  requires C<T> && (sizeof(T) == 4)
(T) { return 1; };
// This clause is part of the names of the operator and of the conversion.
inline auto f = []<class T>(T x)
  requires C2<T, decltype(x)>
{ return 1; };
// Lambdas with different constraints are counted on their own.
template <class F> int name(F) { return 1; }
inline int counted() {
  auto a = []<C T>(T) {};
  auto b = []<class T>(T) {};
  auto c = []<C T>(T) {};
  return name(a) + name(b) + name(c);
}
int main() {
  a(1, 2, 3, 4), b(1), b(1, 2, 'a'), c(Value<1>()), c(Value<1>(), Value<'a'>());
  d(Two<int, char>(), Many<int>()), e(1), f(1);
  int (*p)(int) = e, (*q)(int) = f;
  p(1), q(1), counted();
}
