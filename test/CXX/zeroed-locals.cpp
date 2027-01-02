// -ftrivial-auto-var-init=zero and =pattern, in C++ and C. Each function runs on a stack full of other bytes.
// RUN: lamvil++ -fno-clang -w -O0 -ftrivial-auto-var-init=zero %s -o %t && %t | FileCheck %s
// RUN: lamvil++ -fno-clang -w -O2 -ftrivial-auto-var-init=zero %s -o %t && %t | FileCheck %s
// RUN: lamvil -fno-clang -w -x c -O0 -ftrivial-auto-var-init=zero %s -o %t && %t | FileCheck %s
// RUN: lamvil -fno-clang -w -x c -O2 -ftrivial-auto-var-init=zero %s -o %t && %t | FileCheck %s
// RUN: lamvil++ -fno-clang -w -O0 -ftrivial-auto-var-init=pattern %s -o %t && %t | FileCheck %s --check-prefix=PATTERN
// RUN: lamvil -fno-clang -w -x c -O2 -ftrivial-auto-var-init=pattern %s -o %t && %t | FileCheck %s --check-prefix=PATTERN
// The last option counts.
// RUN: lamvil -fno-clang -w -x c -O0 -S -ftrivial-auto-var-init=zero -ftrivial-auto-var-init=uninitialized %s -o %t.1
// RUN: lamvil -fno-clang -w -x c -O0 -S %s -o %t.2 && cmp %t.1 %t.2
#ifdef __cplusplus
extern "C"
#endif
int printf(const char *, ...);
#define NOINLINE __attribute__((noinline))
struct P { char c; long l; short s; };

NOINLINE void dirty() {
  volatile char b[4096];
  for (int i = 0; i < 4096; i++)
    b[i] = 0x5a;
}
NOINLINE long sum(const void *p, unsigned long n) {
  __asm__ volatile("" : : : "memory");
  long s = 0;
  for (unsigned long i = 0; i < n; i++)
    s += ((const unsigned char *)p)[i];
  return s;
}
#define SUM(x) sum(&x, sizeof(x))
#define TEST(name, n, ...)                                                                                             \
  NOINLINE long name(int n) { __VA_ARGS__ }
TEST(scalar, n, int x; return SUM(x);)
TEST(long_double, n, long double x; return SUM(x);)
TEST(array, n, char x[100]; return SUM(x);)
TEST(record, n, struct P x; return SUM(x);)
TEST(padding, n, struct P x = {1, n, 2}; return SUM(x);)
TEST(variable_array, n, int x[n]; return SUM(x);)
TEST(from_alloca, n, char *x = (char *)__builtin_alloca(n++); return sum(x, 8) + n;)
TEST(itself, n, int x = x + 1; return x;)
TEST(unless_marked, n, int x __attribute__((uninitialized)); x = n; return x;)
// The declarations are passed.
NOINLINE long by_goto(int n) {
  if (n)
    goto in;
  {
    int x;
    struct P p;
  in:
    return SUM(x) + SUM(p);
  }
}
NOINLINE long by_switch(int n) {
  switch (n) {
    int x;
    char b[20];
  case 8:
    return SUM(x) + SUM(b);
  }
  return n;
}
// Each time that the scope is entered.
NOINLINE long again(int n) {
  long result = 0;
  while (n--) {
    int x;
    result += SUM(x);
    x = n + 1;
    SUM(x);
  }
  return result;
}
#ifdef __cplusplus
struct Member {
  int set, not_set;
  Member() : set(1) {}
};
NOINLINE long constructor(int) { Member m; return SUM(m); }
#else
long constructor(int n) { return 1; }
#endif

#define RUN(name) dirty(), printf(#name " %ld\n", name(8))
int main() {
  RUN(scalar);          // CHECK: scalar 0
                        // PATTERN: scalar 680
  RUN(long_double);     // CHECK-NEXT: long_double 0
                        // PATTERN-NEXT: long_double 2720
  RUN(array);           // CHECK-NEXT: array 0
                        // PATTERN-NEXT: array 17000
  RUN(record);          // CHECK-NEXT: record 0
                        // PATTERN-NEXT: record 4080
  RUN(padding);         // CHECK-NEXT: padding 11
                        // PATTERN-NEXT: padding 2221
  RUN(variable_array);  // CHECK-NEXT: variable_array 0
                        // PATTERN-NEXT: variable_array 5440
  RUN(from_alloca);     // CHECK-NEXT: from_alloca 9
                        // PATTERN-NEXT: from_alloca 1369
  RUN(itself);          // CHECK-NEXT: itself 1
                        // PATTERN-NEXT: itself -1431655765
  RUN(unless_marked);   // CHECK-NEXT: unless_marked 8
                        // PATTERN-NEXT: unless_marked 8
  RUN(by_goto);         // CHECK-NEXT: by_goto 0
                        // PATTERN-NEXT: by_goto 4760
  RUN(by_switch);       // CHECK-NEXT: by_switch 0
                        // PATTERN-NEXT: by_switch 4080
  RUN(again);           // CHECK-NEXT: again 0
                        // PATTERN-NEXT: again 5440
  RUN(constructor);     // CHECK-NEXT: constructor 1
}
