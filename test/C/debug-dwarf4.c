// -gdwarf-4: addresses are in .debug_info, lists in .debug_ranges and .debug_loc, and calls have the tags of GNU tools.
// RUN: rm -rf %t && mkdir %t && cd %t && cp %s a.c
// RUN: lamvil -fno-clang -O2 -gdwarf-4 -g -c a.c && llvm-dwarfdump --verify a.o
// RUN: llvm-objdump -h a.o | FileCheck %s --check-prefix=SECTIONS --implicit-check-not=.debug_
// RUN: llvm-dwarfdump --debug-info --debug-line a.o > a.txt && llvm-objdump -r a.o >> a.txt && FileCheck %s < a.txt
// RUN: lamvil -fno-clang -O2 -gdwarf-5 -gdwarf-4 -S a.c -o - | FileCheck %s --check-prefix=ASM
// SECTIONS-DAG: .debug_line{{ }}
// SECTIONS-DAG: .debug_abbrev{{ }}
// SECTIONS-DAG: .debug_ranges{{ }}
// SECTIONS-DAG: .debug_loc{{ }}
// SECTIONS-DAG: .debug_info{{ }}
// GNU as takes a directory of its own only for DWARF 5.
// ASM:      .file 1 "{{.*}}.tmp/a.c"
// ASM-NEXT: .file 2 "{{.*}}.tmp/b.h"
// ASM-NOT:  .file

// CHECK: version = 0x0004
// CHECK:      DW_AT_ranges
// CHECK-NEXT:   [0x0000000000000000, 0x[[#%.16x,G:]])
// CHECK-NEXT:   [0x[[#%.16x,F:]], 0x[[#%.16x,END:]]))
// CHECK:      DW_AT_name ("g")
// CHECK:      DW_AT_low_pc (0x0000000000000000)
int s[2];
int *g(void) { return s; }

// CHECK:      DW_AT_name ("f")
// CHECK:      DW_AT_low_pc (0x[[#F]])
// CHECK:      DW_AT_GNU_all_call_sites (true)
// CHECK:      DW_AT_name ("a")
// CHECK:      DW_AT_location
// CHECK-NEXT:   [0x[[#F]], 0x{{.*}}): DW_OP_reg5 RDI
// CHECK:        0x[[#END]]): DW_OP_GNU_entry_value(DW_OP_reg5 RDI), DW_OP_stack_value)
// CHECK:      DW_AT_name ("b")
// CHECK:      DW_AT_location
// CHECK-NEXT:   [0x[[#F]], 0x{{.*}}): DW_OP_reg4 RSI
// CHECK:      DW_TAG_GNU_call_site
// CHECK-NEXT:   DW_AT_low_pc
// CHECK-NEXT:   DW_AT_abstract_origin ({{.*}} "h")
// CHECK:      0x[[#%.8x,S:]]: DW_TAG_GNU_call_site_parameter
// CHECK-NEXT:   DW_AT_location (DW_OP_reg5 RDI)
// CHECK-NEXT:   DW_AT_GNU_call_site_value (DW_OP_addr 0x0)
// CHECK:      DW_TAG_GNU_call_site_parameter
// CHECK-NEXT:   DW_AT_location (DW_OP_reg4 RSI)
// CHECK-NEXT:   DW_AT_GNU_call_site_value (DW_OP_GNU_entry_value(DW_OP_reg4 RSI), DW_OP_plus_uconst 0x1)
int h(int *, int);
int f(int a, int b) {
  int r = h(&s[1], b + 1);
#line 70 "b.h"
  return r + a;
}
// CHECK:      DW_TAG_variable
// CHECK-NEXT:   DW_AT_name ("s")
// CHECK:        DW_AT_location (DW_OP_addr 0x0)

// CHECK: version: 4
// CHECK:      file_names[  1]:
// CHECK-NEXT:   name: "a.c"
// CHECK-NEXT:   dir_index: 0
// CHECK:      file_names[  2]:
// CHECK-NEXT:   name: "b.h"
// CHECK:      70 {{[0-9]+}} 2

// The address is behind the abbreviation, DW_OP_reg5 with its size, and the size and the operation of the second one.
// CHECK: RELOCATION RECORDS FOR [.debug_info]:
// CHECK: [[#%.16x,S+5]] R_X86_64_64 s+0x4
