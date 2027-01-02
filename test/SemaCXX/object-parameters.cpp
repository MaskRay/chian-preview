// Where the parameter of the object can be
// RUN: %S/Inputs/verify.py %s -std=c++23
struct A {
  void f1(this A, A);
  void f2(A, this A); // expected-error {{an explicit object parameter can only appear as the first parameter of the function}}
  void f3(this A) const; // expected-error {{explicit object member function cannot have 'const' qualifier}}
  void f4(this A = A()); // expected-error {{the explicit object parameter cannot have a default argument}}
  static void f5(this A); // expected-error {{an explicit object parameter cannot appear in a static function}}
  virtual void f6(this A); // expected-error {{an explicit object parameter cannot appear in a virtual function}}
  template <class T> void f7(this T &&, int = 1);
  friend void f8(this A); // expected-error {{an explicit object parameter cannot appear in a non-member function}}
  void operator()(this A);
  operator int(this A);
};
void A::f1(this A, A) {}
struct B {
  B(this B &); // expected-error {{an explicit object parameter cannot appear in a constructor}}
  ~B(this B &); // expected-error 1+ {{destructor}}
};
void f9(this int); // expected-error {{an explicit object parameter cannot appear in a non-member function}}
template <class T> concept C1 = requires(this T t) { t; }; // expected-error {{a requires expression cannot have an explicit object parameter}}
auto l1 = [](this auto, int) {};
auto l2 = [](int, this auto) {}; // expected-error {{an explicit object parameter can only appear as the first parameter of the lambda}}
struct Alloc {
  using size_t = decltype(sizeof(0));
  void *operator new(size_t) const; // expected-error {{static member function cannot have 'const' qualifier}}
  void *operator new[](size_t) volatile; // expected-error {{static member function cannot have 'volatile' qualifier}}
  void operator delete(void *) &; // expected-error {{static member function cannot have '&' qualifier}}
  void operator delete[](void *) &&; // expected-error {{static member function cannot have '&&' qualifier}}
  void *operator new(this Alloc &, size_t); // expected-error {{an explicit object parameter cannot appear in a static function}}
  virtual void *operator new(size_t, int); // expected-error {{'virtual' can only appear on non-static member functions}}
};
// Functions for objects with other qualifiers can differ in whether they have a ref-qualifier.
struct OtherQualifiers {
  bool f(const OtherQualifiers &) const;
  int f(const OtherQualifiers &) &&;
  void g() const &;
  void g();
};
// An explicit object and an implicit one of the same type do not tell member templates apart.
struct Templates {
  template <class T> void a(this Templates &, T);
  template <class T> void a(T) &; // expected-error {{class member cannot be redeclared}}
  template <class T> void b(T) const;
  template <class T> void b(this const Templates &, T); // expected-error {{class member cannot be redeclared}}
  template <class T> static void c(T);
  template <class T> void c(this Templates &, T); // expected-error {{static and non-static member functions with the same parameter types cannot be overloaded}}
  template <class T> void d(this Templates &, T);
  template <class T> void d(T) &&;
  template <class T> void d(T) const;
  template <class T> void d(T *);
  template <class T> int d(T);
  void d(this auto &, int);
};
namespace two_bases {
struct A { int f(this const auto &); operator int(this const A &); operator long(this const auto &); };
struct B1 : A {}; struct B2 : A {}; struct V : virtual A {};
struct C : B1, B2 {};
struct D : A, V {};
int a = C().f(); // expected-error {{non-static member 'f' found in multiple base-class subobjects of type}}
int b = C().B1::f();
template <class T> concept HasF = requires (T t) { t.f(); };
static_assert(!HasF<C> && HasF<B1>);
int c = D().V::operator int(); // expected-error {{ambiguous conversion from derived class}}
long d = D().V::operator long() + B1().operator long() + B1().A::operator long();
}

namespace overriders {
struct A { virtual void f(int) const; virtual operator int(); };
struct B : A {
  void f(this const B &, int); // expected-error {{an explicit object parameter cannot appear in a virtual function}}
  operator int(this B &); // expected-error {{an explicit object parameter cannot appear in a virtual function}}
};
struct C : A { void f(this C &, long); operator long(this C &); };
} // namespace overriders

// The object of a call needs no conversion to the base that it has twice, but the lookup of the operator is ambiguous.
namespace call_of_repeated_base {
struct A { int operator()(this auto &&) { return 1; } };
struct S { static int operator()() { return 1; } };
struct B : A, S { using A::operator(); };
struct C1 : A {};
struct C2 : A {};
struct D : C1, C2 {};
struct E1 : S {};
struct E2 : S {};
struct F : E1, E2 {};
int i = D()(); // expected-error {{non-static member 'operator()' found in multiple base-class subobjects of type}}
int j = F()() + B()();
} // namespace call_of_repeated_base
