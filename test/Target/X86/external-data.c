// Which symbols of other modules are accessed without the GOT, and how the linker may change loads from it.
// RUN: lamvil -fno-clang -O2 -fPIE -c %s -o %t.o && llvm-readelf -r %t.o | FileCheck %s --check-prefixes=GOT,PLT
// RUN: lamvil -fno-clang -O2 -fPIE -fdirect-access-external-data -c %s -o %t.o && llvm-readelf -r %t.o | FileCheck %s --check-prefixes=PC32,PLT
// RUN: lamvil -fno-clang -O2 -fPIC -fdirect-access-external-data -c %s -o %t.o && llvm-readelf -r %t.o | FileCheck %s --check-prefixes=GOT,PLT
// RUN: lamvil -fno-clang -O2 -fno-pic -c %s -o %t.o && llvm-readelf -r %t.o | FileCheck %s --check-prefixes=PC32,ABS
// RUN: lamvil -fno-clang -O2 -fno-pic -fno-direct-access-external-data -c %s -o %t.o && llvm-readelf -r %t.o | FileCheck %s --check-prefixes=GOT,PLT
// RUN: lamvil -fno-clang -O2 -fPIE -Wa,-mrelax-relocations=no -c %s -o %t.o && llvm-readelf -r %t.o | FileCheck %s --check-prefix=UNRELAXED
extern int data, weak __attribute__((weak));
extern _Thread_local int tls;
int function(void);
// GOT:       R_X86_64_REX_GOTPCRELX {{.*}} data - 4
// PC32:      R_X86_64_PC32          {{.*}} data - 4
// UNRELAXED: R_X86_64_GOTPCREL      {{.*}} data - 4
int load(void) { return data; }
// PLT: R_X86_64_REX_GOTPCRELX {{.*}} function - 4
// ABS: R_X86_64_32 {{.*}} function + 0
int (*address(void))(void) { return function; }
// GOT:  R_X86_64_REX_GOTPCRELX {{.*}} weak - 4
// PC32: R_X86_64_REX_GOTPCRELX {{.*}} weak - 4
int *of_weak(void) { return &weak; }
// PLT: R_X86_64_{{GOTTPOFF|TLSGD}} {{.*}} tls - 4
int of_tls(void) { return tls; }
