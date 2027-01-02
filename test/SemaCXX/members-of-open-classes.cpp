// What does not depend on the parameters is checked in templates that nothing uses, and members declared twice.
// RUN: %S/Inputs/verify.py %s -std=c++23
class C {
  static const int j = 3;
  typedef int T;
  int x;
  int f(int);
};
class Friend;
class F {
  friend Friend;
  static const int j = 3;
};
template <int N> int in_operand(C c) {
  int v = N + C::j; // expected-error {{'j' is a private member of 'C'}}
  c.x += N; // expected-error {{'x' is a private member of 'C'}}
  in_operand<N>(c.x); // expected-error {{'x' is a private member of 'C'}}
  return N ? C::j : 0; // expected-error {{'j' is a private member of 'C'}}
}
template <class U> struct Members : C {
  C::T a(); // expected-error 1+{{'T' is a private member of 'C'}}
  void b(C::T); // expected-error 1+{{'T' is a private member of 'C'}}
  typedef C::T c; // expected-error 1+{{'T' is a private member of 'C'}}
  int d = C::j; // expected-error {{'j' is a private member of 'C'}}
  static const int e = C::j; // expected-error {{'j' is a private member of 'C'}}
  void g(int = C::j); // expected-error {{'j' is a private member of 'C'}}
  int h[C::j]; // expected-error {{'j' is a private member of 'C'}}
  int i() { return x; } // expected-error {{'x' is a private member of 'C'}}
  int k(U t) { return f(1) + t; } // expected-error {{'f' is a private member of 'C'}}
  U l = U() + F::j; // expected-error {{'j' is a private member of 'F'}}
};
consteval int fails() { throw 1; }
template <class T> struct Valid {
  typedef T Mode __attribute__((mode(SI)));
  static int a(int = fails());
  int b(T t) { return unknown(t) + adl(t, 1) + t.c + T::d; }
  void c(T *p) { (*p)(this->e, &Valid::e, sizeof(e)); }
  int e = T::f + int(sizeof(Valid));
};
struct AtOffset {
  int x, y;
};
template <int> struct Value {};
template <int N> struct Offsets {
  static Value<N + __builtin_offsetof(AtOffset, y)> v;
};
template <int N> Value<N + __builtin_offsetof(AtOffset, y)> Offsets<N>::v;

template <class T> struct Twice {
  typedef T type;
  ~Twice();
  ~Twice(); // expected-error {{destructor cannot be redeclared}}
  void a();
  void a(); // expected-error {{class member cannot be redeclared}}
  void a() const;
  void b(T);
  void b(type); // expected-error {{class member cannot be redeclared}}
  int c();
  void c(); // expected-error {{functions that differ only in their return type cannot be overloaded}}
};
template <class T> struct Overloads {
  Overloads(T);
  Overloads(int); // expected-error {{multiple overloads of 'Overloads' instantiate to the same signature 'void (int)'}}
  void a(T, int);
  void a(int, T); // expected-error {{multiple overloads of 'a' instantiate to the same signature 'void (int, int)'}}
};
Overloads<long> *none;
Overloads<int> *not_complete;
int size = sizeof(Overloads<int>);
struct Objects {
  void a();
  void a(this Objects); // expected-error {{class member cannot be redeclared}}
  void b() const;
  void b(this Objects &);
  void b(this const Objects &&); // expected-error {{class member cannot be redeclared}}
  void c(this Objects &&, int);
  void c(int) &;
  void c(int) &&; // expected-error {{class member cannot be redeclared}}
  void d(this Objects &);
  void d(this const Objects &);
  void d(this Objects &); // expected-error {{class member cannot be redeclared}}
  static void e(int);
  void e(this Objects, int); // expected-error {{static and non-static member functions with the same parameter types cannot be overloaded}}
  void f(this int);
  void f();
  operator int();
};
namespace N {
void f();
}
template <class T> struct Qualified {
  void Qualified::a(); // expected-error {{extra qualification on member 'a'}}
  void Qualified<T>::b() {} // expected-error {{extra qualification on member 'b'}}
  int C::c; // expected-error {{non-friend class member 'c' cannot have a qualified name}}
  void N::f(); // expected-error {{non-friend class member 'f' cannot have a qualified name}}
  int ::d; // expected-error {{non-friend class member 'd' cannot have a qualified name}}
  C::~C(); // expected-error {{non-friend class member '~C' cannot have a qualified name}}
  int T::*e, C::*f;
  friend void N::f();
};

// A pack can become any number of parameters.
namespace packs_in_members {
template <class... U> struct Pack {
  int f(int, long) { return 1; } // expected-note 0+{{}}
  int f(U...) { return 2; } // expected-error {{multiple overloads of 'f' instantiate to the same signature 'int (int, long)'}}
};
template <class T, class... U> struct Rest {
  Rest(T); // expected-note 0+{{}}
  Rest(T, const U &...); // expected-error {{multiple overloads of 'Rest' instantiate to the same signature 'void (int)'}}
};
int different = sizeof(Pack<int, int>) + sizeof(Pack<>) + sizeof(Rest<int, int>);
int same = sizeof(Pack<int, long>) + sizeof(Rest<int>); // expected-note 2{{in instantiation of}}
} // namespace packs_in_members
