// Without PIC, the entries of a jump table are 32-bit addresses, and one load reads the target.
// RUN: lamvil -fno-clang -verify -O2 -fno-pie -c %s -o %t.o
// RUN: llvm-objdump -dr --no-show-raw-insn --no-leading-addr %t.o | FileCheck %s
// RUN: llvm-readobj -r %t.o | FileCheck %s --check-prefix=TABLE
// RUN: lamvil -fno-clang -verify -O2 -fpie -c %s -o %t.pie.o
// RUN: llvm-readobj -r %t.pie.o | FileCheck %s --check-prefix=PIE
// RUN: lamvil -fno-clang -O2 -fno-pie -no-pie %s -o %t && %t
// RUN: lamvil -fno-clang -O2 -fno-pie -no-pie -ffunction-sections %s -o %t && %t

// TABLE:         Section ({{.*}}) .rela.rodata {
// TABLE-COUNT-6:   R_X86_64_32 .text
// PIE:           Section ({{.*}}) .rela.rodata {
// PIE-COUNT-6:     R_X86_64_PC32 .text
// PIE-NOT:       R_X86_64_32

__attribute__((noinline)) int f(int x) {
  __asm__ volatile("");
  return x;
}

// CHECK-LABEL: <g>:
// CHECK:         movl (,%r{{..}},4), %e[[T:..]]
// CHECK-NEXT:    R_X86_64_32S .rodata
// CHECK-NEXT:    jmpq *%r[[T]]
__attribute__((noinline)) int g(int x) {
  switch (x) {
  case 10: return f(3);
  case 11: return f(9) * 2;
  case 12: return f(1) + 5;
  case 13: return f(77) ^ 1;
  case 14: return f(5) - 3;
  case 15: return f(x) % 7;
  }
  return -1;
}

int main(void) {
  static const int expected[] = {-1, 3, 18, 6, 76, 2, 1, -1};
  for (int i = 0; i != 8; ++i)
    if (g(9 + i) != expected[i])
      return i + 1;
  return 0;
}
