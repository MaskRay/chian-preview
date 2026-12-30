// Clauses, filters, landing pads with phis, and cleanups, against clang.
// RUN: clang++ -w -std=c++14 %s -o %t.ref && %t.ref > %t.expected
// RUN: lamvil++ -w -std=c++14 -O0 -stats %s -o %t.O0 2>&1 | FileCheck %s --implicit-check-not=direct: && %t.O0 | diff %t.expected -
// RUN: lamvil++ -w -std=c++14 -O1 -stats %s -o %t.O1 2>&1 | FileCheck %s --implicit-check-not=direct: && %t.O1 | diff %t.expected -
// RUN: lamvil++ -w -std=c++14 -O2 -stats %s -o %t.O2 2>&1 | FileCheck %s --implicit-check-not=select: && %t.O2 | diff %t.expected -
// CHECK: stats
#include <cstdio>
#include <cstdlib>
#include <exception>

struct A {};
struct B : A {};
struct D {
  int n;
  ~D() { printf("~D %d\n", n); }
};

void raise(int k) {
  if (k == 0)
    throw B();
  if (k == 1)
    throw 5;
  if (k == 2)
    throw 2.5;
}
void noThrow(int k) throw() { raise(k); }
void onlyInt(int k) throw(int, A) { raise(k); }

int catchAll(int k) {
  int state = 10;
  D d{k};
  try {
    raise(k - 1);
    state = 20;
    try {
      raise(k);
      state = 30;
      return 0;
    } catch (int x) {
      printf("int %d\n", x);
      throw;
    }
  } catch (A &) {
    return state + 1;
  } catch (int) {
    return state + 2;
  } catch (...) {
    return state + 3;
  }
}

void onTerminate() {
  puts("terminate");
  fflush(stdout);
  _Exit(0);
}

int main() {
  std::set_terminate(onTerminate);
  for (int k = 0; k < 5; ++k)
    printf("%d\n", catchAll(k));
  try {
    onlyInt(1);
  } catch (int x) {
    printf("%d\n", x);
  }
  noThrow(3);
  noThrow(1);
}
