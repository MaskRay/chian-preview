// What the inliner learns from the source: a function that is likely in no other
// file can go if it has one call, and the keyword inline allows for more code.
// RUN: rm -rf %t && split-file %s %t && cd %t
// RUN: lamvil++ -fno-clang -O2 -emit-llvm main.cpp -o - | FileCheck %s --implicit-check-not=define
// CHECK-DAG: define {{.*}} @_ZNK1S7membersEi(
// CHECK-DAG: define {{.*}} @_ZN6Header4onceEi(
// CHECK-DAG: define {{.*}} @_Z4testiRK1S(
//--- main.cpp
#include "declares-once.h"
#define STEP x = x * 31 ^ x >> 3;
#define SOME STEP STEP STEP STEP
#define MORE SOME SOME SOME SOME SOME SOME SOME
template <class T> int once(T x) { MORE MORE MORE return x; }
struct S {
  int members(int x) const { MORE return x; }
  inline int hinted(int x) const { MORE return x; }
};
inline int Header::once(int x) { MORE MORE MORE return x; }
int test(int x, const S &s) {
  return once(x) + Header::once(x) + s.members(x) + s.members(x + 1) + s.hinted(x) + s.hinted(x + 1);
}
//--- declares-once.h
struct Header { static int once(int x); };
