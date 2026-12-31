// Attributes of structured bindings: in front of the declaration, behind the names, in loops and templates.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t output
extern "C" int printf(const char *, ...);
struct B {
  int a, b;
};
B make() { return {1, 2}; }
typedef __UINTPTR_TYPE__ Address;
int before = 1;
alignas(64) auto [a, b] = make();
static int between = 2;
auto [c, d] __attribute__((aligned(128))) = make();
template <int N> int local() {
  char small = 0;
  alignas(N) auto [x, y] = make();
  auto [z, w] __attribute__((aligned(2 * N))) = make();
  static int count = 0;
  alignas(4 * N) static auto [u, v] = make();
  return Address(&x) % N + Address(&z) % (2 * N) + Address(&u) % (4 * N) + small + count;
}
int loop() {
  B all[3] = {{1, 2}, {3, 4}, {5, 6}};
  int sum = 0;
  for (alignas(32) auto [x, y] : all)
    sum += Address(&x) % 32 + x * y;
  return sum;
}
int main() {
  printf("%d %d %d\n", before, between, int(Address(&a) % 64 + Address(&c) % 128));
  printf("%d %d %d %d\n", local<32>(), local<64>(), loop(), a + b + c + d);
}
