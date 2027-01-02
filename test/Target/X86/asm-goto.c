// The blocks that the labels of asm goto lead to, against clang.
// RUN: clang -O2 %s -o %t.ref && %t.ref > %t.expected
// RUN: lamvil -fno-clang -O0 %s -o %t && %t | diff %t.expected -
// RUN: lamvil -fno-clang -O2 %s -o %t && %t | diff %t.expected -
// RUN: lamvil -fno-clang -O2 -fno-asynchronous-unwind-tables -DNO_SECTIONS -S %s -o - | FileCheck %s
// RUN: llvm-objdump -d --no-addresses %t | FileCheck %s --check-prefix=OBJ
int printf(const char *, ...);
#define NOINLINE __attribute__((noinline))
// Makes the jumps around it long.
#define PAD asm(".skip 200, 0x90")

static inline __attribute__((always_inline)) _Bool is_seven(int x) {
  asm goto("cmpl $7, %0; je %l[yes]" : : "r"(x) : "cc" : yes);
  return 0;
yes:
  return 1;
}
// The number of the label is not computed, and the usual way has no jump.
// CHECK-LABEL: branch:
// CHECK:       cmp {{.*}}, 7
// CHECK-NEXT:  je.d32 [[YES:.*]]
// CHECK-NEXT:  xor eax, eax
// CHECK-NOT:   cmp
// CHECK:       [[YES]]:
// CHECK-NEXT:  push rax
// CHECK-NEXT:  call "twice"
NOINLINE int twice(int x) { return 2 * x; }
int branch(int x) {
  if (is_seven(x))
    return twice(x) + 1;
  return 0;
}

NOINLINE int two_labels(int x) {
  asm goto("cmpl $5, %0; je %l[five]; jg %l[more]" : : "r"(x) : "cc" : five, more);
  return twice(x);
five:
  PAD;
  return 55;
more:
  return twice(x + 1) + 1;
}
// The output also has its value at the label.
NOINLINE int output(int x) {
  int y;
  asm goto("leal 3(%q1), %0; cmpl $9, %0; ja %l[big]" : "=&r"(y) : "r"(x) : "cc" : big);
  return twice(y) + 1;
big:
  return twice(y + 100);
}
NOINLINE int in_memory(int x) {
  int a[2] = {1, 2};
  asm goto("addl %1, %0; cmpl $4, %0; jl %l[small]" : "+m"(a[1]) : "r"(x) : "cc" : small);
  return twice(a[1]);
small:
  return twice(-a[1]) + 1;
}
// The text jumps through a table in another section, as the kernel does for exceptions and static branches.
NOINLINE int by_table(int x) {
  int r = 0;
  for (int i = 0; i != 4; ++i) {
#ifndef NO_SECTIONS
    asm goto("cmpl $2, %0; jl 2f; leaq 1f(%%rip), %%rax; movslq (%%rax), %%rcx; addq %%rcx, %%rax; jmp *%%rax\n"
             ".pushsection .data, \"aw\"; 1: .long %l[yes] - .; .popsection; 2:"
             : : "r"(x + i) : "rax", "rcx", "cc" : yes);
#endif
    PAD;
    r += twice(i);
    continue;
  yes:
    r += 1000;
  }
  return r;
}
// A jump at the end of the text is as short as its distance allows.
// OBJ-LABEL: <jumps>:
// OBJ:       {{^}} eb {{.*}} jmp
// OBJ:       {{^}} e9 {{.*}} jmp
// OBJ-LABEL: <patched>:
NOINLINE int jumps(int x) {
  asm goto("testl %0, %0; jns 1f; movl $1, %%eax; 1: jmp %l[near]" : : "r"(x) : "eax", "cc" : near);
  asm("nop");
near:
  asm goto("jmp %l[far]" : : : : far);
  PAD;
far:
  return x + 1;
}
// A static branch of Linux can become a nop at run time, so that the code behind the second jump is reached, too.
// OBJ:       {{^}} eb {{.*}} jmp
// OBJ:       {{^}} eb {{.*}} jmp
// OBJ-NEXT:  jmp
// OBJ-LABEL: <same_target>:
NOINLINE int patched(int x, int *p) {
  asm goto("jmp %l[first]" : : : : first);
  goto out;
first:
  asm goto("jmp %l[second]" : : : : second);
  goto out;
second:
  x = 5;
out:
  p[0] = 0;
  return x;
}
NOINLINE int same_target(int x) {
  asm goto("cmpl $3, %0; je %l[next]" : : "r"(x) : "cc" : next);
next:
  return x;
}

int main(void) {
  for (int i = -4; i != 12; ++i)
    printf("%d: %d %d %d %d %d %d %d\n", i, jumps(i), branch(i), two_labels(i), output(i), in_memory(i), by_table(i), same_target(i));
}
