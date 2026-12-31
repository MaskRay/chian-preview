// What a static member function declares behind its parameters names no object.
// RUN: %S/Inputs/verify.py %s -std=c++20
struct T1 {
  int m; void nf(); static int sm; static void sf();
  static auto f() -> decltype(m); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  static auto g() -> decltype(this->m); // expected-error {{'this' cannot be used in a static member function declaration}}
  static int i() noexcept(noexcept(m + 2)); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  auto h() -> decltype(m);
  static auto ok() -> decltype(T1::m); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  static auto ptr() -> decltype(&T1::m);
  static auto stat() -> decltype(sm);
  static auto nested() -> decltype(sizeof(m) + sizeof(this)); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  static decltype(m) lead();
  static decltype(this) lead2(); // expected-error {{invalid use of 'this' outside of a non-static member function}}
  static int param(int (*)[sizeof(m)]);
  static int param2(decltype(this) p); // expected-error {{invalid use of 'this' outside of a non-static member function}}
  static auto call() -> decltype(nf()); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  static auto call2() -> decltype(sf());
  static auto two() -> decltype(m + m); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  static auto both() noexcept(noexcept(m)) -> decltype(m); // expected-error 2 {{'this' cannot be implicitly used in a static member function declaration}}
  static auto both2(int x = sizeof(m)) -> decltype(x);
  static int arr() noexcept(sizeof(m) == 4); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  static auto lam() -> decltype([] { return sizeof(m); }()); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  template <class T> static auto tf(T) -> decltype(m); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  template <class T> static auto tf2(T) -> decltype(this->nf()); // expected-error {{'this' cannot be used in a static member function declaration}}
  template <class T> static auto tf3(T) noexcept(noexcept(this)); // expected-error {{'this' cannot be used in a static member function declaration}}
  template <class T> static auto tf4(T t) -> decltype(t + m); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  template <class T> static auto tf5(T t) requires requires { m; }; // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  template <class T> requires (sizeof(m) == 4) static int tf6(T);
  static void *operator new(unsigned long) noexcept(noexcept(m)); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  void *operator new[](unsigned long) noexcept(noexcept(m)); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  auto notstatic() noexcept(noexcept(m)) -> decltype(this->m);
  friend auto fr() -> decltype(m);
  friend auto fr2() -> decltype(this->m); // expected-error {{invalid use of 'this' outside of a non-static member function}}
  static decltype(sizeof(this)) var; // expected-error {{invalid use of 'this' outside of a non-static member function}}
  static decltype(m) var2;
  static auto pf() -> int (*)(decltype(m)); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  static auto after() -> decltype(m, 1) { return 1; } // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
};
struct D : T1 {
  static auto f() -> decltype(m); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  static auto g() -> decltype(T1::m); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  static auto h() -> decltype(nf()); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
};
struct Late {
  static auto f();
  static decltype(sizeof(0)) g();
  int m;
};
auto Late::g() -> decltype(sizeof(m)) { return 1; } // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
template <class T> struct C {
  int m; T t;
  static auto f() -> decltype(m); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  static auto g() -> decltype(this->m); // expected-error {{'this' cannot be used in a static member function declaration}}
  static int i() noexcept(noexcept(t)); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  template <class U> static auto h(U u) -> decltype(u + t); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  static decltype(t) ok();
  static auto ok2() -> decltype(C::t); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
  static auto ok3() -> T;
};
auto T1::stat() -> decltype(sm) { return 1; }
struct E {
  int m;
  static void f() {
    struct L {
      int k;
      static auto g() -> decltype(k); // expected-error {{'this' cannot be implicitly used in a static member function declaration}}
      auto h() -> decltype(k);
    };
  }
};
auto out() -> decltype(this); // expected-error {{invalid use of 'this' outside of a non-static member function}}
auto z = [](int x) static -> decltype(x) { return x; };

// The bound of an array is evaluated in sizeof, too, if it is not constant.
struct Bound {
  int m;
  static const int c = 2;
  static int f() { return sizeof(char[m]); } // expected-error {{invalid use of }}
  static int g() { return sizeof(m) + sizeof(char[sizeof(m)]) + sizeof(char[c]); }
};
int bound = sizeof(char[Bound::m]); // expected-error {{invalid use of non-static data member 'm'}}
struct Around {
  int m;
  static int s;
  struct Nested {
    int f() { return m; } // expected-error {{use of non-static data member 'm' of 'Around' from nested type 'Nested'}}
    int g() { return s + sizeof(m); }
  };
};
struct {
  int m;
  struct Nested {
    int f() { return m; } // expected-error {{use of non-static data member 'm' of}}
  };
} unnamed_around;
struct AroundUnnamed {
  int m;
  struct {
    int f() { return m; } // expected-error {{use of non-static data member 'm' of 'AroundUnnamed' from nested type}}
  } unnamed;
};
