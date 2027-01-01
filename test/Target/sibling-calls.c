// RUN: lamvil -fno-clang --target=x86_64-linux-gnu -std=gnu23 -O2 -c %s -o %t.o && llvm-objdump -d --no-show-raw-insn %t.o | FileCheck %s --check-prefixes=CHECK,JUMPS
// RUN: lamvil -fno-clang --target=x86_64-linux-gnu -std=gnu23 -O2 -fno-optimize-sibling-calls -c %s -o %t.o && llvm-objdump -d --no-show-raw-insn %t.o | FileCheck %s --check-prefixes=CHECK,CALLS
int other(int);
// CHECK-LABEL: <call>:
// JUMPS-NOT:   call
// JUMPS:       jmp
// CALLS:       callq
// CALLS:       retq
int call(int x) { return other(x + 1); }
// CHECK-LABEL: <recursion>:
// JUMPS-NOT:   call
// CALLS:       callq
// CHECK:       retq
int recursion(int n, int a) { return n ? recursion(n - 1, a * n) : a; }
// The attribute wins over the option.
// CHECK-LABEL: <must>:
// CHECK-NOT:   call
// CHECK:       jmp
int must(int x) { [[clang::musttail]] return other(x); }
// CHECK-LABEL: <without>:
// CHECK:       callq
// CHECK:       retq
__attribute__((disable_tail_calls)) int without(int x) { return other(x + 1); }
// CHECK-LABEL: <deep>:
// CHECK:       callq {{.*}}<deep
// CHECK:       retq
__attribute__((disable_tail_calls)) int deep(int n, int a) { return n ? deep(n - 1, a * n) : a; }
// CHECK-LABEL: <call_of_traced>:
// CHECK:       callq
// CHECK:       retq
__attribute__((not_tail_called)) int traced(int);
int call_of_traced(int x) { return traced(x + 1); }
