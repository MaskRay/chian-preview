// RUN: lamvil++ -fno-clang -fnew-frontend -std=c++17 -w -c %s -o %t && nm %t | FileCheck %s
int before(), over(int), over(char);
extern int variable;
template <class T> int pattern(T) { return 1; }
static int internal() { return 1; }
#pragma weak before
#pragma weak over
#pragma weak variable
#pragma weak pattern
#pragma weak internal
#pragma weak later
#pragma weak later_in_c
#pragma weak in_namespace
#pragma weak nowhere
// Behind the pragma only what has no mangled name.
int later();
extern "C" int later_in_c();
namespace n {
extern "C" int in_namespace();
int before();
} // namespace n
struct S {
  int later();
};
int S::later() { return 1; }
extern "C" int defined() { return 1; }
#pragma weak defined

// CHECK-DAG: W defined
// CHECK-DAG: w in_namespace
// CHECK-DAG: w later_in_c
// CHECK-DAG: w variable
// CHECK-DAG: w _Z6beforev
// CHECK-DAG: U _Z4overi
// CHECK-DAG: U _Z5laterv
// CHECK-DAG: U _ZN1n6beforeEv
// CHECK-DAG: T _ZN1S5laterEv
// CHECK-DAG: W _Z7patternIiEiT_
// CHECK-DAG: t _ZL8internalv
int use() {
  return before() + over(1) + variable + pattern(1) + internal() + later() + (later_in_c ? later_in_c() : 0) +
         n::in_namespace() + n::before() + S().later();
}
