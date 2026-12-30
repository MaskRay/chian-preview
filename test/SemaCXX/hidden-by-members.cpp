// Members hide those of a base with the same parameters that a using-declaration names.
// RUN: %S/Inputs/verify.py %s -std=c++20
template <class T>
concept Big = sizeof(T) > 1;
struct B {
  template <class T> static void a(T) = delete;
  template <Big T> static void b(T) = delete;
  template <class T>
  static void c(T)
    requires Big<T>
  = delete;
  template <class T>
    requires Big<T>
  static void d(T) = delete;
  template <class T> static void e(T) = delete;
  template <class T> void f(T) = delete;
  template <class T> static void g(T) = delete;
  static void h(int) = delete;
  template <class T> static void i(int) = delete;
  template <Big T> static void j(T) = delete;
  template <class T, int N> static void k(T) = delete;
};
struct D : B {
  using B::a, B::b, B::c, B::d, B::e, B::f, B::g, B::h, B::i, B::j, B::k;
  template <class T, class U = int> static void a(T);
  template <Big T> static void b(T);
  template <class T>
  static void c(T)
    requires Big<T>;
  template <class T>
    requires Big<T>
  static void d(T);
  template <class T>
  static void e(T)
    requires Big<T>;
  template <class T> void f(T);
  template <class T> static T g(T);
  template <class T> static void h(int);
  static void i(int);
  template <class T> static void j(T);
  template <class T, class U> static void k(T);
};
template <class X> struct E : B {
  using B::a, B::f;
  template <class T> static void a(T);
  template <class T> void f(T);
};
template <class X> struct BT {
  template <class T> static void a(T, X) = delete;
  template <class T> static X f(T) = delete;
};
template <class X> struct F : BT<X> {
  using BT<X>::a, BT<X>::f;
  template <class T> static void a(T, X);
  template <class T> static int f(T);
};
void f(D d, E<int> e) {
  D::a(1);
  D::b(1);
  D::c(1);
  D::d(1);
  D::e(1);
  d.f(1);
  D::g(1);
  D::h<int>(1);
  D::h(1); // expected-error {{call to deleted function 'h'}}
  D::i(1);
  D::i<int>(1); // expected-error {{call to deleted function 'i'}}
  D::j(1); // expected-error {{call to deleted function 'j'}}
  D::k<int, 1>(1); // expected-error {{no matching function for call to 'k'}}
  D::k<int, int>(1);
  e.a(1);
  e.f(1);
  F<int>::a(1, 2);
  F<int>::f(1);
}

