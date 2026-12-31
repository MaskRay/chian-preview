// Operators that have no type in front of them, and names of operators in calls.
// RUN: %S/Inputs/verify.py %s -std=c++20
struct Z {};
template <class T> struct A {};
operator+(Z, Z); // expected-error {{a type specifier is required for all declarations}}
inline operator-(Z, Z) { return 0; } // expected-error {{a type specifier is required for all declarations}}
operator""_x(const char *); // expected-error {{a type specifier is required for all declarations}}
template <class T> operator*(A<T>, Z); // expected-error {{a type specifier is required for all declarations}}
struct B {
  operator+(B); // expected-error {{a type specifier is required for all declarations}}
  static operator()(B); // expected-error {{a type specifier is required for all declarations}}
  *operator*(B); // expected-error {{a type specifier is required for all declarations}}
  friend operator/(B, B) { return 1; } // expected-error {{a type specifier is required for all declarations}}
  template <class T> friend operator%(B, T); // expected-error {{a type specifier is required for all declarations}}
  operator int();
  auto operator-(B) -> int;
};
template <class T> struct C {
  operator+(C); // expected-error {{a type specifier is required for all declarations}}
  T &operator=(int);
  void operator()(int);
  void f() {
    operator=(1);
    operator()(1);
  }
};
C<int> c;
Z operator/(Z, Z);
void f() { operator/(Z(), Z()); }
