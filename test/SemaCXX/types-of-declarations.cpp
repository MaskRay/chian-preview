// RUN: %S/Inputs/verify.py %s -std=c++20
// "auto" and types of functions where the declaration does not permit them.
typedef int F(int);
template <class T> concept C = true;

typedef auto a1; // expected-error {{'auto' not allowed in typedef}}
typedef const auto *a2; // expected-error {{'auto' not allowed in typedef}}
typedef auto a3(int); // expected-error {{'auto' not allowed in typedef}}
typedef auto a4(int) -> int;
typedef decltype(auto) a5; // expected-error {{'decltype(auto)' not allowed in typedef}}
using a6 = auto; // expected-error {{'auto' not allowed in type alias}}
using a7 = auto (*)(int) -> int *;
using a8 = C auto &; // expected-error {{'auto' not allowed in type alias}}
template <class T> using a9 = auto; // expected-error {{'auto' not allowed in type alias}}
struct Members {
  typedef auto t; // expected-error {{'auto' not allowed in typedef}}
  F f{}; // expected-error {{initializer on function does not look like a pure-specifier}}
};

F f1{}; // expected-error {{illegal initializer (only variables can be initialized)}}
int (*f2)()(); // expected-error {{function cannot return function type}}
void functions() {
  F f{}; // expected-error {{illegal initializer (only variables can be initialized)}}
  F g;
  void h(auto); // expected-error {{templates can only be declared in namespace or class scope}}
  auto i(int, C auto *) -> int; // expected-error {{templates can only be declared in namespace or class scope}}
  auto l = [](auto x) { return x; };
  void (*p)(int) = +[](int) {};
}
