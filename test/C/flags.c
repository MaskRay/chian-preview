// Comparisons read memory, and use the flags that the op before has set.
// RUN: lamvil -fno-clang -O2 -verify -c %s -o %t.o && llvm-objdump -d --no-show-raw-insn --no-leading-addr %t.o | FileCheck %s
struct S { unsigned char a; short b; long c; } *s;
void f(void);

// CHECK-LABEL: <memory>:
// CHECK:         cmpb $0x0, (%rdi)
// CHECK:         cmpw $0x0, 0x2(%rdi)
// CHECK:         cmpl $0x0, 0x8(%rdi)
void memory(struct S *p) {
  if (!p->a)
    f();
  else if (p->b < 0)
    f();
  else if ((int)p->c)
    f();
}

// CHECK-LABEL: <value>:
// CHECK-NEXT:    xorl %eax, %eax
// CHECK-NEXT:    cmpb $0x3, (%rdi)
// CHECK-NEXT:    sete %al
// CHECK-NEXT:    retq
int value(char *p) { return *p == 3; }

// CHECK-LABEL: <narrowed>:
// CHECK-NEXT:    movslq 0x8(%rdi), %rax
// CHECK-NEXT:    retq
long narrowed(struct S *p) { return (int)p->c; }

// CHECK-LABEL: <high_bits>:
// CHECK-NEXT:    xorl %eax, %eax
// CHECK-NEXT:    shrq $0x38, %rdi
// CHECK-NEXT:    setne %al
// CHECK-NEXT:    retq
int high_bits(unsigned long x) { return (x & 0xffl << 56) != 0; }

// CHECK-LABEL: <shift>:
// CHECK:         shrq $0x7, %r{{.*}}
// CHECK-NEXT:    jne
void shift(unsigned long x) {
  do
    f();
  while (x >>= 7);
}

// The difference is not negative if it overflows.
// CHECK-LABEL: <signed_difference>:
// CHECK:         testl [[R:%e..]], [[R]]
// CHECK:         jl{{e?}}
int signed_difference(int a, int b) {
  int d = a - b;
  if (d > 0)
    f();
  return d;
}

// The sign of -x tells which one to take.
// CHECK-LABEL: <absolute>:
// CHECK-NEXT:    movl %edi, %eax
// CHECK-NEXT:    negl %eax
// CHECK-NEXT:    cmovsl %edi, %eax
// CHECK-NEXT:    retq
int absolute(int x) { return x < 0 ? -x : x; }
// CHECK-LABEL: <absolute_if_not_negative>:
// CHECK:         negq
// CHECK-NEXT:    cmovsq
long absolute_if_not_negative(long x) { return x >= 0 ? x : 0 - x; }
// CHECK-LABEL: <not_absolute>:
// CHECK-NOT:     cmovs
// CHECK:         retq
int not_absolute(int x) { return x > 0 ? -x : x; }

// The sum comes first, into another register, so the difference needs no copy.
// CHECK-LABEL: <butterfly>:
// CHECK:         leal (%r{{..}},%r{{..}}), %e
// CHECK-NOT:     movl %e{{..}}, %e
// CHECK:         subl
// CHECK:         retq
void butterfly(int *p) {
  int a = p[0], b = p[1];
  p[0] = a + b;
  p[1] = a - b;
}

int next(int);
// Flags live into the block of the second branch, but not out of the block before the loop, where xorl writes them.
// CHECK-LABEL: <zeros>:
// CHECK:         cmpq %rsi, %rdi
// CHECK-NEXT:    jl
// CHECK-NEXT:    movl $0x2, %eax
// CHECK-NEXT:    je
// CHECK:         xorl %[[A:e..]], %[[A]]
// CHECK-NEXT:    xorl %[[B:e..]], %[[B]]
int zeros(long a, long b, int n) {
  if (a < b)
    return 1;
  if (a == b)
    return 2;
  int i = 0, sum = 0;
  do
    sum += next(i++);
  while (i != n);
  return sum;
}
