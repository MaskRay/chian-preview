// The first memory operand of inline assembly has the address of the access itself, without a register that the assembly
// writes.
// RUN: lamvil -fno-clang -O2 -c %s -o %t.o && llvm-objdump -d --no-show-raw-insn --no-addresses %t.o | FileCheck %s
// RUN: lamvil -fno-clang -DMAIN -O0 %s -o %t.O0 && %t.O0
// RUN: lamvil -fno-clang -DMAIN -O2 %s -o %t.O2 && %t.O2
#define NOINLINE __attribute__((noinline))
struct S { int a, b[10]; };
struct S s = {1, {2, 3, 4, 5, 6, 7, 8, 9, 10, 11}};

// CHECK-LABEL: <indexed>:
// CHECK:       addl $0x5, 0x8(%rdi,%rsi,4)
NOINLINE void indexed(struct S *s, long i) { asm("addl $5, %0" : "+m"(s->b[i + 1])); }

// CHECK-LABEL: <local>:
// CHECK:       movl $0x5, (%rsp)
NOINLINE int local(void) { int x; asm("movl $5, %0" : "=m"(x)); return x; }

// The address is in rax at first, and the assembly writes all registers but those that a function saves.
// CHECK-LABEL: <overwritten>:
// CHECK:       callq *%rdi
// CHECK:       movl $0x1, %eax
// CHECK-NEXT:  movl ({{%rbx|%r12|%r13|%r14|%r15}}), %eax
NOINLINE int overwritten(struct S *(*g)(void)) {
  struct S *s = g();
  int r;
  asm("movl $1, %%eax; movl %1, %0" : "=a"(r) : "m"(s->b[2]) : "rcx", "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11");
  return r;
}

// Nothing is left for an address besides the other operands.
// CHECK-LABEL: <crowded>:
NOINLINE int crowded(struct S *s, long i) {
  int r;
  asm("xorl %0, %0; movl $1, %%r8d; addl %1, %0; addl %2, %0" : "=&r"(r) : "m"(s->b[i]), "r"(7)
      : "rbx", "rsi", "rdi", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15");
  return r;
}

// Two addresses, a displacement in the text, and a value that lives on.
// CHECK-LABEL: <two>:
// CHECK:       movl 0x8(%rdi), %eax
NOINLINE long two(struct S *s, long i) {
  int r;
  asm("movl 4+%1, %0; addl 4%2, %0" : "=&r"(r) : "m"(s->b[0]), "m"(*s));
  return r + i + s->a;
}

static struct S *get(void) { return &s; }
// The prefix 0x67 makes the registers of an address have 32 bits.
// CHECK-LABEL: <low_registers>:
// CHECK:       leal 0x4(%ecx,%ecx,2), %eax
// CHECK:       movups (%r9d), %xmm1
NOINLINE int low_registers(int x) {
  int r;
  asm("leal 4(%1,%1,2), %0; jmp 1f; movups (%%r9d), %%xmm1; 1:" : "=a"(r) : "c"(x));
  return r;
}

#ifdef MAIN
int main(void) {
  indexed(&s, 2);
  return s.b[3] != 10 || local() != 5 || overwritten(get) != 4 || crowded(&s, 4) != 13 || two(&s, 100) != 3 + 2 + 101;
}
#endif
