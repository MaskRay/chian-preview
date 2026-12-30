// Only an instance of a constructor says whether an initializer that depends on parameters is for a base, and what has none.
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
struct X {
  struct Y {
    template <class T> Y(T x) : X(x) {} // expected-error {{type 'X' is not a direct or virtual base of 'X::Y'}}
  };
};
struct B { B(int); B(); };
struct Z {
  template <class T> Z(T) : B(1) {} // expected-error {{type 'B' is not a direct or virtual base of 'Z'}}
  template <class T> Z(T, int) : B() {} // expected-error {{type 'B' is not a direct or virtual base of 'Z'}}
  template <class T> Z(T t, int, int) : B(t, 1) {}
  template <class T> Z(T *t, int, int, int) : T(1) {}
  template <class T> Z(T *t, long, int, int) : B{t} {}
  template <class T> Z(T *t, long, int, long) : B{t->x} {}
};
template <class T> struct W {
  W(T t) : B(t) {}
};
template <class T> struct V : T {
  V() : B(1) {}
  V(T t) : B(t) {}
};
template <class T> struct U : V<T>, X {
  U() : B(1) {}
  U(T t) : B(t) {}
};
X::Y y(1);
struct NoDefault { NoDefault(int); };
struct R : NoDefault, B {
  int &r;
  const int c;
  template <class T> R(T t) : T(1) {}
  template <class T> R(T t, int) : X(t), r(1) {} // expected-error {{non-const lvalue reference to type 'int' cannot bind to a temporary of type 'int'}} // expected-error {{type 'X' is not a direct or virtual base of 'R'}}
  template <class T> R(T t, long) : r(t) {}
  template <class T> R(T t, char) : B(t), r(t), c(t) {}
  template <class... T> R(char, T... t) : T(t)... {}
  template <class... T> R(char, char, T... t) : B(t...), r(t...), c(3) {}
  template <class... T> R(char, char, char, T... t) : X(t...) {}
  template <class... T> R(char, char, char, char, T... t) : X(undeclared), Q(2), r(undeclared2) {} // expected-error {{member initializer 'Q' does not name a non-static data member or base class}} // expected-error {{use of undeclared identifier 'undeclared'}} // expected-error {{use of undeclared identifier 'undeclared2'}}
};
void f() { R a(X{}, 1); }
