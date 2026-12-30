// RUN: %S/Inputs/verify.py %s -std=c++17
// RUN: %S/Inputs/verify.py %s -std=c++17 -fnew-frontend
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
