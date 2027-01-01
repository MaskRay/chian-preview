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

// The jumps behind code that the three calls share, and behind code that two of them share.
int scan(char *, int);
void release(void *);
char *temporary(void);
static inline int first(void) {
  char *t = temporary();
  int r = scan(t, 0);
  release(t);
  return r;
}
static inline int second(void) {
  char *t = temporary();
  int r = scan(t, 1);
  release(t);
  return r;
}
static inline int third(void) {
  char *t = temporary();
  int r = scan(t, 2);
  release(t);
  return r;
}
int shared(int k, int d) {
  int r = 0;
  switch (k) {
  case 0:
    if (d & 1)
      r = first();
    break;
  case 1:
    if (d & 2)
      r = second();
    break;
  case 2:
    if (d & 4)
      r = third();
    break;
  }
  sym(r);
  return r;
}
// CHECK-LABEL: <shared>:
// CHECK:       movq (%rsp), %rdi
// CHECK-NEXT:  movl %eax, (%rsp)
// CHECK-NEXT:  callq
// CHECK-NEXT:  movl (%rsp), %eax
// CHECK-NEXT:  jmp
// CHECK:       debug-hoisted.c:51
// CHECK-NEXT:  movl $0x1, %esi
// CHECK-NEXT:  movq %rax, %rdi
// CHECK-NEXT:  jmp

// The copy on the edge of the first branch.
static inline int last(const int *p, int n) {
  while (n > 0 && p[n])
    n = p[n];
  return n;
}
int edge(const int *p, int n, int m) {
  int r = m;
  if (n)
    r = last(p, n);
  g(r);
  return r + m;
}
// CHECK-LABEL: <edge>:
// CHECK:       retq
// CHECK-NEXT:  debug-hoisted.c:99
// CHECK-NEXT:  movl %edx, %edi
