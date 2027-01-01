// LLVM accepts the text of -emit-llvm, and the program does the same.
// RUN: lamvil -w -fno-clang -O0 -emit-llvm %s -o %t.O0.ll && clang -w -O2 %t.O0.ll -o %t.O0 && %t.O0 | FileCheck %s
// RUN: lamvil -w -fno-clang -O2 -emit-llvm %s -o %t.O2.ll && clang -w -O2 %t.O2.ll -o %t.O2 && %t.O2 | FileCheck %s
#include <setjmp.h>
#include <stdio.h>
// No function reads it.
static int unread;
// Two variables with the symbol statics.n.
__attribute__((noinline)) int statics(int c) {
  unread = c;
  if (c) {
    static int n;
    return ++n;
  }
  static int n = 5;
  return n += 2;
}
__attribute__((noinline)) int computed_goto(const char *p) {
  static void *const labels[] = {&&add, &&twice, &&end};
  int n = 1;
  goto *labels[*p - 'a'];
add:
  n += 3;
  goto *labels[*++p - 'a'];
twice:
  n *= 2;
  goto *labels[*++p - 'a'];
end:
  return n;
}
__attribute__((noinline)) int constant_address(char *p) { return p == (char *)4096; }
jmp_buf buffer;
__attribute__((noinline)) void jump(void) { longjmp(buffer, 1); }
__attribute__((noinline)) int returns_twice(int n) {
  volatile int count = n;
  if (setjmp(buffer) < 1) {
    count += 2;
    jump();
  }
  return count;
}
int main(void) {
  // CHECK: 1 7 2 9
  int a = statics(1), b = statics(0), c = statics(1);
  printf("%d %d %d %d\n", a, b, c, statics(0));
  // CHECK-NEXT: 11 1 0 9
  printf("%d %d %d %d\n", computed_goto("abac"), constant_address((char *)4096), constant_address(0), returns_twice(7));
}
