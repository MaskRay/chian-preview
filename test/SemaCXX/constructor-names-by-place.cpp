// Where the name of a class behind the class itself is no type
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
struct Y {
  struct Z {};
  Y();
  Y(int);
  int m;
};
struct D : Y {
  D();
  Y::Y inside; // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
};
template <class T> struct X {
  X();
  X(T);
  X<T *> *p;
  struct In {};
};
template <class T> struct E : X<T> {
  typename E::X m;
};
template <class T> struct S {};
template <> struct X<char> {
  X();
};
Y::Y *a1; // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
const Y::Y a2; // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
Y::Y &a3(Y::Y x, const Y::Y &y); // expected-error 3 {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
int a4 = sizeof(Y::Y); // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
S<Y::Y> a5; // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
S<X<int>::X> a6; // expected-error {{qualified reference to 'X' is a constructor name rather than a type in this context}}
S<X<int>::X<int>> a7; // expected-error {{qualified reference to 'X' is a constructor name rather than a template name in this context}}
D::Y a8;
D::Y::Y a9; // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
E<int>::X b1;
E<int>::X<int> b2;
E<int>::X<int>::X b3; // expected-error {{qualified reference to 'X' is a constructor name rather than a type in this context}}
X<char>::X b4; // expected-error {{qualified reference to 'X' is a constructor name rather than a type in this context}}
X<char>::X<char> b5; // expected-error {{qualified reference to 'X' is a constructor name rather than a template name in this context}}
typedef Y::Y b6; // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
using b7 = Y::Y; // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
using b8 = X<int>::X; // expected-error {{qualified reference to 'X' is a constructor name rather than a type in this context}}
void f() {
  Y::Y(1); // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
  Y::Y(); // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
  (Y::Y)1; // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
  new Y::Y; // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
  new Y::Y(1); // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
  Y::Y c(1); // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
  static_cast<Y::Y>(1); // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
  Y::Y::Z z;
  Y::Y{}; // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
  Y::Y *p = 0; // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
  X<int>::X(1); // expected-error {{qualified reference to 'X' is a constructor name rather than a type in this context}}
  X<int>::X<int>(1); // expected-error {{qualified reference to 'X' is a constructor name rather than a template name in this context}}
}
Y::Y() {}
Y::Y(int) {}
D::D() {}
template <class T> X<T>::X() {}
template <class T> X<T>::X(T) {}
struct F {
  friend Y::Y; // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
  friend struct Y::Y;
  friend class X<int>::X<int>;
  friend Y::Y(int);
  friend Y::Y::Y();
};
using Y2 = Y;
Y2::Y b9; // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
Y::Y::Y c2; // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
template <class T> void g() {
  typename X<T>::X c;
  typename X<T>::template X<int> d;
  Y::Y e; // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
  X<int>::X h; // expected-error {{qualified reference to 'X' is a constructor name rather than a type in this context}}
}
template <class T> struct G {
  G::G *a; // expected-error {{qualified reference to 'G' is a constructor name rather than a type in this context}}
  G<T>::G *b; // expected-error {{qualified reference to 'G' is a constructor name rather than a type in this context}}
  typename G::G *c;
  void k() {
    G::G *d; // expected-error {{qualified reference to 'G' is a constructor name rather than a type in this context}}
    G<T>::G<T> *e; // expected-error {{qualified reference to 'G' is a constructor name rather than a template name in this context}}
  }
};
template <class T> G<T>::G *h1();
int h3(Y::Y); // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
int h4(int, Y::Y::Y); // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
auto h5() -> Y::Y; // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
void h6() {
  try {
  } catch (Y::Y) { // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
  }
  for (Y::Y i;;) { // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
  }
  if (Y::Y *p = 0) { // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
  }
  auto l = [](Y::Y) {}; // expected-error {{qualified reference to 'Y' is a constructor name rather than a type in this context}}
}
struct H : Y::Y, X<int>::X {};
struct I : X<int>::X<int> {};
int after;
