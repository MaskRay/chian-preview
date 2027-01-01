// RUN: %S/Inputs/verify.py %s -std=c++17
// Clang accepts defaulted == and <=> as extensions before C++20, but not the relational operators.
struct A {
  bool operator<(const A &) const = default;  // expected-error {{only special member functions}}
  bool operator>=(const A &) const = default; // expected-error {{only special member functions}}
  A &operator=(const A &) = default;
};
