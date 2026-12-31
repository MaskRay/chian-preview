// Debug info in Mach-O files.
// RUN: lamvil -fno-clang --target=arm64-apple-macosx15.2 -g -O1 -c %s -o %t.o && llvm-dwarfdump --verify %t.o
// RUN: llvm-objdump -r -s --section=__debug_addr %t.o | FileCheck %s --check-prefix=ADDR
// RUN: llvm-dwarfdump --debug-info %t.o | FileCheck %s
_Thread_local int per_thread = 3;
int array[4] = {1};
int g(int);
int first(int n) { return g(n) + per_thread; }
struct pair {
  int x, y;
};
int second(int n) {
  int *p = array;
  struct pair s = {n, 7};
  g(n);
  return p[n] + s.x + s.y;
}
// LLDB does not apply the relocations.
// ADDR:      ARM64_RELOC_UNSIGNED __text
// ADDR-NEXT: ARM64_RELOC_UNSIGNED __text
// ADDR-NEXT: ARM64_RELOC_UNSIGNED __data
// ADDR:      {{ }}1c000000 05000800 00000000 00000000
// ADDR-NEXT: {{ }}30000000 00000000 d8000000 00000000

// CHECK:      DW_AT_name ("second")
// CHECK:      DW_AT_frame_base (DW_OP_reg29{{.*}})
// CHECK:      DW_AT_name ("n")
// CHECK:        DW_OP_reg0
// dsymutil would not move the address of `array` here.
// CHECK:      DW_AT_name ("p")
// CHECK-NEXT: DW_AT_type
// CHECK-NEXT: DW_AT_decl_file
// CHECK-NEXT: DW_AT_decl_line
// CHECK-EMPTY:
// CHECK:      DW_AT_name ("s")
// CHECK:        DW_OP_reg0{{.*}}, DW_OP_piece 0x4, DW_OP_constu 0x7, DW_OP_stack_value, DW_OP_piece 0x4
// CHECK:      DW_AT_name ("per_thread")
// CHECK:      DW_AT_location (DW_OP_const8u 0xc0, DW_OP_form_tls_address)
// CHECK:      DW_AT_name ("array")
// CHECK:      DW_AT_location (DW_OP_addrx 0x2)
