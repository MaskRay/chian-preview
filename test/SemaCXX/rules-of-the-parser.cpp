// RUN: %S/Inputs/verify.py %s -std=c++23
// The branches of "if consteval" are blocks.
constexpr int blocks(bool b) {
  if consteval { return 1; } else { return 2; }
  if !consteval [[likely]] { return 1; } else [[unlikely]] { return 2; }
  if consteval return 1; // expected-error {{expected { after consteval}}
  if consteval { return 1; } else return 2; // expected-error {{expected { after else}}
  if consteval { return 1; } else if (b) { return 2; } // expected-error {{expected { after else}}
  return 3;
}
// [class.mem.general]: no member of an anonymous union has the name of the class.
struct InUnion { InUnion(); union { int InUnion; }; }; // expected-error {{redeclares 'InUnion'}}
namespace names { int n; }
struct WithDirective {
  using namespace names; // expected-error {{'using namespace' is not allowed in classes}}
};
// [dcl.fct.default]/4
struct Plain { void f(int); };
void Plain::f(int = 1) {}
template <class T> struct Pattern {
  Pattern(int, int);
  void f(int);
  struct Inner { void f(int); };
  friend void of_friend(int);
};
void of_friend(int = 1) {}
template <class T> Pattern<T>::Pattern(int, int = 1) {} // expected-error {{default arguments cannot be added}}
template <class T> void Pattern<T>::f(int = 1) {} // expected-error {{default arguments cannot be added}}
template <class T> void Pattern<T>::Inner::f(int = 1) {} // expected-error {{default arguments cannot be added}}
auto missing = [](int = 1, int k) {}; // expected-error {{missing default argument on parameter 'k'}}
auto missing_in_generic = [](auto = 1, int k) {}; // expected-error {{missing default argument on parameter 'k'}}
auto pack_behind = [](int = 1, auto... k) {};
// A trailing return type belongs to the whole declarator.
auto (*pointer)() -> int;
auto (*parameter)(auto (*)() -> int) -> int;
auto (name)() -> int;
auto (*result())() -> int;
auto (nested() -> int); // expected-error {{trailing return type may not be nested within parentheses}}
auto ((*nested_pointer)() -> int); // expected-error {{trailing return type may not be nested within parentheses}}
namespace names { int main; }
extern int main; // expected-error {{main cannot be declared as a variable in the global scope}}
