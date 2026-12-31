// Mangled names with expansions whose elements come from an alias, and with qualified names of functions.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
namespace std {
template <class T> T &&declval();
template <class T> constexpr int num = 1;
} // namespace std
using std::declval, std::num;
int call(...);
template <class T> struct P {
  typedef double type;
  static const bool value = true;
};
template <class T> struct R {
  R(int = 0) {}
};
template <class... T> using Right = decltype((typename P<T>::type(0) + ...));
template <class... T> using Left = decltype((... + typename P<T>::type(0)));
template <class... T> using LeftInit = decltype((1 - ... - typename P<T>::type(0)));
template <class... T> using RightInit = decltype((typename P<T>::type(0) - ... - 1));
template <class... T> using All = decltype((P<T>::value && ...));
template <class... T> using Call = decltype(call(T(0)...));
template <int... N> using Values = decltype((N + ... + 0));

template <class T, class U> void known(R<Right<T, U>>, R<Left<T, U, T>>, R<LeftInit<T, U>>, R<RightInit<T, U>>) {}
template <class T, class U> void one(R<Right<T>>, R<LeftInit<T>>, R<Call<T>>, R<Call<R<T>, U *>>) {}
template <class T, class... U> void open(R<Right<U...>>, R<Left<U...>>, R<All<R<U>...>>, R<Call<R<U> *...>>) {}
template <class T, class... U> void both(R<Right<T, U...>>, R<Left<U..., T>>, R<RightInit<T, U...>>) {}
template <class T> void none(R<decltype(T() + sizeof(All<>))>, R<decltype(T() + sizeof(Values<sizeof(T), 3>))>) {}
template void known<int, long>(R<double>, R<double>, R<double>, R<double>);
template void one<int, long>(R<double>, R<double>, R<int>, R<int>);
template void open<int, long>(R<double>, R<double>, R<const bool>, R<int>);
template void both<int, long>(R<double>, R<double>, R<double>);
template void none<int>(R<unsigned long>, R<unsigned long>);

template <class T> R<decltype(declval<T>() + num<T>)> unqualified(T) { return {}; }
template <class T> R<decltype(std::declval<T>() + std::num<T>)> qualified(T) { return {}; }
template R<int> unqualified<int>(int);
template R<int> qualified<int>(int);
// A lambda names its parameters, also those of its templates.
template <class> struct Box {};
template <class, int> struct Sized {};
inline auto takes_templates = []<template <class> class A, template <class T, int> class... B>(A<int>, B<A<int>, 1>...) {};
int main() { takes_templates(Box<int>(), Sized<Box<int>, 1>()); }
