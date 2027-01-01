// Which operator delete a new-expression calls if the constructor throws.
// RUN: lamvil++ -fno-clang -std=c++20 %s -o %t && %t | FileCheck %s
#include <cstdio>
#include <cstdlib>
#include <new>
struct Tag {};
void operator delete(void *p) noexcept {
  printf("global");
  free(p);
}
void operator delete(void *p, std::size_t) noexcept {
  printf("global sized");
  free(p);
}
// There is no usual one in the class: nothing is called, and the expression is valid.
struct OnlyPlacement {
  OnlyPlacement() { throw 1; }
  static void operator delete(void *, Tag) { printf("placement"); }
};
// A destroying operator delete needs an object, so it is ignored.
struct Destroying {
  Destroying() { throw 1; }
  static void operator delete(Destroying *, std::destroying_delete_t) { printf("destroying"); }
};
struct Derived : Destroying {};
struct Both {
  Both() { throw 1; }
  static void operator delete(Both *, std::destroying_delete_t) { printf("destroying"); }
  static void operator delete(void *p) {
    printf("member");
    free(p);
  }
};
template <class T> void test(const char *name) {
  printf("%s: ", name);
  try {
    new T;
  } catch (int) {
  }
  puts(".");
}
int main() {
  // CHECK: OnlyPlacement: .
  test<OnlyPlacement>("OnlyPlacement");
  // CHECK-NEXT: Destroying: global sized.
  test<Destroying>("Destroying");
  // CHECK-NEXT: Derived: global sized.
  test<Derived>("Derived");
  // CHECK-NEXT: Both: member.
  test<Both>("Both");
}
