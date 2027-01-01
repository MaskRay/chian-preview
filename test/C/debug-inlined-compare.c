// The compare of an inlined call is a part of the branch. The entry and the line of the call have its address.
// RUN: lamvil -fno-clang -g -O2 -c %s -o %t.o && llvm-dwarfdump --debug-info --debug-line %t.o | FileCheck %s
// RUN: lamvil -fno-clang -g -O2 --target=arm64-apple-macos -c %s -o %t2.o
// RUN: llvm-dwarfdump --debug-info --debug-line %t2.o | FileCheck %s
int g(int);
static inline int is_positive(int s) {
  return s > 5;
}
int branch(int s) {
  if (is_positive(s))
    return g(1);
  return g(2) + 1;
}
// CHECK:      DW_AT_name ("branch")
// CHECK:      DW_TAG_inlined_subroutine
// CHECK-NEXT: DW_AT_abstract_origin ({{.*}} "is_positive")
// CHECK:        {{\[|\(}}0x[[#%.16x,COMPARE:]]
// CHECK:      DW_AT_call_line (10)
// CHECK:      0x[[#COMPARE]] 7
// CHECK-NEXT: 10
