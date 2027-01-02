// Initializers and declarations of headers that nothing uses.
// RUN: rm -rf %t && split-file %s %t && cd %t
// RUN: %S/Inputs/verify.py main.cpp -std=c++20
// RUN: not lamvil++ -fno-clang -w -DDEPTH -c main.cpp -o /dev/null 2>&1 | FileCheck %s
// CHECK: error: recursive template instantiation exceeded maximum depth of 1024
//--- main.cpp
#ifdef DEPTH
template <int n> struct A { static int a; };
template <int n> int A<n>::a = A<n - 1>::a;
int a = A<5>::a;
#else
// In the main file it is ignored: what follows is not of the system.
#pragma GCC system_header
#include "unused.h"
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

// Default arguments that redeclarations add.
struct Redeclared {
  static int count();
  int member(int a, int b);
  int valid(int a, int b);
};
int Redeclared::member(int a, int b = "b") { return a; } // expected-error {{cannot initialize a parameter of type 'int' with an lvalue of type 'const char[2]'}}
int Redeclared::valid(int a, int b = count()) { return a; }
int redeclared(int a, int b);
int redeclared(int a, int b = Redeclared::count);
// expected-error@-1 {{cannot initialize a parameter of type 'int' with an lvalue of type 'int ()'}}
#endif
//--- unused.h
// Nothing in the file that includes it names any of this.
inline int body() { int *p = 1.5; return 0; } // expected-error {{cannot initialize a variable of type 'int *'}}
struct Size {
  int a[-1]; // expected-error {{negative size}}
};
struct Members {
  int f() { int *p = 1.5; return 0; } // expected-error {{cannot initialize a variable of type 'int *'}}
  struct Inner {
    int *p = 1.5; // expected-error {{'int *' with an rvalue of type 'double'}}
  };
};
void function(int *p = 1.5); // expected-error {{cannot initialize a parameter of type 'int *'}}
constexpr int *constant = 1.5; // expected-error {{cannot initialize a variable of type 'int *}}
typedef int Array[-1]; // expected-error {{negative size}}
