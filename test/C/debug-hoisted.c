// Code that is moved to where the inlined call may not be made, or that replaces code there, has no location in the
// call: a breakpoint in the callee would stop without a call.
// RUN: lamvil -fno-clang -g -O2 -c %s -o %t.o && llvm-objdump -dl --no-show-raw-insn %t.o | FileCheck %s
int g(int), sym(int);
static inline int encode(unsigned symbol) {
  if (symbol >= 1)
    return g(1);
  return g(2);
}
int compared(unsigned symbol) {
  sym(1);
  if (symbol < 13)
    return g(3);
  return encode(symbol - 13);
}
// CHECK-LABEL: <compared>:
// CHECK:       debug-hoisted.c:12
// CHECK-NEXT:  cmpl $0xd, (%rsp)
// CHECK-NEXT:  jb
// CHECK:       debug-hoisted.c:6
// CHECK-NEXT:  jne

static inline int twice(int x, int y) {
  return g(x * y + 7);
}
int multiplied(int c, int x, int y) {
  if (c)
    return twice(x, y);
  return g(x * y + 8);
}
// CHECK-LABEL: <multiplied>:
// CHECK-NOT:   debug-hoisted.c:24
// CHECK:       imull
// CHECK:       debug-hoisted.c:27
// CHECK-NEXT:  testl
// CHECK:       debug-hoisted.c:24
// CHECK-NEXT:  leal 0x7
