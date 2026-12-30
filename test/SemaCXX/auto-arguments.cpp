// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
// "auto" as an argument of a template, also in parameters, whose types are read twice, and in the type of a value.
template <class T> struct A {};
template <class T, class U> struct Pair {};
template <class T> concept Any = true;
void f1(A<auto> a) {} // expected-error {{'auto' not allowed in template argument}}
void f2(A<auto *> a) {} // expected-error {{'auto' not allowed in template argument}}
void f3(auto x, Pair<int, Any auto> a) {} // expected-error {{'auto' not allowed in template argument}}
auto l = [](auto, A<auto> a) {}; // expected-error {{'auto' not allowed in template argument}}
A<auto> v; // expected-error {{'auto' not allowed in template argument}}

A<auto (*)() -> int> pointer;
A<decltype([](auto x) { return x; })> lambda;
void g1(A<auto (int) -> int>, auto x) {}
void g2(auto x, A<int> y) {}
void use() {
  g1({}, 2);
  g2(1, A<int>());
}

int i;
template <const auto *p> struct Pointer {};
template <auto &r> struct Reference {};
Pointer<&i> p1;
Pointer<i> p2; // expected-error {{'const auto *'}}
Reference<i> r1;
Reference<3> r2; // expected-error {{value of type 'int' is not implicitly convertible to}}
