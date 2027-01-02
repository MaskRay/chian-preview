// [expr.new]/8: an array that is too large, or has fewer elements than the initializer, is not allocated. clang calls the
// allocation function with the size -1.
// RUN: lamvil++ -fno-clang -std=c++20 %s -o %t && %t | FileCheck %s
// RUN: lamvil++ -fno-clang -std=c++20 -O2 %s -o %t && %t | FileCheck %s
// RUN: lamvil++ -fno-clang -std=c++20 -fno-exceptions -DNO_EXCEPTIONS -c %s -o %t.o && llvm-nm %t.o | FileCheck %s --check-prefix=NONE
// NONE-NOT: __cxa_throw_bad_array_new_length
#include <cstdio>
#include <cstdlib>
#include <new>
struct Temp { int i; Temp(int i) : i(i) { printf("+%d ", i); } ~Temp() { printf("-%d ", i); } operator int() const { return i; } };
struct Pool { long v[2]; static void *operator new[](size_t n) { printf("pool%zu ", n); return malloc(n); } static void operator delete[](void *p) { free(p); } };
// The size of an array of Quiet is stored in front of it.
struct Quiet { ~Quiet() {} int i = 1; static void *operator new[](size_t n, int k) noexcept { printf("quiet%zu,%d ", n, k); return k ? malloc(n) : nullptr; } static void operator delete[](void *p) { free(p); } };
alignas(16) char buffer[64];
int *plain(int n) { return new int[n]; }
#ifndef NO_EXCEPTIONS
template <class F> void run(const char *name, F f) {
  printf("%s: ", name);
  try { printf(f() ? "object\n" : "null\n"); } catch (std::bad_array_new_length &) { printf("length\n"); }
}
void all(int n) {
  printf("%d\n", n);
  run("int", [&] { int *p = plain(n); delete[] p; return true; });
  run("list", [&] { char *volatile p = new char[n]{'a', 'b', 'c'}; delete[] p; return true; });
  run("pool", [&] { Pool *volatile p = new Pool[n]; delete[] p; return true; });
  run("quiet", [&] { Quiet *volatile p = new (Temp(n > 2)) Quiet[n]; delete[] p; return p != nullptr; });
  run("temporary", [&] { Temp t(1); int *volatile p = new int[Temp(n)]{Temp(5)}; delete[] p; return true; });
  run("placement", [&] { int *volatile p = new (buffer) int[n]{1}; return p != nullptr; });
}
int main() { all(-1); all(0); all(4); }
#endif
// CHECK:      -1
// CHECK-NEXT: int: length
// CHECK-NEXT: list: length
// CHECK-NEXT: pool: length
// CHECK-NEXT: quiet: null
// CHECK-NEXT: temporary: +1 +-1 --1 -1 length
// CHECK-NEXT: placement: null
// CHECK-NEXT: 0
// CHECK-NEXT: int: object
// CHECK-NEXT: list: length
// CHECK-NEXT: pool: pool0 object
// CHECK-NEXT: quiet: +0 quiet8,0 -0 null
// CHECK-NEXT: temporary: +1 +0 -0 -1 length
// CHECK-NEXT: placement: null
// CHECK-NEXT: 4
// CHECK-NEXT: int: object
// CHECK-NEXT: list: object
// CHECK-NEXT: pool: pool64 object
// CHECK-NEXT: quiet: +1 quiet24,1 -1 object
// CHECK-NEXT: temporary: +1 +4 +5 -5 -4 -1 object
// CHECK-NEXT: placement: object
