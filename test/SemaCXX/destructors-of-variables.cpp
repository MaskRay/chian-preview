// RUN: %S/Inputs/verify.py %s -std=c++20
// Destructors that cannot be called: variables, fields, bases
class P { ~P(); public: P(); int m; };
class D { public: D(); ~D() = delete; };
class T { ~T() = default; public: T(); };
P g1; // expected-error {{variable of type 'P' has private destructor}}
D g2; // expected-error {{attempt to use a deleted function}}
T g3; // expected-error {{variable of type 'T' has private destructor}}
P g4[2]; // expected-error {{temporary of type 'P' has private destructor}}
extern P e;
static P g5; // expected-error {{variable of type 'P' has private destructor}}
void f() {
  P a; // expected-error {{variable of type 'P' has private destructor}}
  D b; // expected-error {{attempt to use a deleted function}}
  T c; // expected-error {{variable of type 'T' has private destructor}}
  static P d; // expected-error {{variable of type 'P' has private destructor}}
  extern P x;
  P *p = 0;
  P arr[3]; // expected-error {{temporary of type 'P' has private destructor}}
  thread_local P tl; // expected-error {{variable of type 'P' has private destructor}}
}
void p(P x) {}
void pd(D x);
struct M { P p; D d; T t; P a[2]; };
void m() { M m; } // expected-error {{call to implicitly-deleted default constructor of 'M}}
struct N { N() {} P p; }; // expected-error {{field of type 'P' has private destructor}}
struct O { O() {} T t; }; // expected-error {{field of type 'T' has private destructor}}
struct B1 : P { B1() {} }; // expected-error {{base class 'P' has private destructor}}
struct B2 : virtual P { B2() {} }; // expected-error {{base class 'P' has private destructor}}
struct B3 : D { };
// A destructor that does nothing is potentially invoked too.
struct B4 : T { B4() {} }; // expected-error {{base class 'T' has private destructor}}
struct B5 : virtual T { B5() {} }; // expected-error {{base class 'T' has private destructor}}
struct B6 : T { ~B6() {} }; // expected-error {{base class 'T' has private destructor}}
struct B7 : virtual T { ~B7() {} }; // expected-error {{base class 'T' has private destructor}}
struct O2 { T t; ~O2() {} }; // expected-error {{field of type 'T' has private destructor}}
P *np = new P;
P *npa = new P[3]; // expected-error {{temporary of type 'P' has private destructor}}
D *nd = new D[2]; // expected-error {{attempt to use a deleted function}}
const P &lr = P(); // expected-error {{temporary of type 'P' has private destructor}}
