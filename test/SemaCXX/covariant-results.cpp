// A result can be a pointer or reference to a class with the overridden one as base.
// RUN: %S/Inputs/verify.py %s -std=c++20
struct A { virtual void a(); };
struct B { virtual void b(); int n; };
struct D { virtual B *get(); }; // expected-note 0+{{}}

struct Derived : B {};
struct Right : D { Derived *get(); };
// The bases of the classes around are known.
struct Around : A, B {
  struct I : D { Around *get(); };
  struct J : I { Around *get(); };
};
template <class T> struct Open : T {
  struct I : D { Open *get(); }; // expected-error {{return type of virtual function 'get' is not covariant with the return type of the function it overrides ('Open<A> *' is not derived from 'B *')}}
};
Open<B>::I right;
Open<A>::I wrong; // expected-note {{}}

struct Unknown; // expected-note 0+{{}}
struct Incomplete : D { Unknown *get(); }; // expected-error {{return type of virtual function 'get' is not covariant with the return type of the function it overrides ('Unknown' is incomplete)}}
struct Other : D { A *get(); }; // expected-error {{return type of virtual function 'get' is not covariant with the return type of the function it overrides ('A *' is not derived from 'B *')}}

struct Hidden : private B { friend struct Friend; }; // expected-note 0+{{}}
struct Friend : D { Hidden *get(); };
struct Stranger : D { Hidden *get(); }; // expected-error {{invalid covariant return for virtual function: 'B' is a private base class of 'Hidden'}}
struct Protected : protected B {}; // expected-note 0+{{}}
struct Stranger2 : D { Protected *get(); }; // expected-error {{invalid covariant return for virtual function: 'B' is a protected base class of 'Protected'}}

struct B1 : B {};
struct B2 : B {};
struct Twice : B1, B2 {};
struct Ambiguous : D { Twice *get(); }; // expected-error {{(ambiguous conversion from derived class 'Twice' to base class 'B'}}

struct Quals { virtual B *const top(); virtual const B &ref(); virtual B *get(); }; // expected-note 0+{{}}
struct MoreQuals : Quals {
  Derived *top(); // expected-error {{('Derived *' has different qualifiers than 'B *const')}}
  Derived &ref();
  const Derived *get(); // expected-error {{(class type 'const Derived *' does not have the same cv-qualification as or less cv-qualification than class type 'B *')}}
};
struct Number : D { int get(); }; // expected-error {{virtual function 'get' has a different return type ('int') than the function it overrides (which has return type 'B *')}}
