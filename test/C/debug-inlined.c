// Inlined calls in .debug_info, and the description that they share with the function's own code.
// RUN: lamvil -fno-clang -g -O2 -c %s -o %t.o && llvm-dwarfdump --verify %t.o
// RUN: llvm-dwarfdump --debug-info %t.o | FileCheck %s
extern volatile int sink;
void use(int);
static int leaf(int a) {
  int twice = a * 2;
  {
    int inner = twice + sink;
    use(inner);
    return inner;
  }
}
static int middle(int b) { return leaf(b + sink) + sink; }
int both(int d) {
  use(d);
  return d + sink;
}
int f(void) {
  return middle(2) +
         both(3);
}
// CHECK:      DW_TAG_subprogram
// CHECK-NEXT: DW_AT_abstract_origin (0x[[BOTH:[0-9a-f]*]] "both")
// CHECK-NEXT: DW_AT_low_pc
// CHECK:      0x[[BOTH]]: DW_TAG_subprogram
// CHECK-NEXT: DW_AT_name ("both")
// CHECK-NOT:  DW_AT_low_pc
// CHECK:      DW_AT_inline (DW_INL_inlined)
// CHECK:      DW_AT_name ("f")
// CHECK:      DW_AT_low_pc
// CHECK:      DW_TAG_inlined_subroutine
// CHECK-NEXT: DW_AT_abstract_origin (0x[[BOTH]] "both")
// CHECK:      DW_AT_call_line (21)
// CHECK-NEXT: DW_AT_call_column (10)
// CHECK:      DW_TAG_inlined_subroutine
// CHECK-NEXT: DW_AT_abstract_origin ({{.*}} "middle")
// CHECK-NEXT: DW_AT_ranges
// CHECK:      DW_AT_call_line (20)
// CHECK:      DW_TAG_inlined_subroutine
// CHECK-NEXT: DW_AT_abstract_origin (0x[[LEAF:[0-9a-f]*]] "leaf")
// CHECK:      DW_AT_call_line (14)
// CHECK:      DW_TAG_lexical_block
// CHECK-NEXT: DW_AT_abstract_origin (0x[[BLOCK:[0-9a-f]*]])
// CHECK-NEXT: DW_AT_ranges
// CHECK:      0x[[LEAF]]: DW_TAG_subprogram
// CHECK:      DW_AT_inline (DW_INL_inlined)
// CHECK:      0x[[BLOCK]]: DW_TAG_lexical_block
// CHECK:      DW_AT_name ("inner")
