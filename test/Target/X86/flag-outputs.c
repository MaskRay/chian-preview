// Conditions as outputs of inline assembly: the readers test the flags, which are kept in a byte if something between
// changes them or if there are two conditions.
// RUN: lamvil -fno-clang -verify -O0 %s -o %t.O0 && %t.O0
// RUN: lamvil -fno-clang -verify -O2 %s -o %t.O2 && %t.O2
// RUN: lamvil -fno-clang -O2 -S %s -o - | FileCheck %s
#define NOINLINE __attribute__((noinline))
int count = 2, hits;
NOINLINE void hit(void) { ++hits; }

// CHECK-LABEL: branch:
// CHECK:       dec dword ptr [rip + "count"]
// CHECK-NEXT:  j{{n?}}e
NOINLINE void branch(void) {
  _Bool c;
  asm volatile("decl %0" : "+m"(*(int *)(unsigned long)&count), "=@cce"(c));
  if (c)
    hit();
}
// CHECK-LABEL: branch_and_value:
// CHECK:       cmp
// CHECK-NEXT:  setl
// CHECK-NEXT:  jge
NOINLINE int branch_and_value(int x) {
  int c;
  asm("cmpl $5, %1" : "=@ccl"(c) : "r"(x));
  if (c)
    hit();
  return c + 7;
}
// CHECK-LABEL: choose:
// CHECK:       cmova
NOINLINE int choose(long a, long b, int x, int y) {
  int c;
  asm("cmpq %2, %1" : "=@cca"(c) : "r"(a), "r"(b));
  return c ? x : y;
}
NOINLINE int two_conditions(int x, int y) {
  int z, b;
  asm("cmpl %3, %2" : "=@ccz"(z), "=@ccc"(b) : "r"(x), "r"(y));
  return z ? 1 : b ? 2 : 3;
}
NOINLINE int changed_flags(int x, int *p) {
  int c;
  asm("cmpl $5, %1" : "=@ccl"(c) : "r"(x));
  p[0] += 3, p[1] -= x, p[2] = p[0] * 7 + p[1];
  if (c)
    hit();
  return p[2];
}
NOINLINE int with_register(int x, int *p) {
  int c, r;
  asm("leal 1(%q2), %0; cmpl $5, %2" : "=r"(r), "=@ccle"(c) : "r"(x));
  *p = r;
  return c ? 10 : 20;
}

#define CHECK(x)                                                                                                       \
  if (!(x))                                                                                                            \
    return __LINE__;
int main(void) {
  int p[3] = {1, 2, 3}, r;
  branch();
  CHECK(!hits && count == 1);
  branch();
  CHECK(hits == 1 && count == 0);
  CHECK(branch_and_value(4) == 8 && hits == 2 && branch_and_value(5) == 7 && hits == 2);
  CHECK(choose(-1, 1, 3, 4) == 3 && choose(1, 1, 3, 4) == 4);
  CHECK(two_conditions(1, 1) == 1 && two_conditions(1, 2) == 2 && two_conditions(2, 1) == 3);
  CHECK(changed_flags(4, p) == 26 && hits == 3 && changed_flags(9, p) == 38 && hits == 3);
  CHECK(with_register(5, &r) == 10 && r == 6 && with_register(6, &r) == 20 && r == 7);
}
