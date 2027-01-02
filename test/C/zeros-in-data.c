// With -fno-zero-initialized-in-bss, variables of zeros have their bytes in the file, as with clang.
// RUN: clang -w -O2 -fno-zero-initialized-in-bss -c %s -o %t.ref.o && llvm-readelf -SW %t.ref.o | FileCheck %s
// RUN: lamvil -w -fno-clang -O0 -fno-zero-initialized-in-bss -c %s -o %t.o && llvm-readelf -SW %t.o | FileCheck %s
// RUN: lamvil -w -fno-clang -O2 -fno-zero-initialized-in-bss %s -o %t && %t
// RUN: lamvil -w -fno-clang --target=arm64-apple-macosx15 -fno-zero-initialized-in-bss -c %s -o %t.o && llvm-objdump -h %t.o | FileCheck %s --check-prefix=MACHO
int zeros[100];
// CHECK-DAG: ] .data {{ *}}PROGBITS {{[0-9a-f]+ [0-9a-f]+}} 000190
// MACHO: __data {{ *}}00000190
__thread int thread_zeros[2];
// CHECK-DAG: ] .tdata {{ *}}PROGBITS {{[0-9a-f]+ [0-9a-f]+}} 000008
// MACHO: __thread_data {{ *}}00000008
#ifdef __ELF__
__attribute__((section(".bss.named"))) int named[4];
#else
extern int named[4];
#endif
// CHECK-DAG: ] .bss.named {{ *}}NOBITS {{[0-9a-f]+ [0-9a-f]+}} 000010
int main(void) { return zeros[99] | thread_zeros[1] | named[3]; }
