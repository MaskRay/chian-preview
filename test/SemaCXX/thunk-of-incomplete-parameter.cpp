// The thunk of a function whose definition is refused for its parameter is not lowered.
// RUN: %S/Inputs/verify.py %s -std=c++20
struct A; // expected-note {{forward declaration of 'A'}}
struct B {
  virtual B *foo(A);
};
struct C : virtual B {
  virtual C *foo(A) {} // expected-error {{incomplete type 'A'}}
};
C c;
