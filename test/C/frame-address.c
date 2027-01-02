// __builtin_frame_address and __builtin_return_address of callers, which have frame pointers here.
// RUN: lamvil -fno-clang -fno-omit-frame-pointer %s -o %t && %t
// RUN: lamvil -fno-clang -fno-omit-frame-pointer -O2 %s -o %t && %t
// RUN: lamvil -fno-clang -O2 -verify -stats -c %s -o %t.o 2>&1 | FileCheck %s --check-prefix=STATS --implicit-check-not=select:
// RUN: llvm-objdump -d --no-show-raw-insn %t.o | FileCheck %s
// RUN: lamvil -fno-clang -O2 -verify -stats --target=arm64-apple-macosx15 -c %s -o %t.arm64.o 2>&1 | FileCheck %s --check-prefix=STATS --implicit-check-not=select:
// RUN: %if aarch64-objdump %{ %aarch64-objdump --macho -d --no-show-raw-insn %t.arm64.o | FileCheck %s --check-prefix=ARM64 %}
// STATS: functions
#define NOINLINE __attribute__((noinline))
void *frames[3], *returns[3];
// CHECK-LABEL: <second_return>:
// CHECK:         movq (%rbp), %rax
// CHECK-NEXT:    movq (%rax), %rax
// CHECK-NEXT:    movq 0x8(%rax), %rax
// ARM64-LABEL: _second_return:
// ARM64:         ldr [[FRAME:x[0-9]+]], [x29]
// ARM64-NEXT:    ldr [[FRAME]], {{\[}}[[FRAME]]]
// ARM64-NEXT:    ldr x0, {{\[}}[[FRAME]], #0x8]
NOINLINE void *second_return(void) { return __builtin_return_address(2); }
NOINLINE int inner(void) {
  return __builtin_frame_address(1) == frames[1] && __builtin_frame_address(2) == frames[0] &&
         __builtin_return_address(1) == returns[1] && __builtin_return_address(2) == returns[0] &&
         second_return() == returns[1];
}
NOINLINE int middle(void) {
  frames[1] = __builtin_frame_address(0), returns[1] = __builtin_return_address(0);
  return inner() + 1;
}
NOINLINE int outer(void) {
  frames[0] = __builtin_frame_address(0), returns[0] = __builtin_return_address(0);
  return middle() + 1;
}
int main(void) { return outer() != 3; }
