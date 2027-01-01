// RUN: %S/Inputs/verify.py %s -std=c++20
// A using-declaration gives a member of a base its own access, for those who name it through the derived class.
struct A {
  int x;
  static int s;
  void f();
  void o(int);
  void o(char);
  template <class T> void t();
  struct T {};
  template <class> struct U {};
  operator int();
  int operator+(int);
};
class B : public A {
  using A::x, A::s, A::f, A::o, A::t, A::T, A::U, A::operator int, A::operator+;
  friend int of_friend(B b) { return b.x + b.s; }
  struct Nested {
    int f(B b) { return b.x; }
  };

public:
  int own() { return x + s + [this] { return x; }(); }
  T type();
};

void named(B b, B *p) {
  b.x = 1;       // expected-error {{'x' is a private member of}}
  p->s = 1;      // expected-error {{'s' is a private member of}}
  B::s = 1;      // expected-error {{'s' is a private member of}}
  b.f();         // expected-error {{'f' is a private member of}}
  b.o(1);        // expected-error {{'o' is a private member of}}
  b.t<int>();    // expected-error {{'t' is a private member of}}
  int i = b;     // expected-error {{'operator int' is a private member of}}
  i = b + 1;     // expected-error {{'operator+' is a private member of}}
  (void)&B::x;   // expected-error {{'x' is a private member of}}
  B::T t;        // expected-error {{'T' is a private member of}}
  B::U<int> u;   // expected-error {{'U' is a private member of}}
}

// The base in front of the name is the class that decides.
void named_in_base(B b, B *p) {
  b.A::x = b.A::s;
  p->A::f();
  b.A::o(1);
  b.A::t<int>();
  A::T t;
  A::U<int> u;
  int A::*x = &A::x;
}

struct C : B {
  int f() { return x; } // expected-error {{'x' is a private member of}}
  int g() { return A::x; }
  T t; // expected-error {{'T' is a private member of}}
  A::T u;
};

// A friend of a derived class uses protected members of the base only through the derived class.
class Protected {
protected:
  int p;
};
class Befriends : public Protected {
  friend void of_befriended(Befriends, Protected);
};
void of_befriended(Befriends b, Protected a) {
  b.Protected::p = b.p;
  a.p = 1; // expected-error {{'p' is a protected member of}}
}
struct Published : Protected {
  using Protected::p;
};
int published = Published().p + Published().Protected::p; // expected-error {{'p' is a protected member of}}

// The access to the base is checked, too.
class Hidden : A {};
void named_in_hidden_base(Hidden h) {
  h.::A::x = 1; // expected-error {{private}}
  h.::A::f();   // expected-error {{private}}
}

template <class X> class Dependent : public X {
  using X::x;
  using typename X::T;

public:
  int own() { return x; }
  T *type();
};
int of_dependent = Dependent<A>().own();
int not_of_dependent = Dependent<A>().x; // expected-error {{'x' is a private member of}}
Dependent<A>::T type_of_dependent;       // expected-error {{'T' is a private member of}}
A::T type_of_base;

template <class T> concept HasX = requires(T t) { t.x; };
static_assert(HasX<A> && !HasX<B> && !HasX<Dependent<A>>);

// The functions that new and delete use have the access that the class gives them.
struct Allocates {
  void *operator new(__SIZE_TYPE__);
  void operator delete(void *);
};
struct Inherits : private Allocates {
  static Inherits *make() { return new Inherits; }
  void destroy() { delete this; }
};
Inherits *made = new Inherits;             // expected-error 1+ {{is a private member of}}
void destroy(Inherits *p) { delete p; }    // expected-error {{'operator delete' is a private member of}}
