// What later declarations of a function say about exceptions: destructors, members of templates, specializations,
// friends and declarations in blocks
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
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
