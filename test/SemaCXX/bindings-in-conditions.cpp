// RUN: %S/Inputs/verify.py %s -std=c++26
struct P {
  int a, b;
};
void conditions(P p, int (&array)[2]) {
  if (auto [a, b] = p) // expected-error {{value of type 'P' is not contextually convertible to 'bool'}}
    ;
  switch (auto [a, b] = p) { // expected-error {{}}
  }
  if (auto [a, b] = array) // expected-error {{an array type is not allowed here}}
    ;
  if (auto &[a, b] = array)
    a = b;
  a = 1; // expected-error {{use of undeclared identifier 'a'}}
}
