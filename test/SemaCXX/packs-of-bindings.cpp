// RUN: %S/Inputs/verify.py %s -std=c++26
struct A {
  int a, b, c;
};
auto [... at_file_scope] = A(); // expected-error {{pack declaration outside of template}}
void function() {
  auto [... x] = A(); // expected-error {{pack declaration outside of template}}
  [](auto t) { auto [... y] = t; }(A());
}
template <class T> void names() {
  auto [... x, ... y] = T(); // expected-error {{multiple packs in structured binding declaration}}
}
template <class T> void uses() {
  auto [a, ... x] = T();
  x; // expected-error {{expression contains unexpanded parameter pack 'x'}}
}
template <class T> void counts() {
  auto [a, b, c, ... none] = T();
  static_assert(sizeof...(none) == 0);
  auto [d, e, f, g, ... x] = T(); // expected-error {{type 'A' binds to 3 elements, but 5 names were provided}}
  auto [... y] = 1; // expected-error {{cannot bind non-class, non-array type 'int'}}
}
template <class T> void assignments() {
  const auto [a, ... x, b] = T();
  ((x = 1), ...); // expected-error {{cannot assign to variable 'x' with const-qualified type 'const int'}}
  b = 1; // expected-error {{cannot assign to variable 'b' with const-qualified type 'const int'}}
}
template <class T> void lengths() {
  auto [a, ... x] = T();
  auto [... y] = T();
  int sums[] = {x + y...}; // expected-error {{that have different lengths}}
}
template <class T> void captures() {
  auto [... x] = T();
  [] { return (x + ...); }(); // expected-error 1+ {{variable 'x' cannot be implicitly captured in a lambda with no capture-default specified}} expected-note 0+ {{}}
}
template void counts<A>(); // expected-note 1+ {{}}
template void assignments<A>(); // expected-note 1+ {{}}
template void lengths<A>(); // expected-note 1+ {{}}
template void captures<A>(); // expected-note 1+ {{}}
