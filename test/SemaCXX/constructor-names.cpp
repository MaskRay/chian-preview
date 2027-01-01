// RUN: %S/Inputs/verify.py %s -std=c++17
// The name of a class after itself is its constructor
template <typename T> struct X {
  X<T *> *ptr;
  struct In {};
};
X<int> x;
X<float>::X<int> xi = x; // expected-error {{qualified reference to 'X' is a constructor name rather than a template name in this context}}
void f() {
  X<float>::X<int> xi2 = x; // expected-error {{qualified reference to 'X' is a constructor name rather than a template name in this context}}
  typename X<float>::X<int> xi3 = x;
  X<float>::X xi4; // expected-error {{qualified reference to 'X' is a constructor name rather than a type in this context}}
  typename X<float>::X xi5;
  struct X<float>::X xi6;
  class X<float>::X<int> xi7;
}
struct Y {
  struct Z {};
};
Y::Y y1; // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
typename Y::Y y2;
struct Y::Y y3;
Y::Y::Z y4;
struct W : Y::Y {};
X<float>::X::In in;
X<float>::X<int>::In in2;
template <class T> void g() {
  typename X<T>::X a;
  typename X<T>::template X<int> b;
}
template void g<int>();

// The name of a destructor is that of the class.
namespace destructor_names {
struct Other {};
struct A {
  ~A();
  struct Nested { ~A(); }; // expected-error {{expected the class name after '~' to name the enclosing class}}
};
struct B : A { ~A(); };    // expected-error {{expected the class name after '~' to name the enclosing class}}
struct C { ~Other() {} };  // expected-error {{expected the class name after '~' to name the enclosing class}}
struct D { ~Missing(); };  // expected-error {{undeclared identifier 'Missing' in destructor name}}
struct { ~Missing(); } x;  // expected-error {{undeclared identifier 'Missing' in destructor name}}
A::~Other() {}             // expected-error {{expected the class name after '~' to name the enclosing class}}
template <class T> struct E { ~E<T>(); };
template <class T> struct E<T *> { ~E(); };
template <> struct E<int> { ~T(); }; // expected-error {{undeclared identifier 'T' in destructor name}}
template <class T> E<T>::~E() {}
template <class T> E<T *>::~E<T *>() {}
struct F { friend A::~A(); };
// The class in front of the name is not known.
template <class T> struct G {
  friend T::~T();
  friend E<T>::~E();
private:
  int i;
};
struct H {
  G<H> *g;
  ~H() { g->i = 1; }
};
template <class T> struct I {
  friend T::Nested::~Nested();
  friend T::template Inner<int>::~Inner();
};
} // namespace destructor_names

// Before C++20 the parenthesis behind "explicit" can belong to the declarator.
namespace parenthesized_after_explicit {
struct C { explicit (C)(int); explicit (operator int)() const; };
template <class T> struct S { explicit (S)(T); explicit (S<T>)(T, T); };
C::C(int) {}
void f() { C c(1); S<int> s(1), t(1, 2); int i = static_cast<int>(c); }
C copy = 1; // expected-error {{no viable conversion}}
}
