// RUN: %S/Inputs/verify.py %s -std=c++20
// A brace that is missing
struct Base { virtual Base *get(); };
struct Unfinished : virtual Base; // expected-error {{expected '{' after base class list}}
struct Derived : Base { Unfinished *get(); }; // expected-error {{return type of virtual function 'get' is not covariant}}
int f(int x) {
  if (x) {
    return 1;
  return 2;
}
int g() { return 3; } // expected-error {{function definition is not allowed here}}
struct S { int a; }; // expected-error {{expected '}}}
