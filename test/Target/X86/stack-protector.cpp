// -fstack-protector-strong: a guard value above what may overflow, and a check wherever the frame ends.
// RUN: lamvil++ -fno-clang -verify -O2 -fstack-protector-strong --param=ssp-buffer-size=32 -c %s -o %t.o
// RUN: llvm-objdump -dr --no-show-raw-insn --no-addresses %t.o | FileCheck %s
// RUN: lamvil++ -fno-clang -verify -O2 -fstack-protector-all --param ssp-buffer-size=4 -c %s -o %t.all.o
// RUN: llvm-objdump -dr --no-show-raw-insn --no-addresses %t.all.o | FileCheck %s --check-prefix=ALL
// RUN: lamvil++ -fno-clang -O2 -fstack-protector-strong -fno-stack-protector -c %s -o %t.none.o
// RUN: llvm-nm %t.none.o | FileCheck %s --check-prefix=NONE --implicit-check-not=__stack
// RUN: lamvil++ -fno-clang -verify -O0 -fstack-protector-strong -DRUN %s -o %t.O0
// RUN: lamvil++ -fno-clang -verify -O2 -fstack-protector-strong -DRUN %s -o %t.O2
// RUN: %t.O0 8 | FileCheck %s --check-prefix=OUTPUT
// RUN: %t.O2 8 | FileCheck %s --check-prefix=OUTPUT
// RUN: not --crash %t.O0 40 2>&1 | FileCheck %s --check-prefix=SMASHED
// RUN: not --crash %t.O2 40 2>&1 | FileCheck %s --check-prefix=SMASHED
// The guard value of the Linux kernel, with one CPU and with more.
// RUN: lamvil++ -fno-clang -fno-pic -O0 -fstack-protector-strong -mstack-protector-guard-reg=gs -mstack-protector-guard-symbol=guard -S %s -o - | FileCheck %s --check-prefix=GUARD
// RUN: lamvil++ -fno-clang -fno-pic -O2 -fstack-protector-strong -mstack-protector-guard-reg=gs -mstack-protector-guard-symbol=guard -S %s -o - | FileCheck %s --check-prefix=GUARD
// RUN: lamvil++ -fno-clang -fno-pic -O0 -fstack-protector-strong -mstack-protector-guard-reg=gs -S %s -o - | FileCheck %s --check-prefix=OFFSET
// RUN: lamvil++ -fno-clang -fno-pic -O2 -fstack-protector-strong -mstack-protector-guard-reg=gs -S %s -o - | FileCheck %s --check-prefix=OFFSET
// RUN: lamvil++ -fno-clang -fno-pic -O2 -fstack-protector-strong -mstack-protector-guard=global -S %s -o - | FileCheck %s --check-prefix=GLOBAL
// RUN: not lamvil++ -fno-clang -fPIC -fstack-protector-strong -mstack-protector-guard-symbol=guard -S %s -o - 2>&1 | grep -q "guard-symbol= with -fPIC"
// RUN: lamvil++ -fno-clang -fPIC -fstack-protector-strong -mstack-protector-guard-symbol=guard -fno-stack-protector -S %s -o - | not grep __stack_chk_fail
// GUARD-LABEL:  escapes:
// GUARD-COUNT-2: qword ptr gs:[rip + "guard"]
// GUARD:        __stack_chk_fail
// OFFSET-LABEL: escapes:
// OFFSET-COUNT-2: qword ptr gs:[40]
// GLOBAL-LABEL: escapes:
// GLOBAL-COUNT-2: qword ptr [rip + "__stack_chk_guard"]
// RUN: lamvil++ -fno-clang -E -dM -fstack-protector-strong -x c++ /dev/null | FileCheck %s --check-prefix=MACRO
// NONE: escapes
// MACRO: #define __SSP_STRONG__ 2
// OUTPUT: 120
// SMASHED: stack smashing detected

#ifdef RUN
#include <cstdio>
#include <cstdlib>
#include <cstring>

struct Counter {
  int *n;
  ~Counter() { ++*n; }
};
[[gnu::noinline]] void fill(char *p, int n) { memset(p, 'x', n); }
[[gnu::noinline]] void count(Counter &c) { *c.n += 0; }
// The array must not reach `c`, whose destructor runs before the check.
[[gnu::noinline]] int overflow(int n, int *counted) {
  char bytes[16];
  Counter c{counted};
  count(c);
  fill(bytes, n);
  return bytes[3];
}
int main(int argc, char **argv) {
  int n = 0;
  printf("%d\n", overflow(atoi(argv[1]), &n));
}
#else
extern "C" {
void use(void *);
int get(int);
[[noreturn]] void fail();
[[noreturn]] void quit() noexcept;

// CHECK-LABEL: <escapes>:
// CHECK:      movq %fs:0x28, %[[A:r.*]]
// CHECK-NEXT: movq %[[A]], 0x[[#%x,SLOT:]](%rsp)
// CHECK:      R_X86_64_PLT32 use
// CHECK:      movq %fs:0x28, %[[B:r.*]]
// CHECK-NEXT: movq 0x[[#SLOT]](%rsp), %[[C:r.*]]
// CHECK-NEXT: cmpq %[[C]], %[[B]]
// CHECK-NEXT: jne
// CHECK:      retq
// CHECK:      R_X86_64_PLT32 __stack_chk_fail
int escapes() {
  int x;
  use(&x);
  return x;
}
// An index that is not known.
// CHECK-LABEL: <indexed>:
// CHECK: __stack_chk_fail
int indexed(int n) {
  int x[8];
  for (int i = 0; i != 8; ++i)
    x[i] = n * i;
  return x[n & 7];
}
// All accesses are inside of the object.
// CHECK-LABEL: <inside>:
// CHECK-NOT: %fs:0x28
// ALL-LABEL: <inside>:
// ALL: __stack_chk_fail
int inside(int n) {
  volatile int x[2];
  x[1] = n;
  return x[1];
}
// CHECK-LABEL: <switched_off>:
// CHECK-NOT: %fs:0x28
// ALL-LABEL: <switched_off>:
// ALL-NOT: %fs:0x28
__attribute__((no_stack_protector)) int switched_off(int n) {
  int x[4];
  use(x);
  return n;
}
// The frame ends at the jump, not at a return.
// CHECK-LABEL: <jumps>:
// ALL-LABEL: <jumps>:
// CHECK: R_X86_64_PLT32 use
// CHECK: jne
// CHECK: jmp
// CHECK-NEXT: R_X86_64_PLT32 get
int jumps(int n) {
  int x[4];
  use(x);
  [[clang::musttail]] return get(n);
}
// Elsewhere the check comes after the call.
// CHECK-LABEL: <calls>:
// CHECK: R_X86_64_PLT32 get
// CHECK: jne
// CHECK: retq
int calls(int n) {
  int x[4];
  use(x);
  return get(n);
}
// A call that unwinds the frame: the unwinder uses the return address. This function has no other end.
// CHECK-LABEL: <throws>:
// CHECK: jne
// CHECK: R_X86_64_PLT32 fail
void throws() {
  int x[4];
  use(x);
  fail();
}
// CHECK-LABEL: <never_ends>:
// CHECK-NOT: %fs:0x28
// CHECK: R_X86_64_PLT32 quit
void never_ends() {
  int x[4];
  use(x);
  quit();
}
// A check before the return and before _Unwind_Resume.
// CHECK-LABEL: <unwinds>:
// CHECK-COUNT-3: %fs:0x28
// CHECK: R_X86_64_PLT32 _Unwind_Resume
struct Array {
  int x[4];
  ~Array() { use(x); }
};
int unwinds(int n) {
  Array a;
  return get(n);
}
}
#endif
