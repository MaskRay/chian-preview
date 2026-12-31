// Partial specializations of a member template that the arguments of the class make the same.
// RUN: %S/Inputs/verify.py %s -std=c++20
template <class T, class U> struct S {
  template <class X, class Y> struct A;
  template <class Y> struct A<T, Y>;
  template <class Y> struct A<T, Y> {};
  template <class Y> struct A<U, Y> {}; // expected-error {{class template partial specialization 'A<int, Y>' cannot be redeclared}}
};
S<int, long> different;
S<int, long>::A<int, char> a;
S<int, long>::A<long, char> b;
S<int, int> *unused;
S<int, int> same;
