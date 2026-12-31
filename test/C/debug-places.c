// Where variables are in optimized code: in registers, words of the frame, constants, addresses and pieces.
// RUN: lamvil -fno-clang -g -O1 -c %s -o %t.o && llvm-dwarfdump --verify %t.o
// RUN: llvm-dwarfdump --debug-info %t.o | FileCheck %s
struct pair {
  int x;
  long y;
};
int g(int);
static int global;
static int unread = 7;
static int twice(int a) { return g(a) * 2; }
long f(int n, double d) {
  int zero = 0;
  int *p = &global;
  float half = 0.5f;
  struct pair s = {n, n + 2L};
  g(zero);
  s.y += twice(n);
  zero = g(n);
  global = unread = zero;
  return s.x + s.y + *p + (long)(half * d);
}
void use(struct pair *);
void partly(int n, int *a) {
  struct pair whole;
  use(&whole);
  for (int i = 0; i != n; ++i)
    whole.x += a[i];
  use(&whole);
}
static inline void add(struct pair *p, int n) {
  int sum = g(n);
  p->x = sum;
  g(4);
  p->y = sum;
}
void behind(struct pair *p, int n) {
  add(p, n);
  p->x = 1;
}
int masked(unsigned x) {
  unsigned sum = (x | 0x100) + 1;
  g(5);
  return sum & 0xff;
}
// An argument is in its register until the call, whose callee can change that, and in the frame if it is used later.
// CHECK:      DW_AT_name ("f")
// CHECK:      DW_AT_name ("n")
// CHECK:      DW_AT_location (indexed
// CHECK-NEXT:   DW_OP_reg5 RDI
// CHECK:        DW_OP_fbreg -{{[0-9]+}})
// CHECK:      DW_AT_name ("d")
// CHECK:        DW_OP_reg17 XMM0
// CHECK:      DW_AT_name ("zero")
// CHECK:        DW_OP_implicit_value 0x4 0x00 0x00 0x00 0x00
// CHECK-NEXT:   DW_OP_reg0 RAX
// CHECK:      DW_AT_name ("p")
// CHECK:        DW_OP_addrx 0x{{[0-9a-f]+}}, DW_OP_stack_value)
// CHECK:      DW_AT_name ("half")
// CHECK:        DW_OP_implicit_value 0x4 0x00 0x00 0x00 0x3f)
// CHECK:      DW_AT_name ("s")
// CHECK:        DW_OP_piece 0x4, DW_OP_piece 0x4, {{.*}}, DW_OP_piece 0x8
// The parameter of an inlined call has places in the call.
// CHECK:      DW_TAG_inlined_subroutine
// CHECK-NEXT: DW_AT_abstract_origin ({{.*}} "twice")
// CHECK:      DW_TAG_formal_parameter
// CHECK-NEXT: DW_AT_abstract_origin ({{.*}} "a")
// CHECK-NEXT: DW_AT_location (indexed
// In the loop, one member is elsewhere. Behind it, the variable is in memory as a whole.
// CHECK:      DW_AT_name ("whole")
// CHECK:        DW_OP_fbreg [[WHOLE:-[0-9]+]]{{$}}
// CHECK:        DW_OP_fbreg -{{[0-9]+}}, DW_OP_piece 0x4, DW_OP_fbreg -{{[0-9]+}}, DW_OP_piece 0xc
// CHECK-NEXT:   DW_OP_fbreg [[WHOLE]])
// Places end with the code of the inlined call.
// CHECK:      DW_AT_name ("behind")
// CHECK:      DW_TAG_inlined_subroutine
// CHECK:        , 0x[[#%.16x,END:]]))
// CHECK:      DW_AT_abstract_origin ({{.*}} "sum")
// CHECK-NEXT: DW_AT_location (indexed
// CHECK-NEXT:   DW_OP_reg0 RAX
// CHECK-NEXT:   , 0x[[#END]]): DW_OP_fbreg -{{[0-9]+}})
// Only the low bits are computed.
// CHECK:      DW_AT_name ("masked")
// CHECK:      DW_AT_name ("sum")
// CHECK:      DW_AT_decl_line
// CHECK-EMPTY:
// Nothing reads the variable, so its stores and its bytes are gone.
// CHECK:      DW_AT_name ("unread")
// CHECK-NOT:  DW_AT_location
// CHECK:      DW_TAG
