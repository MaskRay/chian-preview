// With -mretpoline, indirect calls go through a thunk with the address in r11, which each module that needs it defines.
// RUN: clang++ %s -o %t.clang && %t.clang > %t.expected
// RUN: lamvil++ -fno-clang -verify -mretpoline %s -o %t.O0 && %t.O0 | diff %t.expected -
// RUN: lamvil++ -fno-clang -verify -O2 -mretpoline -c %s -o %t.o && clang++ %t.o -o %t.O2 && %t.O2 | diff %t.expected -
// RUN: llvm-objdump -d --no-show-raw-insn -M intel %t.o | FileCheck %s --implicit-check-not='{{(call|jmp) +(r[0-9a-z]+|qword)}}'
// RUN: llvm-readelf -sg %t.o | FileCheck %s --check-prefix=SYMBOL
// RUN: lamvil++ -fno-clang -O2 -mretpoline -S %s -o %t.s && clang++ %t.s -o %t.S && %t.S | diff %t.expected -
// RUN: lamvil++ -fno-clang -O2 -mretpoline -DDIRECT -c %s -o %t.direct.o && llvm-nm %t.direct.o | FileCheck %s --check-prefix=DIRECT
// RUN: not lamvil++ -fno-clang -O2 -mretpoline -DGOTO -c %s -o /dev/null 2>&1 | FileCheck %s --check-prefix=GOTO
#ifdef DIRECT
// DIRECT-NOT: __llvm_retpoline_r11
void other();
int call() { return other(), 1; }
#elif defined(GOTO)
// GOTO: computed goto with -mretpoline is not supported yet
int f(int i) {
  static void *const labels[] = {&&a, &&b};
  goto *labels[i];
a:
  return 1;
b:
  return 2;
}
#else
#include <stdio.h>
struct Base {
  virtual int value(int x) { return x; }
  virtual ~Base() {}
};
struct Twice : Base {
  int value(int x) override { return 2 * x; }
};
struct Throws : Base {
  int value(int x) override { throw x; }
};
// SYMBOL: FUNC WEAK HIDDEN {{.*}} __llvm_retpoline_r11
// SYMBOL: COMDAT group section {{.*}} [__llvm_retpoline_r11]
// CHECK-LABEL: <_Z12virtual_callP4Basei>:
// CHECK:       mov r11,
// CHECK-NEXT:  call
__attribute__((noinline)) int virtual_call(Base *b, int x) { return b->value(x) + 1; }
// All registers for arguments are in use.
__attribute__((noinline)) int tail_call(int (*f)(int, int, int, int, int, int), int x) { return f(x, 1, 2, 3, 4, 5); }
static int sum(int a, int b, int c, int d, int e, int f) { return a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * f; }
// No jump table.
__attribute__((noinline)) int choose(int x) {
  switch (x) {
  case 0: return puts("a");
  case 1: return puts("bc");
  case 2: return puts("def");
  case 3: return puts("ghij");
  case 4: return puts("klmno");
  case 5: return puts("p");
  }
  return 0;
}
int main() {
  Base base;
  Twice twice;
  Throws throws;
  printf("%d %d %d\n", virtual_call(&base, 3), virtual_call(&twice, 3), tail_call(sum, 7));
  try {
    virtual_call(&throws, 5);
  } catch (int x) {
    printf("caught %d\n", x);
  }
  for (int i = 0; i != 7; ++i)
    choose(i);
}
// CHECK-LABEL: <__llvm_retpoline_r11>:
// CHECK-NEXT:  call {{.*}}+0x10>
// CHECK-NEXT:  [[#%x,LOOP:]]: pause
// CHECK-NEXT:  lfence
// CHECK-NEXT:  jmp 0x[[#LOOP]]
// CHECK:       10: mov qword ptr [rsp], r11
// CHECK-NEXT:  ret
#endif
