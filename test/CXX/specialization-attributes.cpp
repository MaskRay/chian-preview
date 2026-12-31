// An explicit specialization has the attributes of its template and of its earlier declarations.
// RUN: lamvil++ -std=c++20 -c %s -o %t.o
// RUN: readelf -sW %t.o | FileCheck %s
#define HIDDEN __attribute__((visibility("hidden")))
#define WEAK __attribute__((weak))
#define TAG __attribute__((abi_tag("t")))
template <class T> struct A {
  HIDDEN void f();
  WEAK void g();
  TAG void h();
  HIDDEN static int a;
  static int b;
};
// CHECK-DAG: GLOBAL HIDDEN {{.*}} _ZN1AIiE1fEv
template <> void A<int>::f() {}
// CHECK-DAG: WEAK DEFAULT {{.*}} _ZN1AIiE1gEv
template <> void A<int>::g() {}
// CHECK-DAG: GLOBAL DEFAULT {{.*}} _ZN1AIiE1hB1tEv
template <> void A<int>::h() {}
// CHECK-DAG: GLOBAL HIDDEN {{.*}} _ZN1AIiE1aE
template <> int A<int>::a = 1;
// CHECK-DAG: GLOBAL HIDDEN {{.*}} _ZN1AIiE1bE
template <> HIDDEN int A<int>::b;
template <> int A<int>::b = 1;

template <class T> void f();
template <class T> HIDDEN WEAK void g();
// CHECK-DAG: GLOBAL HIDDEN {{.*}} _Z1fIiEvv
template <> HIDDEN void f<int>();
template <> void f<int>() {}
// CHECK-DAG: WEAK DEFAULT {{.*}} _Z1fIcEvv
template <> WEAK void f<char>();
template <> void f<char>() {}
// CHECK-DAG: WEAK HIDDEN {{.*}} _Z1gIiEvv
template <> void g<int>() {}
// CHECK-DAG: WEAK DEFAULT {{.*}} _Z1gIcEvv
template <> __attribute__((visibility("default"))) void g<char>() {}

// Whether calls are inlined is not inherited.
// CHECK-DAG: WEAK DEFAULT {{.*}} _Z1iIiEiT_
template <class T> __attribute__((always_inline)) inline int i(T) { return 0; }
template <> inline int i(int x) { return x; }
int call() { return i(1); }

// A variable template only gives its visibility.
// CHECK-DAG: GLOBAL HIDDEN {{.*}} _Z1vIiE
template <class T> HIDDEN WEAK int v = 1;
template <> int v<int> = 2;

// In C++ the word in the pragma is a keyword.
#pragma GCC visibility push(protected)
// CHECK-DAG: GLOBAL PROTECTED {{.*}} _Z1pv
void p() {}
#pragma GCC visibility pop
// CHECK-DAG: GLOBAL DEFAULT {{.*}} _Z1qv
void q() {}
