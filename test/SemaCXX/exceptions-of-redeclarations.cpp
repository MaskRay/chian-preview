// What later declarations of a function say about exceptions: destructors, members of templates, specializations,
// friends and declarations in blocks
// RUN: %S/Inputs/verify.py %s -std=c++20
struct May { ~May() noexcept(false); };

template <class T> void other(T t) noexcept(noexcept(t.f()));
template <class T> void other(T u) noexcept(noexcept(u.g())) {} // expected-error {{exception specification in declaration does not match previous declaration}}
template <class T> void same(T t) noexcept(noexcept(t.f()));
template <class T> void same(T u) noexcept(noexcept(u.f())) {}
template <class T> void spaces() noexcept(sizeof(T) > 1);
template <class T> void spaces() {} // expected-error {{'spaces' is missing exception specification 'noexcept(sizeof(T) > 1)'}}

// In a class template a destructor is like any other function.
template <class T> struct A1 { ~A1(); };
template <class T> A1<T>::~A1() noexcept {} // expected-error {{exception specification in declaration does not match previous declaration}}
template <class T> struct A2 { ~A2() noexcept; };
template <class T> A2<T>::~A2() {} // expected-error {{is missing exception specification 'noexcept'}}
template <class T> struct A3 { ~A3() noexcept(sizeof(T) > 1); };
template <class T> A3<T>::~A3() noexcept(sizeof(T) > 2) {} // expected-error {{exception specification in declaration does not match previous declaration}}
template <class T> struct A4 { ~A4() noexcept(false); };
template <class T> A4<T>::~A4() {}
template <class T> struct A5 { ~A5(); };
template <class T> A5<T>::~A5() noexcept(false) {}

// Elsewhere the members tell what one does that says nothing.
struct B1 { ~B1() noexcept(false); };
B1::~B1() {} // expected-error {{exception specification in declaration does not match previous declaration}}
struct B2 { ~B2(); };
B2::~B2() noexcept(false) {} // expected-error {{exception specification in declaration does not match previous declaration}}
struct B3 { ~B3(); };
B3::~B3() noexcept {}
struct B4 { May m; ~B4(); };
B4::~B4() noexcept {} // expected-error {{exception specification in declaration does not match previous declaration}}
struct B5 { May m; ~B5() noexcept(false); };
B5::~B5() {}

// Another name for the same thing
template <class T> struct C {
  static constexpr bool v = true;
  void f() noexcept(v);
  void g() noexcept(v);
};
template <class T> void C<T>::f() noexcept(C::v) {}
template <class T> void C<T>::g() noexcept(C<T>::v) {}

template <class T> struct D {
  void f() noexcept;
  void g();
  ~D() noexcept(false);
  template <bool B> void h() noexcept(B);
  template <bool B> void i() noexcept(B);
};
template <> void D<int>::f() {} // expected-error {{'f' is missing exception specification 'noexcept'}}
template <> void D<int>::g() noexcept {} // expected-error {{exception specification in declaration does not match previous declaration}}
template <> D<char>::~D() {} // expected-error {{exception specification in declaration does not match previous declaration}}
template <> template <bool B> void D<int>::h() noexcept(!B) {} // expected-error {{exception specification in declaration does not match previous declaration}}
template <> template <bool B> void D<int>::i() {} // expected-error {{'i' is missing exception specification 'noexcept(B)'}}
template <class T> void e1() noexcept;
template <> void e1<int>() {} // expected-error {{is missing exception specification 'noexcept'}}
template <class T> void e2() noexcept(sizeof(T) > 1);
template <> void e2<int>() noexcept {}
template <> void e2<char>() {}

template <bool B> void f1() noexcept(B);
template <bool B> void f2() noexcept(B);
template <bool B> void f3() noexcept(B);
void f4() noexcept;
void f5();
struct Implicit {};
struct Outer { May m; };
struct F {
  template <bool B> friend void f1() noexcept(!B); // expected-error {{exception specification in declaration does not match previous declaration}}
  template <bool B> friend void f2(); // expected-error {{'f2' is missing exception specification 'noexcept(B)'}}
  template <bool C> friend void f3() noexcept(C);
  friend constexpr Implicit::Implicit(const Implicit &); // expected-error {{'Implicit' is missing exception specification 'noexcept'}}
  friend constexpr Implicit::~Implicit();
  friend Outer::~Outer();
};
template <class T> struct G {
  friend void f4(); // expected-error {{'f4' is missing exception specification 'noexcept'}}
  friend void f5() noexcept(false);
};
G<int> g;

void h() {
  void f4(); // expected-error {{'f4' is missing exception specification 'noexcept'}}
  void f5();
}

// What a block or a friend declares is not visible, but the same function.
void i1() {
  void i2();
  void i3() noexcept;
}
void i2() noexcept; // expected-error {{exception specification in declaration does not match previous declaration}}
void i3(); // expected-error {{'i3' is missing exception specification 'noexcept'}}
struct I { friend void i4(); };
void i4() noexcept; // expected-error {{exception specification in declaration does not match previous declaration}}

// An operand that is only known when the class is complete
struct Base { virtual int f() noexcept = 0; };
template <bool B> struct Lax : Base {
  int f() noexcept(B) override; // expected-error {{exception specification of overriding function is more lax than base version}}
};
Lax<true> j1;
Lax<false> j2; // expected-note {{in instantiation of}}
template <bool B> struct Maybe { virtual int f() noexcept(B); };
struct J1 : Maybe<false> { int f() override; };
struct J2 : Maybe<true> { int f() override; }; // expected-error {{exception specification of overriding function is more lax than base version}}
struct J3 { virtual void f() noexcept(sizeof(J3) > 0); int i; };
struct J4 : J3 { void f() noexcept(true); };
struct J5 : J3 { void f(); }; // expected-error {{exception specification of overriding function is more lax than base version}}

// Friends of the instance, whose own lists are deeper than those of the function
template <class T> struct K {
  friend void k1(T) noexcept(sizeof(T) > 1);
  friend void k2(T) noexcept(sizeof(T) < 1); // expected-error {{exception specification in declaration does not match previous declaration}}
  template <int N> friend void k3(T) noexcept(sizeof(T) > 1);
  template <int N> friend void k4(T) noexcept(sizeof(T) < 1); // expected-error {{exception specification in declaration does not match previous declaration}}
  template <int N> friend int k5() noexcept(N); // expected-error {{exception specification in declaration does not match previous declaration}}
  template <int N> friend void k6(T t) noexcept(sizeof(decltype(t)) > 1);
};
void k1(int) noexcept;
void k2(int) noexcept;
template <int N> void k3(int) noexcept {}
template <int N> void k4(int) noexcept {}
template <int N> int k5() noexcept(N + 1);
template <int N> void k6(int) noexcept {}
K<int> k; // expected-note {{in instantiation of}}

// Defaulted functions that override. The members decide without a noexcept-specifier.
struct L { virtual ~L(); virtual L &operator=(const struct L2 &) noexcept; };
struct L1 : L { ~L1() noexcept(false) = default; }; // expected-error {{exception specification of overriding function is more lax than base version}}
struct Assigned { Assigned &operator=(const Assigned &); };
struct L2 : L { Assigned a; }; // expected-error {{exception specification of overriding function is more lax than base version}}
struct L3 : L { ~L3() noexcept(true) = default; };
template <class T> struct L4 : L { ~L4() noexcept(sizeof(T) == 1) = default; }; // expected-error {{exception specification of overriding function is more lax than base version}}
L4<char> l4;
L4<int> l5; // expected-note {{in instantiation of}}
struct L6 { virtual ~L6() noexcept(sizeof(int) == 4); };
struct L7 : L6 { May m; }; // expected-error {{exception specification of overriding function is more lax than base version}}

// Only a virtual destructor of an abstract class counts virtual bases.
struct M1 : virtual May { virtual ~M1() = default; virtual void f() = 0; };
static_assert(!noexcept(((M1 *)nullptr)->~M1()));
struct M2 : virtual May { ~M2() = default; virtual void f() = 0; };
#ifdef __lamvil__ // clang counts them for M2 too.
static_assert(noexcept(((M2 *)nullptr)->~M2()));
#endif
struct M3 : virtual J1, virtual May, L { virtual void g() = 0; }; // expected-error {{exception specification of overriding function is more lax than base version}}
