// An operator new[] with a pointer, as of an arena, is no placement new of the library: the array has a cookie.
// RUN: lamvil++ -fno-clang -std=c++20 %s -o %t && %t | FileCheck %s
#include <cstdio>
#include <cstdlib>
#include <new>
struct Arena {
  int num_allocated = 0;
};
void *operator new[](std::size_t n, Arena *a) {
  ++a->num_allocated;
  printf("new[] %zu\n", n);
  return malloc(n);
}
void operator delete[](void *p) noexcept {
  printf("delete[]\n");
  free(p);
}
struct Counted {
  static inline int num_alive = 0;
  long value = 7;
  Counted() { ++num_alive; }
  ~Counted() { --num_alive; }
};
int main() {
  Arena arena;
  // CHECK: new[] 32
  Counted *p = new (&arena) Counted[3];
  // CHECK-NEXT: delete[]
  delete[] p;
  // CHECK-NEXT: 0 alive, 1 allocated
  printf("%d alive, %d allocated\n", Counted::num_alive, arena.num_allocated);
  // That of the library has none.
  alignas(Counted) char memory[sizeof(Counted) * 2];
  Counted *q = new (memory) Counted[2];
  // CHECK-NEXT: 0
  printf("%td\n", (char *)q - memory);
}
