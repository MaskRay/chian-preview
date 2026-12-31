// RUN: %S/Inputs/verify.py %s -std=c++20
// RUN: lamvil++ -fno-clang -std=c++20 -fsyntax-only -Wno-parentheses -DALLOWED %s
struct Class {
  int i;
  Class operator<(Class) const;
  bool operator>(int) const;
};
struct Ordered { int i; int operator<=>(Ordered) const; };
enum E { e0, e1 };
enum F { f0 };
Class operator<(F, F);
bool operator>(Class, F);

bool a1(int x) { return 1 < x < 5; } // expected-error {{chained comparison 'X < Y < Z' does not behave the same as a mathematical expression}}
bool a2(int x) { return 1 < x <= 5 && 1 >= x > 2; } // expected-error 2 {{chained comparison}}
bool a3(int *p, int *q) { return p < q < 1; } // expected-error {{chained comparison}}
bool a4(E e) { return e < e1 < 1; } // expected-error {{chained comparison}}
int a5 = sizeof(1 < 2 < 3); // expected-error {{chained comparison}}
#ifndef ALLOWED
template <class T> bool a6(T x) { return x < 1 < 1; } // expected-error {{chained comparison}}
bool a7 = a6(1);
template <class T> bool a8(int x) { return 1 < x < 5; } // expected-error {{chained comparison}}
#endif

bool b1(int x) { return (1 < x) < 5 && 1 < (x < 5); }
bool b2(int x) { return x == 1 < 5 || 1 < x == 5 > 3 || 1 < x != 0; }
bool b3(Class x) { return x < x > 1 || x > 1 == 0; }
bool b4(F x) { return x < f0 > f0; }
bool b5(Ordered x) { return (x < x) < 1 && x < x == 1; }
template <class T> bool b6(T x) { return x < 1 < 1; }
template <class T> concept Chains = requires(T t) { t < 1 < 1; };
static_assert(Chains<int>);
