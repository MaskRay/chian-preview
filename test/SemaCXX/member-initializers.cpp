// Initializers of bases and members.
// RUN: %S/Inputs/verify.py %s -std=c++20
struct A {
  A(int = 0);
  int x;
};
struct B : A {
  using T = A;
  int y, z;
  B() : A(1), y(1), T(2), y(2), z(3) {} // expected-error {{multiple initializations given for base}} expected-error {{multiple initializations given for non-static member 'y}}
};
struct U {
  union {
    int a;
    float b;
  };
  int c;
  U() : a(1), b(2) {} // expected-error {{initializing multiple members of union}}
  U(int) : a(1), c(2) {}
};
union W {
  int a;
  float b;
  W() : a(1), b(2) {} // expected-error {{initializing multiple members of union}}
};
struct D {
  D(int) : D(1, 2) {}
  D(int, int) : D() {}
  D() : D(1) {} // expected-error {{constructor for 'D' creates a delegation cycle}}
  D(char) : D(1) {}
};
int g();
int &gr();
const int &gc();
int &&gx();
A ga();
struct E {
  A a;
};
struct R {
  const int &r;
  R() : r(3) {} // expected-error {{reference member 'r' binds to a temporary object whose lifetime would be shorter than the lifetime of the constructed object}}
  R(int) : r(g()) {} // expected-error {{reference member 'r' binds to a temporary object whose lifetime would be shorter than the lifetime of the constructed object}}
  R(int, int) : r(gr()) {}
  R(char) : r(gc()) {}
  R(long) : r(gx()) {}
  R(const int &x, char) : r(x) {}
  R(double d) : r(d) {} // expected-error {{reference member 'r' binds to a temporary object whose lifetime would be shorter than the lifetime of the constructed object}}
  R(short, A a) : r(a.x) {}
  R(short) : r(ga().x) {} // expected-error {{reference member 'r' binds to a temporary object whose lifetime would be shorter than the lifetime of the constructed object}}
  R(A) : r(E{}.a.x) {} // expected-error {{reference member 'r' binds to a temporary object whose lifetime would be shorter than the lifetime of the constructed object}}
};
struct R2 {
  const A &a;
  R2() : a(1) {} // expected-error {{reference member 'a' binds to a temporary object whose lifetime would be shorter than the lifetime of the constructed object}}
  R2(int) : a{} {} // expected-error {{reference member 'a' binds to a temporary object whose lifetime would be shorter than the lifetime of the constructed object}}
  R2(B b) : a(b) {}
  R2(B &b, int) : a(b) {}
  R2(char) : a(ga()) {} // expected-error {{reference member 'a' binds to a temporary object whose lifetime would be shorter than the lifetime of the constructed object}}
  R2(long) : a(static_cast<const A &>(ga())) {} // expected-error {{reference member 'a' binds to a temporary object whose lifetime would be shorter than the lifetime of the constructed object}}
};
struct R3 {
  const int &r = 3;
  R3() {} // expected-error {{reference member 'r' binds to a temporary object whose lifetime would be shorter than the lifetime of the constructed object}}
};
struct R4 {
  const int &r = 3;
};
R4 r4{};
template <class... T> struct P : T... {
  P() : T()... {}
  P(int) : T()..., A(1) {} // expected-error {{multiple initializations given for base 'A}}
};
P<A> pa;
P<A> pb(1);
struct V : virtual A {
  V() : A(1), A(2) {} // expected-error {{multiple initializations given for base 'A}}
};
// Only constructors have them.
int no_constructor() : a(1) { return 0; } // expected-error {{only constructors take base initializers}}
template <class T> struct N : A {
  N() try : A(1) {} catch (...) {}
  N(int) : N() {}
  ~N() : A(1) {} // expected-error {{only constructors take base initializers}}
  int f() try : A(1) { return 0; } catch (...) { return 1; } // expected-error {{only constructors take base initializers}}
};
