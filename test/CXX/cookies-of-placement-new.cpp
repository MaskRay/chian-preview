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
// The class has a trivial destructor, but its operator delete[] needs the size.
struct SizedAligned {
  long value;
  static void operator delete[](void *p, std::size_t n, std::align_val_t a) {
    printf("%zu aligned to %zu\n", n, std::size_t(a));
    free(p);
  }
};
// For an over-aligned type, the aligned function is selected although there is one without a size.
struct alignas(32) OverAligned {
  static void *operator new[](std::size_t n) { return aligned_alloc(32, n); }
  static void operator delete[](void *p) { printf("not aligned\n"); }
  static void operator delete[](void *p, std::size_t n, std::align_val_t a) {
    printf("%zu aligned to %zu\n", n, std::size_t(a));
    free(p);
  }
};
// The functions of the bases are ambiguous, which is no error for ::new and ::delete.
struct Base1 {
  static void operator delete[](void *, std::size_t);
};
struct Base2 {
  static void operator delete[](void *, std::size_t);
};
struct Ambiguous : Base1, Base2 {
  long value;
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
  // CHECK-NEXT: 32 aligned to 8
  delete[] new SizedAligned[3];
  // CHECK-NEXT: 96 aligned to 32
  delete[] new OverAligned[2];
  // CHECK-NEXT: delete[]
  ::delete[] ::new Ambiguous[2];
}
