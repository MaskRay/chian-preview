// RUN: %S/Inputs/verify.py %s -std=c++20
// A derived class can use protected members only of objects of its own, and protected constructors only for its base.
struct M {
protected:
  int x;
  static int s;
  enum { e };
  typedef int T;
  M(int = 0);
  M(const M &);
  M &operator=(const M &);
  ~M();
  void f();
  static void sf();
  template <class U> void t(U);
  operator int();
  friend void ff(M &);
};
void ff(M &m) { M n(m); n.x = 1; }

struct D : M {
  D() {}
  D(int i) : M(i) {}
  D(const D &d) : M(d) {}
  D &operator=(const D &d) { M::operator=(d); x = d.x; return *this; }
  ~D() { this->M::~M(); }
  using M::M;
  void own(D &d) {
    d.x, d.f(), d.M::f(), d.t(1), this->M::x, M::x = 1, M::f(), M::t(1), (int)d, sizeof(M::x);
    &D::x, &D::f, M::s, M::sf(), e;
    T t;
    [&] { d.x, x, M::f(), [this] { f(); }; };
    [](D &d) { d.x, d.f(); };
    struct Local { void g(D &d) { d.x, d.f(); } };
  }
  void other(M &m, M *p) {
    m.s, m.sf();
    m.x; // expected-error {{'x' is a protected member of 'M'}}
    m.f(); // expected-error {{'f' is a protected member of 'M'}}
    m.t(1); // expected-error {{'t' is a protected member of 'M'}}
    (int)m; // expected-error {{'operator int' is a protected member of 'M'}}
    static_cast<M &>(*this).f(); // expected-error {{'f' is a protected member of 'M'}}
    &M::x; // expected-error {{'x' is a protected member of 'M'}}
    new M(1); // expected-error {{calling a protected constructor of class 'M'}}
    delete p; // expected-error {{calling a protected destructor of class 'M'}}
    [&] { m.x; }; // expected-error {{'x' is a protected member of 'M'}}
  }
  struct Inner { void g(D &d) { d.x, d.f(); } };
  friend void fr(D &d) { d.x, d.f(); }
  friend struct F;
};
struct F { void g(D &d) { d.x, d.f(); } };
struct E : D {
  void g(E &e, D &d) {
    e.x;
    d.x; // expected-error {{'x' is a protected member of 'M'}}
  }
};

template <class T> struct B {
protected:
  B();
  B(T);
  B(const B &) = default;
  B &operator=(const B &) = default;
  ~B();
  T v;
  void set(T);
};
template <class T> struct C : B<T> {
  using B<T>::B;
  C(T *t) : B<T>(*t) { this->v = *t, B<T>::set(*t), this->B<T>::set(*t); }
  C(const C &) = default;
  C &operator=(const C &) = default;
  void g(C &c) { c.v, c.set(1); }
};
void use(int *p) { C<int> c(p), d(c); c = d; c.g(d); }

// Which f is meant takes a conversion of the object.
template <int> struct P { virtual void g(); protected: void f(); };
struct Both : P<0>, P<1> { void g() override { P<0>::f(), P<1>::f(), this->P<0>::f(); } };

struct V { protected: V(int); };
struct V1 : virtual V { V1() : V(1) {} };
struct V2 : V1 { V2() : V(2) {} };

// A protected base makes its public members protected, so they need an object of the class that uses them, too.
namespace protected_bases {
struct A { int i; int f(); static int s; };
struct B : protected A {};
struct C : B {
  int g(C *c) { return c->i + c->f() + c->B::i; }
  int h(B *b) { return b->s; }
  int i1(B *b) { return b->i; } // expected-error {{'i' is a protected member of}}
  int i2(B *b) { return b->f(); } // expected-error {{'f' is a protected member of}}
  friend int i3(B *b) { return b->i; } // expected-error {{'i' is a protected member of}}
  int A::*i4() { return &B::i; } // expected-error {{'i' is a protected member of}}
  int A::*i5() { return &C::i; }
};
} // namespace protected_bases

// A friend of the class of the object may name a protected member by a base in between, too.
namespace friends_name_bases {
struct A { int i; int f(); };
struct B : protected A {};
struct C : B { friend int f(C *c); friend int g(B *b); };
int f(C *c) { return c->B::i + c->B::f() + c->i; }
int g(B *b) { return b->B::i; } // expected-error {{'i' is a protected member of}}
int h(C *c) { return c->B::i; } // expected-error {{'i' is a protected member of}}
} // namespace friends_name_bases
