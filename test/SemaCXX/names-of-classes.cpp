// RUN: %S/Inputs/verify.py %s -std=c++20
// Members with the name of their class, and parameters that need typename.
struct X1 {
  enum X1 {}; // expected-error {{member 'X1' has the same name as its class}}
};
struct X2 {
  struct X2; // expected-error {{member 'X2' has the same name as its class}}
};
struct X3 {
  struct X3 {}; // expected-error {{member 'X3' has the same name as its class}}
};
struct X4 {
  template <class T> struct X4; // expected-error {{member 'X4' has the same name as its class}}
};
struct X5 {
  template <class T> static int X5; // expected-error {{member 'X5' has the same name as its class}}
};
struct X6 {
  template <class T> using X6 = int; // expected-error {{member 'X6' has the same name as its class}}
};
struct X7 {
  friend struct X7;
  template <class T> friend struct Y7;
  struct X7 *p;
  X7 *q;
  enum class E { X7 };
};
struct B {
  int D1;
  void D2();
  typedef int D3;
  template <class T> void D4();
};
struct D1 : B {
  using B::D1;
};
struct D2 : B {
  using B::D2; // expected-error {{member 'D2' has the same name as its class}}
};
struct D3 : B {
  using B::D3; // expected-error {{member 'D3' has the same name as its class}}
};
struct D4 : B {
  using B::D4; // expected-error {{member 'D4' has the same name as its class}}
};
namespace N {
struct X8 {
  X8(int);
};
} // namespace N
struct X8 : N::X8 {
  using N::X8::X8;
};
X8 x8(3);
template <class T> struct A1 {
  template <class U> struct A1; // expected-error {{member 'A1' has the same name as its class}}
};
template <class T> struct A2 {
  template <class U> friend struct A2;
  template <class U> A2(U);
  A2(A2 *);
};
template <class T> struct A3 : T {
  using T::A3;
};
struct C3 {
  int A3;
};
A3<C3> a3;
A1<int> a1;
A2<int> a2(3);
template <class T> void f1(T::type) {} // expected-error {{missing 'typename' prior to dependent type name 'T::type}}
template <class T> void f2(typename T::type) {}
template <class T> int v1(T::type);
struct X9 {
  template <class T> void f(T::type);
  template <class T> void g(T::type, int);
};
template <class T> void X9::f(T::type) {}
