// A part of a class that is a pointer is passed as one, also if an empty base class or member is at the same offset.
// Passes do not see what an integer points to.
// RUN: lamvil++ -fno-clang -std=c++20 -O0 -emit-llvm %s -o - | FileCheck %s
struct Empty {};
struct Other {};
template <class T> struct Iterator : Empty { T *current; };
struct Members { [[no_unique_address]] Empty a; [[no_unique_address]] Other b; int *p; long n; };
struct Second : Empty { long n; int *p; };
union Any { long n; int *p; };
struct Integers : Empty { long n; int i; };

// CHECK: define dso_local ptr @_Z7advance8IteratorIiE(ptr
Iterator<int> advance(Iterator<int> i) { return ++i.current, i; }
// CHECK: define dso_local { ptr, i64 } @_Z7members7Members(ptr {{.*}}, i64
Members members(Members m) { return m; }
// CHECK: define dso_local { i64, ptr } @_Z6second6Second(i64 {{.*}}, ptr
Second second(Second s) { return s; }
// CHECK: define dso_local ptr @_Z3any3Any(ptr
Any any(Any a) { return a; }
// CHECK: define dso_local { i64, i64 } @_Z8integers8Integers(i64 {{.*}}, i64
Integers integers(Integers i) { return i; }
