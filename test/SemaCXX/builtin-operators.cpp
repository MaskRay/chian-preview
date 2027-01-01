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
namespace several_conversions {
struct Number { operator int() const; operator long() const; };
struct Pointer { operator int *() const; explicit operator int() const; };
struct Null { operator decltype(nullptr)() const; };
struct Float { operator float() const; operator int *() const; };
void f(Number n, Pointer p, Null z, Float x, int i) {
  (void)-n; // expected-error {{ambiguous}}
  (void)(n - 1); // expected-error {{ambiguous}}
  (void)(1 ? n : 1);
  (void)-p; // expected-error {{invalid argument type}}
  (void)*z; // expected-error {{}}
  (void)~x; // expected-error {{}}
  (void)(x % 2); // expected-error {{}}
  (void)(1 << x); // expected-error {{}}
  i -= p; // expected-error {{}}
}
} // namespace several_conversions
// A conversion function template can give the type of the function on the other side.
namespace addresses_of_functions {
struct Any { template <class T> operator T *() const; };
int only(int);
int overloaded(int); // expected-note 0+{{}}
int overloaded(long); // expected-note 0+{{}}
void test(Any any, bool b) {
  (void)(any == &only), (void)(&only != any), (void)(b ? any : &only);
  (void)(any == &overloaded); // expected-error {{}}
}
} // namespace addresses_of_functions

// [over.built]: there are operators for all pointers, and the template converts to each.
namespace conversions_to_all_pointers {
struct A {
  template <class T> operator T *() const;
  operator char *() const;
};
void f(A a, const char *p) {
  (void)(a < a); // expected-error {{ambiguous}}
  (void)*a; // expected-error {{ambiguous}}
  (void)a[1]; // expected-error {{ambiguous}}
  (void)(a == p);
  (void)(p - a);
}
} // namespace conversions_to_all_pointers
// [over.match.oper]/11: the null pointer that a class converts to does not become a pointer to be compared with < or <=>.
namespace null_pointers {
struct Null { operator decltype(nullptr)(); };
struct Pointer { operator const int *(); };
void equal(Null n, Pointer p, int *q) { (void)(n == n), (void)(n == p), (void)(p != n), (void)(q == n); }
bool less1(Null n, Pointer p) { return n < p; } // expected-error {{invalid operand}}
bool less2(Null n, int *q) { return q >= n; } // expected-error {{invalid operand}}
bool less3(Null n) { return n > n; } // expected-error {{invalid operand}}
} // namespace null_pointers
