// static_cast<T &&> and (const T &) of a bit-field or of an element of a vector makes a temporary.
// [class.temporary]/6: it lives as long as the reference. clang destroys it earlier, so this is not compared with clang.
// RUN: lamvil++ -fno-clang -O0 %s -o %t && %t | FileCheck %s
// RUN: lamvil++ -fno-clang -O2 %s -o %t && %t | FileCheck %s
extern "C" int printf(const char *, ...);
typedef int V __attribute__((vector_size(16)));
struct B { int i : 4; };
int take(int &&x) { return ++x; }
int main() {
  V v = {1, 2, 3, 4};
  B b = {5};
  int &&x = static_cast<int &&>(v[1]);
  x = 7;
  int y = static_cast<int &&>(v[2]), z = take(static_cast<int &&>(v[3]));
  printf("%d %d %d %d\n", v[1], x, y, z); // CHECK: 2 7 3 5
  int w = take(static_cast<int &&>(b.i)), u = static_cast<int &&>(b.i = 3);
  printf("%d %d %d\n", w, u, b.i); // CHECK-NEXT: 6 3 3
  const int &c = (const int &)b.i, &d = (const int &)v[0];
  b.i = 4, v[0] = 8;
  printf("%d %d\n", c, d); // CHECK-NEXT: 3 1
}
