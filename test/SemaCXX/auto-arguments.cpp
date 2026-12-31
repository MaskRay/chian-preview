// RUN: %S/Inputs/verify.py %s -std=c++20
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
// `auto` means the value: an object that is no constant is no argument, but a reference to it is.
namespace values {
int x, number(), array[2];
int *const no_constant = &x;
constexpr int *constant = &x;
const int late = number();
struct S {
  int i;
};
constexpr S object{1};
template <auto> struct Value {};
template <auto *> struct Pointer {};
template <auto &> struct Reference {};
template <decltype(auto)> struct Any {};
Value<constant> v1;
Value<array> v2;
Pointer<constant> v3;
Reference<no_constant> v4;
Any<(no_constant)> v5;
Value<no_constant> e1;   // expected-error {{non-type template argument is not a constant expression}}
Value<late> e2;          // expected-error {{non-type template argument is not a constant expression}}
Pointer<no_constant> e3; // expected-error {{non-type template argument is not a constant expression}}
Any<no_constant> e4;     // expected-error {{non-type template argument is not a constant expression}}
template <auto> char f();
template <auto &> int f();
static_assert(sizeof(f<no_constant>()) == sizeof(int));
static_assert(sizeof(f<late>()) == sizeof(int));
} // namespace values
