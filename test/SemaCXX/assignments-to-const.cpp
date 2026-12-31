// What an assignment names as const: a variable, a member, a function that returns it, or this.
// RUN: %S/Inputs/verify.py %s -std=c++20
struct S {
  int x;
  const int c;
  mutable int m;
  int a[2];
  static const int s;
};
struct B {
  int a, b;
};
const int array[2] = {};
const S &returnsConst();
const S *pointsToConst();
void variables(const int i, const int &r, const int *p, int *const q) {
  i = 1;        // expected-error {{cannot assign to variable 'i' with const-qualified type 'const int'}}
  ++r;          // expected-error {{cannot assign to variable 'r' with const-qualified type 'const int &'}}
  *p = 1;       // expected-error {{read-only variable is not assignable}}
  p[1] = 1;     // expected-error {{read-only variable is not assignable}}
  q = 0;        // expected-error {{cannot assign to variable 'q' with const-qualified type 'int *const'}}
  array[1] = 1; // expected-error {{cannot assign to variable 'array' with const-qualified type 'const int[2]'}}
}
void members(S &s, const S &t, const S *p) {
  s.c = 1;    // expected-error {{cannot assign to non-static data member 'c' with const-qualified type 'const int'}}
  s.s = 1;    // expected-error {{cannot assign to static data member 's' with const-qualified type 'const int'}}
  S::s = 1;   // expected-error {{cannot assign to variable 's' with const-qualified type 'const int'}}
  t.a[1] = 1; // expected-error {{cannot assign to variable 't' with const-qualified type 'const S &'}}
  p->x = 1;   // expected-error {{cannot assign to variable 'p' with const-qualified type 'const S *'}}
  returnsConst().x = 1; // expected-error {{cannot assign to return value because function 'returnsConst' returns a const value}}
  pointsToConst()->x = 1; // expected-error {{cannot assign to return value because function 'pointsToConst' returns a const value}}
  t.m = p->m = 1;
}
struct D : B {
  int x;
  void f() const {
    x = 1;       // expected-error {{cannot assign to non-static data member within const member function 'f'}}
    this->a = 1; // expected-error {{cannot assign to non-static data member within const member function 'f'}}
  }
};
void lambdas(int i, const int j) {
  [i] { i = 1; };           // expected-error {{cannot assign to a variable captured by copy in a non-mutable lambda}}
  [j]() mutable { j = 1; }; // expected-error {{cannot assign to variable 'j' with const-qualified type 'const int'}}
  [i]() mutable { i = 1; };
}
struct L {
  int x;
  void f(S s) const {
    [this] { x = 1; }; // expected-error {{cannot assign to non-static data member within const member function 'f'}}
    [s] { s.x = 1; };  // expected-error {{read-only variable is not assignable}}
  }
};
struct W {
  int a;
  int : 3;
  int b;
  B c;
  mutable int m;
};
void bindings(const W &w, const D &d) {
  auto &[a, b, c, m] = w;
  b = 1;   // expected-error {{cannot assign to variable 'b' with const-qualified type 'const int'}}
  c.a = 1; // expected-error {{cannot assign to variable 'c' with const-qualified type 'const B'}}
  m = 1;
  auto &[e, f] = array;
  f = 1; // expected-error {{cannot assign to variable 'f' with const-qualified type 'const int'}}
}
