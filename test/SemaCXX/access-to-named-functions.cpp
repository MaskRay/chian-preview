// RUN: %S/Inputs/verify.py %s -std=c++20
// A member function that is named but not called has the access of the class through which it is named.
struct A {
  static int f(int); // expected-note 0+ {{}}
  static int g(int); // expected-note 0+ {{}}
  static int g(long);
  template <class T> static int t(T); // expected-note 0+ {{}}
  int m();                            // expected-note 0+ {{}}
};
struct B : private A { // expected-note 0+ {{}}
  friend void allowed();
  using A::t;
  void own() {
    int (*p)(int) = f;
    int (*q)(int) = B::g;
    int (B::*r)() = &B::m;
  }
};
struct C : protected A { // expected-note 0+ {{}}
  static decltype(C::f) *p;
};
struct D : C {
  static decltype(D::f) *q;
  int (*r)(int) = C::f;
};
class Private {
  static int f(int); // expected-note 0+ {{}}
  friend void allowed();
};

decltype(B::f) *a;       // expected-error {{private}}
auto b = B::f;           // expected-error {{private}}
auto c = &B::f;          // expected-error {{private}}
int (*d)(int) = B::g;    // expected-error {{private}}
int (&e)(int) = B::f;    // expected-error {{private}}
auto g = &B::m;          // expected-error {{private}}
int (*h)(int) = B::t;
int (*i)(int) = C::f;    // expected-error {{protected}}
decltype(Private::f) *j; // expected-error {{private}}

void allowed() {
  decltype(B::f) *p = B::f;
  auto q = &Private::f;
  int (&r)(int) = B::g;
  int (B::*s)() = &B::m;
}

template <class T>
concept Named = requires { T::f; };
template <class T>
concept Addressed = requires { &T::f; };
template <class T>
concept Declared = requires { static_cast<decltype(T::f) *>(nullptr); };
static_assert(Named<A> && Addressed<A> && Declared<A>);
static_assert(!Named<B> && !Addressed<B> && !Declared<B>);
static_assert(!Named<Private> && !Addressed<Private> && !Declared<Private>);
