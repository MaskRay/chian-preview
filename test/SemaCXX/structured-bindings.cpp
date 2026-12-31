// The names of structured bindings with an error: their uses have none.
// RUN: %S/Inputs/verify.py %s -std=c++20
struct B {
  int a, b;
};
struct U {
  int a;
};
B make();
int no_initializer() {
  auto [x, y]; // expected-error {{structured binding declaration '[x, y]' requires an initializer; expected '=' or braced initializer list}}
  static auto [z, w]; // expected-error {{structured binding declaration '[z, w]' requires an initializer; expected '=' or braced initializer list}}
  return x + y + z + w;
}
int bad_initializer() {
  auto [x, y] = none; // expected-error {{use of undeclared identifier 'none'}}
  auto [z, w] = ; // expected-error {{expected expression}}
  static auto [u, v] = none(1) + 2; // expected-error {{use of undeclared identifier 'none'}}
  auto [m, 1] = make(); // expected-error {{expected identifier}} expected-error 0-1 {{binds to 2 elements}}
  return x + y + z + w + u + v + m;
}
int counts() {
  auto [x] = make(); // expected-error {{type 'B' binds to 2 elements, but only 1 name was provided}}
  auto [y, z, w] = make(); // expected-error {{type 'B' binds to 2 elements, but 3 names were provided}}
  auto [u, v] = U{1}; // expected-error {{type 'U' binds to 1 element, but 2 names were provided}}
  auto [m, n](make(), 1); // expected-error {{initializer for variable '[m, n]' with type 'auto' contains multiple expressions}}
  return x + y + z + w + u + v + m + n;
}
int types(int p[2]) {
  auto [x, y] = 1; // expected-error {{cannot bind non-class, non-array type 'int'}}
  auto [z, w] = p; // expected-error {{cannot bind non-class, non-array type 'int *'}}
  auto &[u, v] = make(); // expected-error {{non-const lvalue reference to type 'B' cannot bind to a temporary of type 'B'}}
  int &r = x;
  return x + y + z + w + u + v + r;
}
auto [g, h] = 1; // expected-error {{cannot bind non-class, non-array type 'int'}}
int global() { return g + h; }
template <class T> int in_template(T t) {
  auto [x, y] = t; // expected-error {{cannot bind non-class, non-array type 'int'}}
  return x + y;
}
int i = in_template(1); // expected-note 0-1 {{requested here}}
int valid() {
  [[maybe_unused]] auto [x, y] __attribute__((unused)) = make();
  int sum = 0;
  B all[2] = {};
  for (auto &[z, w] : all)
    sum += z * w;
  return sum;
}
