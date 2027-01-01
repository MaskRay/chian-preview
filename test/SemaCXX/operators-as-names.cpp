// The names of operators, conversions and destructors are those of functions only.
// RUN: %S/Inputs/verify.py %s -std=c++20
struct A {
  operator double; // expected-error {{'operator double' cannot be the name of a variable or data member}}
  __complex__ operator float; // expected-error {{'operator float' cannot be the name of a variable or data member}}
  int operator+; // expected-error {{'operator+' cannot be the name of a variable or data member}}
  static int operator()[2]; // expected-error {{'operator()' cannot be the name of a variable or data member}}
  int x;
};
struct B {
  int ~B; // expected-error {{'~B' cannot be the name of a variable or data member}}
};
struct P {};
int P::operator-; // expected-error {{'operator-' cannot be the name of a variable or data member}}
int operator*; // expected-error {{'operator*' cannot be the name of a variable or data member}}
typedef int operator/; // expected-error {{typedef name must be an identifier}}
void parameter(P operator int); // expected-error {{'operator int' cannot be the name of a parameter}}
template <class T> int operator%; // expected-error {{'operator%' cannot be the name of a variable or data member}}
template <class T> T P::operator%; // expected-error {{'operator%' cannot be the name of a variable or data member}}
template <> int operator%<int>; // expected-error {{'operator%' cannot be the name of a variable or data member}}
template <class T> struct Members {
  template <class U> int operator%; // expected-error {{'operator%' cannot be the name of a variable or data member}}
  template <class U> static int operator^; // expected-error {{'operator^' cannot be the name of a variable or data member}}
};
template <class T> struct Holder {
  A a;
  Holder(A x) : a(x) {}
};
void conversions(A a) {
  Holder<int> h = A();
  double d = a; // expected-error {{no viable conversion from 'A' to 'double'}}
  a.x = 1;
  a.P::operator int(); // expected-error {{}}
}
typedef int Function(int);
struct Valid {
  Function operator+, operator*;
  int operator-(int);
  operator int();
};
template <class T> struct Open {
  typedef T Type(int);
};
struct AlsoValid {
  Open<int>::Type operator+;
};
int valid(Valid v, AlsoValid w) { return v + 1 + v * 2 + (v - 3) + (w + 4); }

// Punctuators that are no operators, or that cannot be overloaded.
struct NoOperators {
  int operator.();     // expected-error {{expected a type}}
  int operator.*(int); // expected-error {{expected a type}}
  int operator?(int);  // expected-error {{expected a type}}
  int operator...();   // expected-error {{expected a type}}
};
int operator:(A, A); // expected-error {{expected a type}}
int operator#(A, A); // expected-error {{expected a type}}
