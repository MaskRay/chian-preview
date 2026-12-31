// Without PIC the address of a function is an absolute relocation: a linker then gives the function of a shared library
// the same address everywhere.
// RUN: lamvil -fno-pic -O0 -c %s -o %t.O0.o && llvm-readobj -r %t.O0.o | FileCheck %s
// RUN: lamvil -fno-pic -O2 -c %s -o %t.O2.o && llvm-readobj -r %t.O2.o | FileCheck %s
// RUN: lamvil -fpie -O2 -c %s -o %t.pie.o && llvm-readobj -r %t.pie.o | FileCheck %s --check-prefix=PIE
extern int function(int), array[], weak(void) __attribute__((weak));
// CHECK: R_X86_64_32 function 0x0
// PIE: R_X86_64_REX_GOTPCRELX function
void *f(void) { return function; }
// CHECK: R_X86_64_32 array 0x190
void *g(void) { return array + 100; }
// Below the start, the sum may be negative.
// CHECK: R_X86_64_PC32 array 0xFFFFFFFFFFFFFFF8
void *h(void) { return array - 1; }
// CHECK: R_X86_64_REX_GOTPCRELX weak
void *i(void) { return weak; }
