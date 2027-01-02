// Types, variables and scopes in .debug_info.
// RUN: lamvil -fno-clang -g -O0 -c %s -o %t.o && llvm-dwarfdump --verify %t.o
// RUN: llvm-dwarfdump --debug-info %t.o | FileCheck %s
// RUN: lamvil -fno-clang -g -O2 -c %s -o %t.o && llvm-dwarfdump --verify %t.o
// RUN: llvm-dwarfdump --debug-info %t.o | FileCheck %s --check-prefix=O2

struct opaque; struct list;
struct list {
  struct list *next;
  int low : 5;
  unsigned rest : 27;
  union {
    enum color { Red, Blue = -1 } color;
    float f;
  };
  struct opaque *o;
  char tail[];
};
struct unused {
  int x;
};
// Classes of system headers are described, too, if only pointers name them.
# 1 "named.h" 1 3
struct named { union in_named *u; };
union in_named { int in_union; };
# 27 "debug-variables.c" 2
struct named *named;
static int hidden = 7;
// The definition of a variable that nothing uses.
static int dropped;
const volatile long numbers[2][3] = {{1}};
struct list head;
_Thread_local int per_thread;
void use(void *, ...);
int f(struct list *restrict p, int n, int (*fn)(int, ...), struct { long a[4]; } big, int) {
  static int calls;
  char vla[n];
  _Alignas(64) int aligned;
  use(vla, &aligned, fn, big, p);
  for (int i = 0; i < n; ++i) {
    // A block without declarations.
    {
      {
        _Bool inner = i;
        use(&inner);
      }
    }
  }
  return ++calls + hidden;
}

// CHECK:      DW_TAG_subprogram
// CHECK-NEXT: DW_AT_name ("f")
// CHECK:      DW_AT_type ({{.*}} "int")
// CHECK-NEXT: DW_AT_prototyped
// CHECK:      DW_AT_frame_base (DW_OP_reg6 RBP)
// CHECK:      DW_AT_name ("p")
// CHECK-NEXT: DW_AT_type (0x[[RESTRICT:[0-9a-f]*]]
// CHECK:      DW_AT_location (DW_OP_fbreg -{{[0-9]+}})
// CHECK:      DW_AT_name ("fn")
// CHECK-NEXT: DW_AT_type ({{.*}} "int (*)(int, ...)")
// CHECK:      DW_AT_name ("big")
// CHECK:      DW_AT_location (DW_OP_fbreg +16)
// CHECK:      DW_TAG_formal_parameter
// CHECK-NEXT: DW_AT_type ({{.*}} "int")
// CHECK:      0x[[SIZE:[0-9a-f]*]]: DW_TAG_variable
// CHECK-NEXT: DW_AT_type ({{.*}} "unsigned long")
// CHECK:      DW_AT_artificial
// CHECK:      DW_AT_name ("vla")
// CHECK-NEXT: DW_AT_type (0x[[VLA:[0-9a-f]*]]
// CHECK:      DW_AT_location (DW_OP_fbreg -{{[0-9]+}}, DW_OP_deref)
// CHECK:      DW_AT_name ("aligned")
// CHECK:      DW_AT_location (DW_OP_fbreg -{{[0-9]+}}, DW_OP_deref)
// CHECK:      DW_AT_name ("calls")
// CHECK:      DW_AT_location (DW_OP_addrx
// CHECK:      DW_TAG_lexical_block
// CHECK:      DW_AT_name ("i")
// CHECK:      DW_TAG_lexical_block
// CHECK:      DW_AT_name ("inner")
// CHECK-NEXT: DW_AT_type ({{.*}} "_Bool")
// CHECK:      NULL
// CHECK:      DW_TAG_structure_type
// CHECK-NEXT: DW_AT_name ("list")
// CHECK-NEXT: DW_AT_decl_file ("{{.*}}debug-variables.c")
// CHECK-NEXT: DW_AT_decl_line (8)
// CHECK-NEXT: DW_AT_byte_size (24)
// CHECK:      DW_AT_name ("low")
// CHECK:      DW_AT_decl_line (10)
// CHECK:      DW_AT_data_bit_offset (64)
// CHECK-NEXT: DW_AT_bit_size (5)
// CHECK:      DW_AT_name ("rest")
// CHECK:      DW_AT_data_bit_offset (69)
// CHECK:      DW_TAG_member
// CHECK-NEXT: DW_AT_type (0x[[UNION:[0-9a-f]*]]
// CHECK-NEXT: DW_AT_decl_file
// CHECK-NEXT: DW_AT_decl_line (12)
// CHECK-NEXT: DW_AT_data_member_location (12)
// CHECK:      0x[[RESTRICT]]: DW_TAG_restrict_type
// CHECK:      0x[[VLA]]: DW_TAG_array_type
// CHECK:      DW_AT_count (0x[[SIZE]])
// CHECK:      DW_AT_name ("named")
// CHECK-NEXT: DW_AT_decl_file ("{{.*}}named.h")
// CHECK-NEXT: DW_AT_decl_line (1)
// CHECK-NEXT: DW_AT_byte_size (8)
// CHECK-NOT:  "unused"
// CHECK-NOT:  "dropped"
// CHECK:      DW_AT_name ("numbers")
// CHECK-NEXT: DW_AT_type ({{.*}} "const volatile long[2][3]")
// CHECK:      DW_AT_external
// CHECK:      DW_AT_name ("per_thread")
// CHECK:      DW_AT_location (DW_OP_const8u 0x0, DW_OP_GNU_push_tls_address)
// CHECK:      0x[[UNION]]: DW_TAG_union_type
// CHECK:      DW_AT_name ("opaque")
// CHECK-NEXT: DW_AT_declaration
// CHECK:      DW_AT_name ("in_named")
// CHECK:      DW_AT_byte_size (4)
// CHECK:      DW_AT_name ("in_union")
// CHECK:      DW_TAG_enumeration_type
// CHECK:      DW_AT_decl_line (13)
// CHECK:      DW_AT_const_value (-1)

// O2:     DW_AT_name ("inner")
// O2:     DW_AT_location (DW_OP_fbreg
