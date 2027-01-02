// Names that two bases have
// RUN: %S/Inputs/verify.py %s -std=c++20
struct A1 {
  int m;
  void f();
  static int s;
  typedef int T;
  enum { e };
  struct N {};
  int x;
};
struct A2 {
  int m;
  void f(int);
  static int s;
  typedef int T;
  enum { e2 };
  struct N {};
  void x();
};
struct B : A1, A2 {
  T t;
  int g() {
    return e + e2;
  }
  int h() {
    return m; // expected-error {{member 'm' found in multiple base classes of different types}}
  }
  int i() {
    return this->m; // expected-error {{member 'm' found in multiple base classes of different types}}
  }
  void j() {
    s = 1; // expected-error {{member 's' found in multiple base classes of different types}}
    A1::m = 1;
    (void)B::m; // expected-error {{member 'm' found in multiple base classes of different types}}
  }
  N n; // expected-error {{member 'N' found in multiple base classes of different types}}
  int k = m; // expected-error {{member 'm' found in multiple base classes of different types}}
  using A1::x;
  int l() {
    return x;
  }
  B() : N() { // expected-error {{member 'N' found in multiple base classes of different types}}
  }
};
void out(B b) {
  b.m; // expected-error {{member 'm' found in multiple base classes of different types}}
  b.x;
  b.A1::m;
  &B::m; // expected-error {{member 'm' found in multiple base classes of different types}}
  &B::x;
  &B::f; // expected-error {{member 'f' found in multiple base classes of different types}}
  B::T t;
  B::N n; // expected-error {{member 'N' found in multiple base classes of different types}}
  (void)B::s; // expected-error {{member 's' found in multiple base classes of different types}}
  b.f(); // expected-error {{member 'f' found in multiple base classes of different types}}
}
struct V {
  virtual void v();
  int i;
  static int st;
};
struct V1 : virtual V {
  void v();
};
struct V2 : virtual V {};
struct V3 : V1, V2 {
  void t() {
    v();
    i = 1;
    st = 1;
  }
};
struct W1 : V {};
struct W2 : V {};
struct W3 : W1, W2 {
  void t() {
    st = 1;
  }
};
template <class T> struct P1 {
  int m;
  void f(T);
  T q;
};
template <class T> struct P2 {
  int m;
  void f(T);
};
struct C : P1<int>, P2<int> {
  int t() {
    return m + q; // expected-error {{member 'm' found in multiple base classes of different types}}
  }
  void u() {
    f(1); // expected-error {{member 'f' found in multiple base classes of different types}}
  }
};
template <class T> struct D : A1, A2 {
  int t() {
    return m; // expected-error {{member 'm' found in multiple base classes of different types}}
  }
  int u() {
  }
  T v() {
    return e;
  }
};
template <class T> struct E : P1<T>, A1, A2 {
  int t() {
    return m; // expected-error {{member 'm' found in multiple base classes of different types}}
  }
  int u() {
    return s; // expected-error {{member 's' found in multiple base classes of different types}}
  }
};
template <class T> struct F : A1, P1<T> {
  int t() {
    return m;
  }
};
D<int> d;
F<int> ff;
int xx = ff.t();
struct G : A1 {
  int m;
};
struct H : G, A2 {
  using G::m;
  int t() {
    return m;
  }
};
struct I {
  struct J : A1, A2 {
    int t() {
      return m; // expected-error {{member 'm' found in multiple base classes of different types}}
    }
  };
};
void loc() {
  struct K : A1, A2 {
    int t() {
    }
  };
}
struct Q1 {
  static constexpr int value = 1;
  using type = int;
};
struct Q2 {
  static constexpr int value = 2;
  using type = int;
};
struct Q3 : Q1, Q2 {
  type t;
};
int q = Q3::value; // expected-error {{member 'value' found in multiple base classes of different types}}
Q3::type qt;

// One member of a virtual base that using-declarations of two bases name.
namespace Shared {
struct V { static void f(); void g(); int d; static int s; enum { e }; typedef int T; template <class U> void m(U); };
struct V1 : virtual V { using V::f; using V::g; using V::d; using V::s; using V::e; using V::T; using V::m; };
struct V2 : virtual V { using V::f; using V::g; using V::d; using V::s; using V::e; using V::T; using V::m; };
struct V3 : V1, V2 {
  void k() {
    g(); // expected-error {{member 'g' found in multiple base classes of different types}}
    d = 1; // expected-error {{member 'd' found in multiple base classes of different types}}
    m(1); // expected-error {{member 'm' found in multiple base classes of different types}}
    f();
    T t = s + e;
    V1::g();
  }
};
void outside(V3 v) { v.g(); } // expected-error {{member 'g' found in multiple base classes of different types}}
struct V4 : V1, V2 { using V1::g; void k() { g(); } };
struct V5 : V1, virtual V { void k() { g(); d = 1; } };
template <class T, class U> struct V6 : T, U {
  void k() { this->g(); } // expected-error {{member 'g' found in multiple base classes of different types}}
};
void instance(V6<V1, V2> two, V6<V1, V> one) { two.k(); }
} // namespace Shared

// A static member of a base does not need to know which of the subobjects is meant.
namespace static_members {
struct A { static constexpr int f(int i) { return i; } int g(); };
struct B : A {};
struct C : A {};
struct D : B, C {
  constexpr int h() const { return this->A::f(2); }
};
constexpr D d;
static_assert(d.A::f(1) + d.h() == 3);
int i = D().A::g(); // expected-error {{ambiguous conversion from derived class}}
} // namespace static_members

// In a member of a base, D::x does not mean this->D::x.
namespace named_derived_class {
struct B { int i; int f(); int g(); int h(); static int s; };
struct D : B {};
int B::f() { return D::i; } // expected-error {{invalid use of non-static data member 'i'}}
int B::g() { return D::g(); } // expected-error {{call to non-static member function}}
int B::h() { return sizeof(D::i) + sizeof(&D::i) + D::s; }
template <class T> struct Base { int f(); int g() { return T::f(); } }; // expected-error {{call to non-static member function}}
struct Derived : Base<Derived> {};
int i = Derived().g(); // expected-note {{in instantiation of}}
} // namespace named_derived_class

// A name without an object can be a member of more than one subobject.
namespace names_without_objects {
struct A { int i; void f(); static int s; };
struct B : A {};
struct C : A {};
struct D : B, C {};
struct E : B, C { using B::i; };
auto p = &D::i; // expected-error {{non-static member 'i' found in multiple base-class subobjects of type}}
auto q = &D::f; // expected-error {{non-static member 'f' found in multiple base-class subobjects of type}}
bool n = noexcept(D::i); // expected-error {{non-static member 'i' found in multiple base-class subobjects of type}}
int valid = sizeof(&D::s) + sizeof(&E::i) + sizeof(&D::B::i) + sizeof(D::A::i);
} // namespace names_without_objects
// A static function beside the other makes the lookup ambiguous, too.
namespace with_static {
struct A { int f(); static int f(int); static int s(); };
struct B1 : A {}; struct B2 : A {};
struct C : B1, B2 {};
struct D : B1, B2 { using B1::f; };
int c = C().f(1); // expected-error {{non-static member 'f' found in multiple base-class subobjects of type}}
int d = D().f(1) + C().s() + C().B1::f();
}

// A member that is no type hides types behind "typename", but not before "::", in base specifiers or behind "struct".
namespace hidden_types {
struct T { typedef int i; };
struct A { typedef T t; template <class> struct m {}; struct s {}; };
struct Object : A { int t; void m(); int s; };
struct Function : A { void t(); enum { m }; };
struct Other { void t(); struct m; };
struct Both : A, Other {};
struct Same { struct t {}; void t(); };
template <class X> concept HasT = requires { typename X::t; };
template <class X> concept HasM = requires { typename X::template m<int>; };
static_assert(HasT<A> && !HasT<Object> && !HasT<Function> && !HasT<Both> && !HasT<Same>);
static_assert(HasM<A> && !HasM<Object> && !HasM<Function> && !HasM<Both>);
template <class X> typename X::t::i before_scope() { struct X::s s; return 1; }
template int before_scope<Object>();
template <class X> void f() { typename X::t t; } // expected-error {{typename specifier refers to non-type member 't' in}}
template void f<Object>(); // expected-note 0-1 {{requested here}}
#ifdef __lamvil__
template <class X> struct Derived : X::t {};
Derived<Object>::i i;
#endif
} // namespace hidden_types

// Only the chosen function decides whether the object has to be converted to an ambiguous base.
namespace chosen_static {
struct A { static constexpr int f(long) { return 1; } constexpr int f(int) const { return 2; } };
struct B : A {};
struct C : A, B {
  constexpr int g() const { return A::f(1L); }
  constexpr int h() const { return A::f(1); } // expected-error {{ambiguous conversion from derived class}}
};
static_assert(C().g() == 1 && C().A::f(1L) == 1);
template <class T> struct D : T {
  constexpr int g() const { return A::f(1L) + [&] { return A::f(2L); }(); }
};
static_assert(D<C>().g() == 2);
} // namespace chosen_static

// A function of an ambiguous base beside those of the named class, which one subobject has.
namespace beside_using {
struct A { int n = 1; constexpr int f() const { return n; } constexpr operator int() const { return n; } };
struct B : A {
  constexpr B() : A{2} {}
  template <class T> constexpr int f(T) const { return 3; }
  using A::f;
  template <class T> constexpr operator T() const { return 4; }
  using A::operator int;
};
struct C : A, B {
  constexpr int g() const { return B::f() * 100 + B::f(0) * 10 + B::operator int(); }
};
static_assert(C().g() == 232 && C().B::f() == 2);
} // namespace beside_using

namespace using_declarations {
struct A { int m; void f(int); typedef int T; static int s; };
struct B { int m; void f(long); typedef int T; typedef int s; };
struct C : A, B {};
struct D : C {
  using C::m; // expected-error {{member 'm' found in multiple base classes of different types}}
  using C::f; // expected-error {{member 'f' found in multiple base classes of different types}}
  using C::s; // expected-error {{member 's' found in multiple base classes of different types}}
  using C::T;
  using C::A::m;
};
template <class X> struct E : C {
  using C::f; // expected-error {{member 'f' found in multiple base classes of different types}}
};
namespace N1 { int i; }
namespace N2 { int i; }
namespace N { using namespace N1; using namespace N2; }
using N::i; // expected-error {{reference to 'i' is ambiguous}}
} // namespace using_declarations

// B2 has one more function than the using-declarations of both name.
namespace more_functions {
struct A { static int f(int); static int g(int); };
struct B1 : virtual A { using A::f; using A::g; };
struct B2 : virtual A { static int f(long); using A::f; using A::g; };
struct C : B1, B2 {};
int i = C::f(1L); // expected-error {{member 'f' found in multiple base classes of different types}}
int j = C::g(1L);
} // namespace more_functions
