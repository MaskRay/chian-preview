// The attribute internal_linkage of functions, variables and classes.
// RUN: lamvil++ -std=c++20 -c %s -o %t.o
// RUN: readelf -sW %t.o | FileCheck %s --implicit-check-not='GLOBAL DEFAULT {{.*}} _Z' --implicit-check-not='WEAK DEFAULT {{.*}} _Z'
#define INTERNAL __attribute__((internal_linkage))
// CHECK-DAG: LOCAL DEFAULT {{.*}} _Z{{L?}}1fv
INTERNAL void f();
void f() {}
// CHECK-DAG: LOCAL DEFAULT {{.*}}1xE
struct S {
  INTERNAL void g() {}
  INTERNAL static int x;
};
int S::x = 1;
struct INTERNAL A {
  void h();
};
// CHECK-DAG: LOCAL DEFAULT {{.*}}1hEv
void A::h() {}
template <class T> INTERNAL void t() {}
// With such an argument no other file can name the instance.
// CHECK-DAG: LOCAL DEFAULT {{.*}} _Z4with{{.*}}
template <class T> void with(T) {}
// CHECK-DAG: GLOBAL DEFAULT {{.*}} main
int main() {
  f();
  S().g();
  A().h();
  t<int>();
  with(A());
  return S::x - 1;
}
