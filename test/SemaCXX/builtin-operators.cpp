// RUN: %S/Inputs/verify.py %s -std=c++20
// Builtin operators for members and enumerations.
struct A {};
struct R {
  operator const A *();
};
struct B : R {
  operator A *();
};
struct C : B {};
void foo(C c, int A::*pmf) { int i = c->*pmf; } // expected-error {{use of overloaded operator '->*' is ambiguous}}
struct A1 {
  int m;
};
struct A2 : A1 {};
struct P {
  operator A2 *() const;
};
int use(P p, int A1::*m) { return p->*m; }
struct Q {
  operator int A1::*() const;
};
int use2(A1 *p, Q q) { return p->*q; }
int use3(A2 *p, Q q) { return p->*q; }
int use4(P p, Q q) { return p->*q; }
struct T {
  int x;
};
void fn();
struct M {
};
enum E1 { one };
enum E2 { two };
struct S {
  int v;
};
template <typename T> S operator<=(E1, T);
template <typename T> S operator<=(T, E1);
S operator>=(E1, E1);
S operator>=(E1, const E2);
extern S t1;
extern decltype(one >= one) t1;
extern decltype(one >= two) t1;
extern bool t2;
extern decltype(one <= one) t2;
extern S t3;
extern decltype(one <= two) t3;
extern decltype(two <= one) t3;
template <class T> S operator==(T, T);
extern bool t4;
extern decltype(one == one) t4;
extern decltype(one == 0) t4;
enum class EC { a };
extern decltype(EC::a == EC::a) t4;
template <class T> S operator+(T, int);
extern int t5;
extern decltype(one + 1) t5; // expected-error {{redeclaration of 't5' with a different type:}}
extern S t6;
extern decltype(EC::a + 1) t6;
