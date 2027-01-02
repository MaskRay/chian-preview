// Frames, layout of the code and encodings of the generator without LLVM.
// RUN: lamvil -O2 -c %s -o %t.o
// RUN: llvm-objdump -dr --no-show-raw-insn --no-addresses %t.o | FileCheck %s
// RUN: llvm-dwarfdump --eh-frame %t.o | FileCheck %s --check-prefix=CFI
// With -g, .debug_frame has the same frames if nothing else needs them.
// RUN: lamvil -fno-clang -O2 -g -fno-asynchronous-unwind-tables -c %s -o %t.debug.o
// RUN: lamvil -fno-clang -O2 -g -fno-asynchronous-unwind-tables -S %s -o %t.s && clang -c %t.s -o %t.s.o
// RUN: llvm-dwarfdump --debug-frame %t.debug.o | FileCheck %s --check-prefixes=DEBUG,CFI
// RUN: llvm-dwarfdump --debug-frame %t.s.o | FileCheck %s --check-prefixes=DEBUG,CFI
// RUN: llvm-dwarfdump --verify %t.debug.o
// DEBUG: {{^}}00000000 00000014 ffffffff CIE
// DEBUG: Version: 4
// DEBUG: FDE cie=00000000
// RUN: lamvil -fno-clang -verify -O2 -fno-omit-frame-pointer -mno-omit-leaf-frame-pointer -c %s -o %t.fp.o
// RUN: llvm-objdump -d --no-show-raw-insn --no-addresses %t.fp.o | FileCheck %s --check-prefixes=FP,ALL
// RUN: lamvil -fno-clang -verify -O2 -fno-omit-frame-pointer -momit-leaf-frame-pointer -c %s -o %t.fp.o
// RUN: llvm-objdump -d --no-show-raw-insn --no-addresses %t.fp.o | FileCheck %s --check-prefixes=FP,NONLEAF

void g(int), h(int *);
double d(double);

// Only the branch with the call has a frame.
// With a frame pointer, it is there from the start.
// FP-LABEL:  <wrapped>:
// FP-NEXT:   pushq %rbp
// FP-NEXT:   movq %rsp, %rbp
// CHECK-LABEL: <wrapped>:
// CHECK-NOT: push
// CHECK:     j
// CHECK:     pushq
// CHECK:     callq
// CHECK:     popq
// CHECK:     retq
int wrapped(int x) {
  if (!x)
    return 1;
  g(x);
  g(x);
  return x;
}

// CFI:      FDE
// CFI:      DW_CFA_def_cfa_offset: +16
// CFI:      DW_CFA_def_cfa_offset: +8

// Blocks that end alike share the code: the first two enter that of the last one,
// which falls through, each where theirs begins to be the same.
// CHECK-LABEL: <enter>:
// CHECK:     movl $0x9, %edi
// CHECK:     callq
// CHECK:     movl $0x1, (%rip)
// CHECK-NOT: movl $0x1, (%rip)
// CHECK:     retq
// CHECK-NOT: movl $0x1, (%rip)
// CHECK-LABEL: <share>:
int a, b, c;
void two(int, int);
int enter(int x, int y) {
  switch (x) {
  case 1: g(y); a = 1; b = y; break;
  case 2: two(1, y); a = 1; b = y; break;
  default: g(9); a = 1; b = y;
  }
  g(8);
  return b;
}

// Without one that falls through, three instructions are worth a jump, two are not.
// CHECK:     movl $0x3, (%rip)
// CHECK-NOT: movl $0x3, (%rip)
// CHECK:     movl $0x4, (%rip)
// CHECK:     movl $0x4, (%rip)
// CHECK-LABEL: <leaf>:
int share(int x, int y) {
  switch (x) {
  case 1: g(1); a = 3; b = 5; c = 6; break;
  case 2: two(2, x); a = 3; b = 5; c = 6; break;
  case 3: two(3, x); a = 4; b = 7; break;
  case 4: g(4); a = 4; b = 7; break;
  case 5: g(5); c = 9; break;
  default: g(6);
  }
  g(8);
  return b;
}

// ALL-LABEL:    <leaf>:
// ALL-NEXT:     pushq %rbp
// NONLEAF-LABEL: <leaf>:
// NONLEAF-NOT:  pushq
// NONLEAF:      retq
// Memory below the stack pointer.

// CHECK-NOT: , %rsp
// CHECK:     movl %edi, -{{.*}}(%rsp)
// CHECK:     retq
int leaf(int x) {
  volatile int a[4];
  a[0] = x;
  return a[0];
}

// The registers of the callers get on the stack, although the text is empty.
// CHECK-LABEL: <scan_stack>:
// CHECK-NEXT:  pushq %r15
// CHECK-NEXT:  pushq %r12
// CHECK-NEXT:  pushq %rbx
void scan_stack(void) {
  int top;
  __asm__ volatile("" ::: "%rbx", "r12", "r15", "memory", "cc");
  h(&top);
}

// The arguments of a call below an alloca, and the frame pointer.
// CHECK-LABEL: <dynamic>:
// CHECK:      pushq %rbp
// CHECK-NEXT: movq %rsp, %rbp
// CHECK:      callq
// CHECK:      leaq {{.*}}(%rbp), %rsp
// CHECK:      popq %rbp
// CHECK-NEXT: retq
void dynamic(int n) {
  int a[n];
  h(a);
}

// The scale is part of an address.
// CHECK-LABEL: <scales>:
// CHECK-DAG: leaq (%{{.*}},%{{.*}},4)
// CHECK-DAG: leaq (%{{.*}},%{{.*}},2)
void scales(double *restrict to, double *restrict from, long i) { to[i * 6] = from[i * 10]; }

// A jump table and its entries.
// CHECK-LABEL: <table>:
// CHECK: leaq (%rip)
// CHECK-NEXT: R_X86_64_PC32 .rodata
// CHECK: jmpq *
int table(int x) {
  switch (x) {
  case 0: g(3); break;
  case 1: g(9); break;
  case 2: g(4); break;
  case 3: h(0); break;
  case 4: g(7); g(8); break;
  }
  return x;
}

// The exit test is at the bottom, and the loop is aligned.
// CHECK-LABEL: <loop>:
// CHECK:      nop
// CHECK-NOT:  jmp
// CHECK:      addq $0x8, %rdi
// CHECK:      jne
// CHECK-NOT:  jmp
// CHECK:      retq
long loop(long *p) {
  long s = 0;
  while (*p) {
    s ^= *p * 3;
    ++p;
  }
  return s;
}

// Three ways out of the frame to a block without one share an epilogue.
// CHECK-LABEL: <shared>:
// CHECK:      addq $0x8, %rsp
// CHECK-NEXT: mulsd
// CHECK-NEXT: retq
// CHECK-NOT:  addq $0x8, %rsp
double shared(int x, double y) {
  if (x != 9) {
    switch (x) {
    case 0: g(1); break;
    case 100: g(2); break;
    case 1000: h(0); break;
    default: g(5); g(6); break;
    }
    y = 1;
  }
  return y * y;
}

// A copy and what follows are one instruction, unless the flags are read.
// CHECK-LABEL: <copies>:
// CHECK-DAG:  leal (%rdi,%rsi), %eax
// CHECK-DAG:  leal -0x7(%rsi), %{{.*}}
// CHECK-DAG:  leal (,%rdi,8), %{{.*}}
// CHECK:      retq
struct S { int a, b, c, d, e; };
void copies(int x, int y, struct S *s) {
  s->a = x + y;
  s->b = y - 7;
  s->c = x * 8;
  s->d = x;
  s->e = y;
}
// CHECK-LABEL: <flags>:
// CHECK:      movl %edi, %[[SUM:.*]]
// CHECK-NEXT: addl %esi, %[[SUM]]
// CHECK-NEXT: jno
int flags(int x, int y) {
  int sum;
  if (__builtin_add_overflow(x, y, &sum))
    g(x);
  return y * sum;
}

// The call that sets errno is out of the way.
// CHECK-LABEL: <root>:
// CHECK:      sqrtsd
// CHECK:      jp
// CHECK:      retq
// CHECK:      sqrt-0x4
double sqrt(double);
double root(double x) { return sqrt(x) + 1; }

// The copy for the next iteration is in front of the branch, which goes to the top of the loop.
// CHECK-LABEL: <before>:
// CHECK:      cmpw $0x1,
// CHECK-NOT:  jmp
// CHECK:      testq
// CHECK-NEXT: jne
// CHECK-NEXT: retq
struct cell { struct cell *next; short type; };
struct cell *before(struct cell *v, struct cell *l) {
  for (; l && l->type == 1; l = l->next)
    if (l->next == v)
      return l;
  return 0;
}

// The outer loop falls into the inner one, whose exits that go on are not between them.
// CHECK-LABEL: <ring>:
// CHECK:      movq (%rdi,%rax,8), %rcx
// CHECK-NOT:  jmp
// CHECK:      cmpl $0x6,
int reset(int *p, int i);
int ring(int **rows, int n, int m) {
  for (int i = 0; i < n; i++) {
    int *row = rows[i], j;
    if (!row)
      return i;
    for (j = 0; j < m; j++) {
      if (row[j] < 6) {
        row[j]++;
        break;
      }
      if (row[j] < n + i) {
        row[j] += 3;
        break;
      }
      row[j] = 0;
    }
    if (j == 0)
      return i;
    if (j < m)
      return reset(row, i);
    row[0] = 1;
  }
  return -1;
}

// The argument on the stack is aligned, also if the function has no object.
// CHECK-LABEL: <aligned_argument>:
// CHECK:     movq %rsp, %rbp
// CHECK:     andq $-0x40, %rsp
// CHECK:     callq
struct Aligned { _Alignas(64) long a[8]; } aligned;
void variadic(int, ...);
int aligned_argument(void) {
  variadic(1, aligned);
  return 0;
}

// A value that the call reads last needs no slot to make room for an argument.
// CHECK-LABEL: <swap_arguments>:
// CHECK-NOT: (%rsp)
// CHECK:     callq
// CHECK-LABEL: <call_argument>:
// CHECK-NOT: (%rsp)
// CHECK:     callq
// CHECK-LABEL: <rotate_arguments>:
// CHECK-NOT: (%rsp)
// CHECK:     callq
// CHECK:     retq
int second(int, int), third(int, int, int);
int swap_arguments(int x, int y) { return second(y, x) + 1; }
int call_argument(int (*f)(int), int x) { return f(x) + 1; }
int rotate_arguments(int x, int y, int z) { return third(y, z, x) + 1; }

// A save of rbx is shorter than a store and a reload.
// CHECK-LABEL: <pointer_across_call>:
// CHECK:     pushq %rbx
// CHECK-NEXT: movq %rdi, %rbx
// CHECK:     callq
// CHECK:     movq $0x0, (%rbx)
// CHECK-NEXT: popq %rbx
void use(void **, int);
void pointer_across_call(void **p, int x) {
  use(p, x);
  *p = 0;
}

// Saves are cheaper than slots also where not each run needs the values, unless the function calls itself or has a loop
// that runs more often than the function.
// CHECK-LABEL: <once>:
// CHECK-NOT:   (%rsp)
// CHECK-LABEL: <recursive>:
// CHECK:       movl %edi, {{.*}}(%rsp)
int other(int, int);
int once(int x, int y) {
  g(1);
  return y > 0 ? other(x, 1) * other(x, 2) : 0;
}
int recursive(int x, int y) {
  g(1);
  return y == 7 ? other(recursive(x, 2), x) : 0;
}
// CHECK-LABEL: <rare_loop>:
// CHECK:       cmpl $0x7, %eb
int rare_loop(int x, int y) {
  g(1);
  if (__builtin_expect(y == 7, 0))
    for (int i = 0; i < x; ++i)
      g(i);
  return y > 0 ? other(x, 1) * other(x, 2) : 0;
}

// Returning a negative constant or ERR_PTR() of one is unlikely, so that its code is behind the rest. A constant alone is
// set in front of the branch, which saves a jump.
// CHECK-LABEL: <checked>:
// CHECK-NEXT:  movl $0xffffffea, %eax
// CHECK-NEXT:  testb $0x4, %dil
// CHECK:       movl $0xfffffffb, %eax
// CHECK-NEXT:  testb $0x8, %bl
// CHECK:       retq
// CHECK-LABEL: <checked_pointer>:
// CHECK:       testb $0x4, %dil
// CHECK-NEXT:  jne
// CHECK:       retq
// CHECK:       movl $0x3, %edi
// CHECK:       movq $-0x16, %rax
int checked(int x) {
  if (x & 4)
    return -22;
  g(1);
  if (x & 8)
    return -5;
  g(2);
  return 0;
}
void *checked_pointer(int x) {
  if (x & 4) {
    g(3);
    return (void *)-22l;
  }
  g(1);
  return 0;
}

// A block that only returns has no code if the jumps to it are returns themselves.
// CHECK-LABEL: <return_only>:
// CHECK:       retq
// CHECK:       jmp
// CHECK-NEXT:  R_X86_64_PLT32 g-0x4
// CHECK-NEXT:  pushq
void return_only(int x, int *p) {
  switch (x) {
  case 2:
  case 128:
    break;
  default:
    asm goto("jmp %l[slow]" : : : : slow);
    return;
  slow:
    g(p[1]);
    return;
  }
  g(1);
  if (p[1] & 1 || x == 2)
    return;
  g(p[0]);
  g(3);
}

// A value that the loop or the return reads behind a call is in a saved register from the start, not in a slot.
// CHECK-LABEL: <before_loop>:
// CHECK-NEXT:  pushq %rbx
// CHECK-NEXT:  movl %edi, %ebx
// CHECK-NOT:   (%rsp)
// CHECK-LABEL: <returned>:
// CHECK-NEXT:  pushq %rbx
// CHECK-NOT:   (%rsp)
// CHECK:       movq %rbx, %rax
// CHECK-NEXT:  popq %rbx
int next(int);
void before_loop(int x) {
  other(1, 2);
  while (next(x))
    ;
  g(x);
}
int returned(int x, int y) {
  if (x)
    g(x);
  return y;
}

// The rare block comes before those that save registers, but its values can be there as well.
// CHECK-LABEL: <late>:
// CHECK-NOT:   (%rsp)
// CHECK:       jmp {{.*}} <late
int late(int x, int y) {
  if (__builtin_expect(x & 1, 0))
    g(y);
  x = next(x);
  g(1);
  return other(x, y);
}
