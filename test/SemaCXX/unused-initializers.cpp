// Initializers and declarations of headers that nothing uses.
// RUN: %S/Inputs/verify.py %s -std=c++20
// RUN: not lamvil++ -fno-clang -w -DDEPTH -c %s -o /dev/null 2>&1 | FileCheck %s
// CHECK: error: recursive template instantiation exceeded maximum depth of 1024
#ifdef DEPTH
template <int n> struct A { static int a; };
template <int n> int A<n>::a = A<n - 1>::a;
int a = A<5>::a;
#else
// In the main file it is ignored: what follows is not of the system.
#pragma GCC system_header
#include "Inputs/unused.h"
struct A {
  int *p = 1.5; // expected-error {{'int *' with an rvalue of type 'double'}}
};
// Once, where it is written.
struct TwoConstructors {
  int *p = 1.5; // expected-error {{'int *' with an rvalue of type 'double'}}
  TwoConstructors() {}
  TwoConstructors(int) {}
};
struct Parameters {
  void f(int *p = 1.5); // expected-error {{cannot initialize a parameter of type 'int *'}}
  void g(int, int *p = 1.5) {} // expected-error {{cannot initialize a parameter of type 'int *'}}
};
void declared(int *p = 1.5); // expected-error {{cannot initialize a parameter of type 'int *'}}
consteval int positive(int n) { return n > 0 ? n : throw 1; }
consteval int no_call(int n = positive(0)) { return n; }
inline void defined(int *p = 1.5) {} // expected-error {{cannot initialize a parameter of type 'int *'}}
void uses_declared() {
  declared();
  declared();
}
struct StaticMembers {
  static constexpr int *p = 1.5; // expected-error {{cannot initialize a variable of type 'int *}}
};
// They instantiate nothing.
template <class T> int instance(T) { return T::nothing; }
struct NoInstance {
  int x = instance(1);
  void f(int x = instance(1));
};
struct WithTemplate {
  template <class T> T field; // expected-error {{non-static data member 'field' cannot be declared as a template}}
  template <class T> static T variable;
  template <> int variable<int>;
};
#endif
