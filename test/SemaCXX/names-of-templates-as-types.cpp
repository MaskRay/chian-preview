// RUN: %S/Inputs/verify.py %s -std=c++20
// The name of a class template where only a type can be, in templates that nothing instantiates.
template <class T> struct X {
  X(T);
  using Own = X;
  template <class U> using Pointer = X *;
  template <class U = X> struct Nested;
};
namespace n {
template <class T> struct K {};
} // namespace n
template <class T> template <class U> struct X<T>::Nested : X {};

template <class T> using a1 = X; // expected-error {{use of class template 'X' requires template arguments}}
template <class T> using a2 = X *; // expected-error {{use of class template 'X' requires template arguments}}
template <class T> using a3 = X<T> (*)(int);
template <template <class> class Y> struct A {
  template <class T> using a = Y; // expected-error {{use of template template parameter 'Y' requires template arguments}}
  template <class T> using b = Y<T>;
};

template <class T> struct B1 : X {}; // expected-error {{expected class name}}
template <class T> struct B2 : n::K {}; // expected-error {{expected class name}}
template <class T> struct B3 : n::K<T>, X<T>::Own {};

template <class T = X> struct C1 {}; // expected-error {{use of class template 'X' requires template arguments}}
template <template <class> class Y = X, class T = Y<int>> struct C2 {};

template <class T> void f() { X x(1); }
