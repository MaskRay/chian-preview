// Conversion functions that are named without an object, also in the class template itself.
// RUN: %S/Inputs/verify.py %s -std=c++20
template <class T> struct X {
  operator int();
  operator T *();
  int f() { return operator int() + *operator T *(); }
};
template struct X<int>;
template <class T> struct Y : T {
  int f() { return this->operator int(); }
};
template struct Y<X<char>>;
template <class T> struct Z {
  operator T *();
  int f() { return operator T(); } // expected-error {{'operator int'}}
};
template struct Z<int>; // expected-note 0-1 {{requested here}}
struct S {
  operator int();
  void f() {
    operator int();
    operator int; // expected-error {{reference to non-static member function must be called}}
    operator char(); // expected-error {{use of undeclared 'operator char'}}
  }
};
void f(S s) {
  s.operator int();
  operator int(); // expected-error {{use of undeclared 'operator int'}}
}
// Not operator int().
template <class T> struct W : T {
  int f() { return S::operator long(); } // expected-error {{no member named 'operator long' in 'S'}}
};
