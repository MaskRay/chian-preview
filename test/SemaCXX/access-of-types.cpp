// RUN: %S/Inputs/verify.py %s -std=c++20
// Private types in declarations of others, and of friends and members.
struct A {
  struct P;

private:
  typedef int Priv;
  static int si;
  template <class T> struct Tm;
  enum E { e1 };
  friend Priv fr();
  static Priv v;
  void m(Priv);
  static Priv mk(Priv);
};
A::Priv bad1 = 4; // expected-error {{'Priv' is a private member of 'A}}
A::Priv bad2(); // expected-error {{'Priv' is a private member of 'A}}
void bad3(A::Priv x) {} // expected-error {{'Priv' is a private member of 'A}}
void bad4() {
  A::Priv x; // expected-error {{'Priv' is a private member of 'A}}
  (void)sizeof(A::Priv); // expected-error {{'Priv' is a private member of 'A}}
  A::Priv *p = 0; // expected-error {{'Priv' is a private member of 'A}}
  A::Tm<int> *q; // expected-error {{'Tm' is a private member of 'A}}
  int y = A::e1; // expected-error {{'e1' is a private member of 'A}}
}
A::Priv fr() { return 3; }
A::Priv A::v = 3;
A::Priv A::mk(Priv) { return 1; }
A::Tm<int> *bad5; // expected-error {{'Tm' is a private member of 'A}}
template <class T> A::Priv bad6(T); // expected-error {{'Priv' is a private member of 'A}}
template <class T> void bad7(T, A::Priv); // expected-error {{'Priv' is a private member of 'A}}
struct B : A {
  A::Priv bad8; // expected-error {{'Priv' is a private member of 'A}}
  Priv bad9; // expected-error {{'Priv' is a private member of 'A}}
  void f(Priv); // expected-error {{'Priv' is a private member of 'A}}
};
typedef A::Priv Bad10; // expected-error {{'Priv' is a private member of 'A}}
using Bad11 = A::Priv; // expected-error {{'Priv' is a private member of 'A}}
struct C : A::P {}; // expected-error {{base class has incomplete type}}
A::Priv const *bad13; // expected-error {{'Priv' is a private member of 'A}}
A::Priv bad14, bad15 = A::si; // expected-error {{'Priv' is a private member of 'A}} expected-error {{'si' is a private member of 'A}}
int bad16(int = A::si); // expected-error {{'si' is a private member of 'A}}
auto bad17() -> A::Priv; // expected-error {{'Priv' is a private member of 'A}}
static const A::E bad18 = A::e1; // expected-error {{'E' is a private member of 'A}} expected-error {{'e1' is a private member of 'A}}
extern "C" {
A::Priv bad19(); // expected-error {{'Priv' is a private member of 'A}}
}
template <class T> struct D {
  T x;
};

// A local alias, whose type the parser asks for first.
template <class T> struct SizeOf { static int f(); };
class HasPrivate { using Private = int; };
int uses_alias() { using P = HasPrivate::Private; return SizeOf<P>::f(); } // expected-error {{'Private' is a private member of 'HasPrivate'}}
// Local classes: only those that are open are incomplete.
struct Around {
  template <class C> static void f(C) { struct P : Around { struct Q : Around {}; struct R : P {}; }; } // expected-error {{base class has incomplete type}}
};

// All instances share the tree of the type, but not the right to name it.
namespace friends_among_instances {
template <class T> struct B;
class A {
  using Private = int;
  friend struct B<int>;
};
template <class T> struct B {
  A::Private x; // expected-error {{'Private' is a private member of 'friends_among_instances::A'}}
};
B<int> is_friend;
B<char> is_none; // expected-note {{in instantiation of}}
} // namespace friends_among_instances

// The using-declarations hide members of A, which was declared before its definition.
namespace declared_before {
struct A;
struct A { using t = int; using u = int; };
template <class T> struct B : T {
private:
  using typename T::u;
};
class C : public A { using A::t; };
C::t i; // expected-error {{'t' is a private member of}}
int j = sizeof(B<A>::u); // expected-error {{'u' is a private member of}}
A::t k;
} // namespace declared_before

// A lambda and a local class name types as the member function around them.
namespace inside_members {
struct First {
  typedef int Type; // expected-note 0+{{}}
};
struct Second : private First {}; // expected-note 0+{{}}
struct Third : Second {
  int lambda() {
    return [] { return int(sizeof(First)); }(); // expected-error {{'First' is a private member of}}
  }
  void localClass() {
    struct Local {
      Type member; // expected-error {{'Type' is a private member of}}
    };
  }
};
struct Protected : protected First {};
struct Fourth : Protected {
  int f() {
    struct Local {
      Type member;
    };
    return [] { return int(sizeof(First) + sizeof(Type)); }() + sizeof(Local);
  }
};
} // namespace inside_members
