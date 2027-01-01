// Code without the instruction selector.
// RUN: lamvil -fno-clang -O0 -c %s -o %t.o && llvm-objdump -d --no-show-raw-insn --no-addresses %t.o | FileCheck %s

// A compare reads a loaded operand from memory, and ecx is taken before r8d to r11d, which need a prefix.
// CHECK-LABEL: <compare>:
// CHECK:      movl (%rax), %ecx
// CHECK-NEXT: movq -0x10(%rbp), %rax
// CHECK-NEXT: cmpl (%rax), %ecx
int compare(int *p, int *q) { return *p < *q; }
