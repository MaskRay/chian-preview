// The classes of parameters that only the thunks of a virtual base need so far are instantiated for them.
// RUN: lamvil++ -std=c++17 -c %s -o %t.o
// RUN: llvm-nm %t.o | FileCheck %s
template <class T> struct A {
  T v[3];
  ~A() {}
};
template <class T> struct P { T v; };
struct B {
  int data;
  virtual void f(A<int>);
  virtual P<long[9]> g(P<char>);
};
struct C : virtual B {
  void f(A<int>) override {}
  P<long[9]> g(P<char>) override { return {}; }
};
C c;
// CHECK-DAG: W _ZTv0_n24_N1C1fE1AIiE
// CHECK-DAG: W _ZTv0_n32_N1C1gE1PIcE
