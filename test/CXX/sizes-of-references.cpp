// What references and this point to has at least the size of a base of the class, so loads move out of loops.
// RUN: lamvil++ -fno-clang -O0 -emit-llvm %s -o - | FileCheck %s
// RUN: lamvil++ -fno-clang -O2 -emit-llvm %s -o - | FileCheck --check-prefix=O2 %s
struct Incomplete;
struct Empty {};
struct A {
  virtual ~A();
  long a;
  int b;
};
struct B : virtual A {
  virtual int get();
  int c;
};
using Function = void();
// CHECK: @_Z10references{{.*}}(ptr align 8 dereferenceable(20) %v0, ptr align 8 dereferenceable(12) %v1, ptr align 1 dereferenceable(1) %v2, ptr %v3, ptr align 4 dereferenceable(12) %v4, ptr %v5, ptr %v6, ptr %v7)
void references(A &, const B &, Empty &&, Incomplete &, int (&)[3], int (&)[], Function &, A *) {}
// CHECK: @_ZN1B3getEv(ptr align 8 dereferenceable(12) %v0)
int B::get() { return c; }
// The object of a thunk is a base.
struct D {
  virtual int f();
  long d[4];
};
struct E : A, D {
  int f() override;
  long e;
};
// CHECK: @_ZN1E1fEv(ptr align 8 dereferenceable(72) %v0)
// CHECK: @_ZThn24_N1E1fEv(ptr %v0)
int E::f() { return 1; }
// O2-LABEL: @_Z3sumRKiPii(
// O2:         load i32, ptr %v0
// O2:         phi
// O2-NOT:     load i32, ptr %v0
int sum(const int &x, int *p, int n) {
  int result = 0;
  for (int i = 0; i < n; ++i)
    if (p[i])
      result += x;
  return result;
}
