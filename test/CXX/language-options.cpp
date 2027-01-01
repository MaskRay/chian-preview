// -fno-operator-names, -fno-threadsafe-statics and -fconstexpr-steps=.
// RUN: lamvil++ -fno-clang -fno-operator-names -fno-threadsafe-statics -fconstexpr-steps=10000000 %s -o %t && %t | FileCheck %s
// RUN: llvm-nm %t | not grep __cxa_guard
// RUN: not lamvil++ -fno-clang -fsyntax-only %s 2>&1 | FileCheck %s --check-prefix=NAMES
// NAMES: language-options.cpp:[[#@LINE+1]]:{{.*}} error:
#define and 2
extern "C" int printf(const char *, ...);
struct S {
  int bitor = 1;
  S() { printf("S\n"); }
  ~S() { printf("~S\n"); }
  int not(int xor) { return bitor + xor; }
};
#if and != 2 || defined(__cpp_threadsafe_static_init)
#error
#endif

int count(int n) {
  static S s;
  static int first = n;
  return s.not(first) * 10 + n;
}

constexpr unsigned sum(unsigned n) {
  unsigned r = 0;
  for (unsigned i = 0; i != n; ++i)
    r += i ^ 1;
  return r;
}
// The limit without the option is lower.
static_assert(sum(2000000) == 2839207360u, "");

int main() {
  // CHECK: S
  // CHECK-NEXT: 65 66
  // CHECK-NEXT: ~S
  const int a = count(5), b = count(6);
  printf("%d %d\n", a, b);
}
