// Without PIC, an address mode can add a symbol to an index, which RIP-relative addressing cannot.
// RUN: lamvil -fno-clang -verify -O2 -fno-pie -c %s -o %t.o
// RUN: llvm-objdump -dr --no-show-raw-insn --no-leading-addr %t.o | FileCheck %s
// RUN: lamvil -fno-clang -verify -O2 -fpie -c %s -o %t.pie.o && llvm-readobj -r %t.pie.o | FileCheck %s --check-prefix=PIE
// PIE-NOT: R_X86_64_32
extern int a[100];
extern char bytes[100];
extern _Thread_local int t[100];

// CHECK-LABEL: <scaled>:
// CHECK-NEXT:    movl (,%rdi,4), %eax
// CHECK-NEXT:    R_X86_64_32S a+0xc
int scaled(long i) { return a[i + 3]; }

// CHECK-LABEL: <unscaled>:
// CHECK-NEXT:    movsbl (%rdi), %eax
// CHECK-NEXT:    R_X86_64_32S bytes-0x1
int unscaled(long i) { return bytes[i - 1]; }

// CHECK-LABEL: <address>:
// CHECK-NEXT:    leaq (,%rdi,4), %rax
// CHECK-NEXT:    R_X86_64_32S a
int *address(long i) { return &a[i]; }

// The offset of a thread-local variable is not its address.
// CHECK-LABEL: <thread_local_variable>:
// CHECK-NOT:     R_X86_64_32S
int thread_local_variable(long i) { return t[i]; }
