// A member of a class hides those of its bases, but not of another object of such a base.
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
struct V { int f(); int x; };
struct W { int g(); int y; static int s; enum { e }; typedef int T; };
struct B : public virtual V, public W { int f(); int x; int g(); int y; int s; int e; typedef int T; };
struct C : public virtual V, public W {};
struct D : public B, public C {};
void t1(D &d) { d.y++; } // expected-error {{member 'y' found in multiple base classes of different types}}
void t2(D &d) { d.g(); } // expected-error {{member 'g' found in multiple base classes of different types}}
void t3(D &d) { d.x++; d.f(); }
void t4(D &d) { d.s++; } // expected-error {{member 's' found in multiple base classes of different types}}
void t5(D &d) { d.e; } // expected-error {{member 'e' found in multiple base classes of different types}}
D::T t6;
int (D::*t8)() = &D::f;
struct V2 : virtual V { int x; }; struct V3 : virtual V { int f(); }; struct V4 : V2, V3 {};
void t9(V4 &v) { v.x = 1; v.f(); }
struct P { int p; }; struct P1 : P {}; struct P2 : P1 { int p; }; struct P3 : P2 {};
void t10(P3 &v) { v.p = 1; }
struct Q1 : virtual P1 { int p; }; struct Q2 : P1 {}; struct Q3 : Q1, Q2 {}; struct Q4 : Q1, virtual P1 {}; struct Q5 : Q1, virtual P2 {};
void t11(Q3 &v) { v.p = 1; } void t12(Q4 &v) { v.p = 1; } // expected-error {{member 'p' found in multiple base classes of different types}}
void t13(Q5 &v) { v.p = 1; } // expected-error {{member 'p' found in multiple base classes of different types}}
template <class T> struct H1 : T { int p; }; template <class T> struct H2 : H1<T>, T {};
struct H3 : H1<P>, P1 {}; void t14(H3 &v) { v.p = 1; } // expected-error {{member 'p' found in multiple base classes of different types}}
struct R1 : virtual P1 {}; struct R2 : R1 { int p; }; struct R3 : R1 {}; struct R4 : R2, R3 {}; void t15(R4 &r) { r.p = 1; }
