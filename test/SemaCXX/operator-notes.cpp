// The notes behind an operator that fails: why each candidate cannot be called, or which ones are equally good.
// RUN: not lamvil++ -fno-clang -std=c++20 -ferror-limit=0 -fsyntax-only %s > %t 2>&1
// RUN: FileCheck %s --implicit-check-not=note: < %t
struct B {};
struct A {
  A operator+(int *) const;
};
A operator+(A, B *);
template <class T> T *operator+(T *, A);
struct C {
  bool operator!() &;
  int &operator[](int *);
};
struct D {
  bool operator==(const D &);
};
struct E {
  operator int();
  operator long();
};
struct X {};
struct Y {
  Y(X);
};
struct Z {
  Z(X);
};
int operator*(Y, int), operator*(Z, int), operator*(B, int);
bool operator<(X, Y), operator<(Y, X);
bool operator==(Y, X), operator==(Z, X);
using F = void(int);
using G = void(long);
struct Surrogate {
  operator F *() const;
  operator G *() const;
};
struct Q;
struct P {
  bool operator==(const Q &);
};
struct Q {
  bool operator==(const P &);
};
void worse(...), worse(long), worse(short);
void f(A a, B b, const C c, const D d, E e, X x, P p, Q q, Surrogate s) {
  a + b;
  // CHECK:      :[[#@LINE-1]]:5: error: invalid operands to binary expression ('A' and 'B')
  // CHECK-NEXT: :6:5: note: candidate function not viable: no known conversion from 'B' to 'int *' for 1st argument
  // CHECK-NEXT: :8:3: note: candidate function not viable: no known conversion from 'B' to 'B *' for 2nd argument
  // CHECK-NEXT: :9:23: note: candidate template ignored: could not match 'A' with the type of the parameter for 1st argument
  !c;
  // CHECK:      :[[#@LINE-1]]:3: error: invalid argument type 'const C' to unary expression
  // CHECK-NEXT: :11:8: note: candidate function not viable: 'this' argument has type 'const C'
  c[1];
  // CHECK:      :[[#@LINE-1]]:4: error: type 'const C' does not provide a subscript operator
  // CHECK-NEXT: :12:8: note: candidate function not viable: 'this' argument has type 'const C', but the function is not marked const
  d != b;
  // The functions of != come from ==.
  // CHECK:      :[[#@LINE-2]]:5: error: invalid operands to binary expression ('const D' and 'B')
  // CHECK-NEXT: :15:8: note: candidate function not viable: 'this' argument has type 'const D', but the function is not marked const
  // CHECK-NEXT: :30:6: note: candidate function not viable: no known conversion from 'const D' to 'Y' for 1st argument
  // CHECK-NEXT: :30:24: note: candidate function not viable: no known conversion from 'const D' to 'Z' for 1st argument
  e << 1;
  // CHECK:      :[[#@LINE-1]]:5: error: use of overloaded operator '<<' is ambiguous with operands (E, int)
  // CHECK-NEXT: :[[#@LINE-2]]:5: note: built-in candidate operator<<(int, int)
  // CHECK-NEXT: :[[#@LINE-3]]:5: note: built-in candidate operator<<(long, int)
  // CHECK-COUNT-4: note: built-in candidate
  x * 1;
  // CHECK:      :[[#@LINE-1]]:5: error: use of overloaded operator '*' is ambiguous with operands (X, int)
  // CHECK-NEXT: :28:5: note: candidate function{{$}}
  // CHECK-NEXT: :28:24: note: candidate function{{$}}
  x < x;
  // CHECK:      :[[#@LINE-1]]:5: error: use of overloaded operator '<' is ambiguous with operands (X, X)
  // CHECK-NEXT: :29:6: note: candidate function{{$}}
  // CHECK-NEXT: :29:23: note: candidate function{{$}}
  p == q;
  // CHECK:      :[[#@LINE-1]]:5: error: use of overloaded operator '==' is ambiguous with operands (P, Q)
  // CHECK-NEXT: :39:8: note: candidate function{{$}}
  // CHECK-NEXT: :42:8: note: candidate function (with reversed parameter order)
  s(1.5);
  // CHECK:      :[[#@LINE-1]]:3: error: call to object of type 'Surrogate' is ambiguous
  // CHECK-NEXT: :34:3: note: conversion candidate of type 'void (*)(int)'
  // CHECK-NEXT: :35:3: note: conversion candidate of type 'void (*)(long)'
  worse(1);
  // CHECK:      :[[#@LINE-1]]:3: error: call to 'worse' is ambiguous
  // CHECK-NEXT: :44:18: note: candidate function{{$}}
  // CHECK-NEXT: :44:31: note: candidate function{{$}}
}
// A constraint that fails in the same way prints nothing.
template <class T, class U> constexpr bool has_plus = requires(T t, U u) { t + u; };
template <class T> constexpr bool has_less = requires(T t) { t < t; };
static_assert(!has_plus<A, B> && !has_less<X>);
