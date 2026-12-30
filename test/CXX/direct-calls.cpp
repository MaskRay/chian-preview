// Calls whose callee is known through an alias or a constant table. A weak
// variable may be another one at run time.
// RUN: lamvil++ -fno-clang -O2 -verify -emit-llvm %s -o - | FileCheck %s

struct A {
  int x;
  A(int v);
  virtual int get(int);
};
A::A(int v) : x(v) {}
// The constructor for complete objects is an alias.
// CHECK-LABEL: define {{.*}} @_Z4makei(
// CHECK-NOT:     @_ZN1AC
// CHECK:         ret ptr
A *make(int v) { return new A(v); }

// CHECK-LABEL: define {{.*}} @_Z11callVirtuali(
// CHECK:         call {{.*}} @_ZN1A3getEi(
int callVirtual(int v) {
  A a(v);
  A *p = &a;
  return p->get(v);
}
int A::get(int v) { return x += v; }

int first(int), second(int);
struct Table {
  int number;
  int (*a)(int), (*b)(int);
  int last;
};
static const Table table = {7, first, second, 3};
extern __attribute__((weak)) const Table weak_table = {7, first, second, 3};
// CHECK-LABEL: define {{.*}} @_Z9callTablei(
// CHECK:         call {{.*}} @_Z6secondi(
// CHECK:         add {{.*}} 10
int callTable(int v) { return table.b(v) + (table.number + table.last); }
// CHECK-LABEL: define {{.*}} @_Z8callWeaki(
// CHECK:         load ptr, ptr {{.*}}@weak_table
// CHECK-NOT:     @_Z6secondi
// CHECK:         ret i32
int callWeak(int v) { return weak_table.b(v); }
