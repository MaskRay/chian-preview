// RUN: %S/Inputs/verify.py %s -std=c++20
// Destructors that cannot be called: temporaries
class P { ~P(); public: P(); int m; friend void ok(); };
P make(); void take(P); void ref(const P &);
void g() { make(); } // expected-error {{temporary of type 'P' has private destructor}}
void h() { ref(make()); } // expected-error {{temporary of type 'P' has private destructor}}
void i() { P(); } // expected-error {{temporary of type 'P' has private destructor}}
void j() { P p; } // expected-error {{variable of type 'P' has private destructor}}
void k() { take(make()); } // expected-error {{temporary of type 'P' has private destructor}}
int s = sizeof(make()); // expected-error {{temporary of type 'P' has private destructor}}
int u = sizeof(P()); // expected-error {{invalid application of 'sizeof' to a function type}}
using T = decltype(make());
void ok() { make(); P(); P p; }
class Q { protected: ~Q(); }; struct R : Q { R() {} }; struct S { Q q; S() {} }; // expected-error {{field of type 'Q' has protected destructor}}
void l() { delete new P; } // expected-error {{calling a private destructor of class 'P}}
template <class X> auto f(X) -> decltype(ref(make()), 1); int f(...); int v = f(1); // expected-error {{temporary of type 'P' has private destructor}}
