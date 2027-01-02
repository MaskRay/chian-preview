// Inline assembly without a call needs no frame, but it can push: the function must not keep objects below rsp.
// RUN: lamvil -fno-clang -O2 -c %s -o %t.o && llvm-objdump -d --no-show-raw-insn --no-addresses %t.o | FileCheck %s
int g(void);
// CHECK-LABEL: <increment>:
// CHECK-NEXT:  lock
// CHECK-NEXT:  incl (%rdi)
// CHECK-NEXT:  testl %esi, %esi
// CHECK-NEXT:  jne
// CHECK-NEXT:  xorl %eax, %eax
// CHECK-NEXT:  retq
// CHECK-NEXT:  pushq %rax
// CHECK-NEXT:  callq
int increment(int *p, int c) {
  asm("lock incl %0" : "+m"(*p));
  return c ? g() + 1 : 0;
}
// CHECK-LABEL: <object>:
// CHECK-NEXT:  subq $0x18, %rsp
int object(int i) {
  volatile int a[4] = {1, 2, 3, 4};
  asm("pushfq; popq %%rax" ::: "rax");
  return a[i];
}
// CHECK-LABEL: <call>:
// CHECK-NEXT:  pushq %rax
// CHECK-NEXT:  callq
void call(void) { asm("call g" ::: "rax", "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11", "memory"); }
// CHECK-LABEL: <marked>:
// CHECK-NEXT:  pushq %rax
register unsigned long stack asm("rsp");
void marked(void) { asm("ud2" : "+r"(stack)); }
// CHECK-LABEL: <saved>:
// CHECK-NEXT:  pushq %rbx
void saved(void) { asm("xorl %%ebx, %%ebx" ::: "rbx"); }
