// The line table and its unit. clang's has the same lines.
// RUN: rm -rf %t && mkdir %t && cd %t && cp %s a.c && lamvil -fno-clang -g -c a.c && llvm-dwarfdump --verify a.o
// RUN: llvm-dwarfdump --debug-info --debug-line a.o | FileCheck %s
// RUN: not lamvil -fno-clang -gdwarf-4 -c a.c 2>&1 | FileCheck %s --check-prefix=DWARF4
// The only file is entered twice, as BFD wants a file 1.
// RUN: echo 'int one(void) { return 1; }' > one.c && lamvil -fno-clang -g -c one.c && llvm-dwarfdump --debug-line one.o | FileCheck %s --check-prefix=ONE
// ONE:      file_names[  0]:
// ONE-NEXT: name: "one.c"
// ONE:      file_names[  1]:
// ONE-NEXT: name: "one.c"
// DWARF4: -gdwarf-4 is not supported yet
// CHECK:      DW_AT_language	(DW_LANG_C11)
// CHECK:      DW_AT_name	("a.c")
// CHECK:      DW_AT_comp_dir	("{{.*}}.tmp")
// CHECK:      DW_AT_name	("f")
// CHECK:      name: "a.c"
// CHECK:      name: "other.h"
// CHECK:      0x{{0+}} [[#@LINE+4]] 0 0
// CHECK-NEXT: [[#@LINE+4]] 5 0 {{.*}} prologue_end
// CHECK:      70 {{[0-9]+}} 1
int g(int);
int f(int a) {
  a += 2;
#line 70 "other.h"
  return g(a);
}
