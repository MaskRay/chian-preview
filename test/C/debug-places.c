// Where variables are in optimized code: in registers, words of the frame, constants, addresses and pieces.
// RUN: lamvil -fno-clang -g -O1 -c %s -o %t.o && llvm-dwarfdump --verify %t.o
// RUN: llvm-dwarfdump --debug-info %t.o | FileCheck %s
// RUN: lamvil -fno-clang -g -O2 -c %s -o %t2.o && llvm-dwarfdump --verify %t2.o
// RUN: llvm-dwarfdump --debug-info %t2.o | FileCheck %s --check-prefix=O2
struct pair {
  int x;
  long y;
};
int g(int);
static int global;
static long rows[128][128];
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
long h(int);
extern long big;
int narrow(int c) {
  long v;
  if (c & 1)
    v = big;
  else
    v = h(c);
  g(c);
  return (int)v + c;
}
extern volatile int sink;
int ahead(int x, int y) {
  int r = 1;
  sink = 1;
  sink = 2;
  int t = x * y;
  r = 7;
  sink = 3;
  return t + r;
}
extern volatile long clock;
int spilled(int c, int *p) {
  long v = clock, w = clock;
  int a = p[0], b = p[1], d = p[2], e = p[3], j = p[4], h = p[5], i = p[6], k = p[7];
  int r = g(c);
  sink = r;
  r += g(a) * b + d * e + j * h + i * k;
  sink = r;
  return r + (int)v + (int)w + a + b + d + e + j + h + i + k + c;
}
int ends(int c, int *a) {
  int n = 1, m = 2;
  if (c > 7) {
    int t = a[c];
    a[1] = t;
    n = t + 4;
    a[3] = n;
    a[2] = 3;
  } else if (c > 3) {
    int t = a[c + 1];
    a[1] = t;
    m = t + 4;
    a[3] = m;
    a[2] = 3;
  }
  return g(5);
}
extern int *cell;
int again(int n) {
  int last;
  *cell = n;
  do {
    *cell = 1;
    last = g(0);
  } while (last);
  return last;
}
int unused(int n, char *text, float half) { return g(1) + 1; }
long across(long n) {
  __asm__ volatile("nop" : : : "rax", "xmm1");
  return n;
}
int late(int n) {
  int tripled = n * 3;
  g(1);
  return tripled;
}
double converted(double old, int n) { return n; }
long read_long(long *);
long in_memory(long n) { return read_long(&n); }
int on_stack(int a, int b, int c, int d, int e, int f, int s) { return a * b + s; }
long after_load(long n, char *text) {
  long left = n;
  long *row = rows[(int)text[0]];
  left--;
  return n ? read_long(row) + n : 0;
}
static inline void fill(int *to, int count, int key) {
  for (int i = 0; i < count; ++i)
    to[i] ^= key;
}
int filled(int *to, int count, int key) {
  fill(to, count, key);
  return g(key);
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
// The parameter of an inlined call has one place in the whole call.
// CHECK:      DW_TAG_inlined_subroutine
// CHECK-NEXT: DW_AT_abstract_origin ({{.*}} "twice")
// CHECK:      DW_TAG_formal_parameter
// CHECK-NEXT: DW_AT_abstract_origin ({{.*}} "a")
// CHECK-NEXT: DW_AT_location (DW_OP_fbreg -{{[0-9]+}})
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
// Behind the start of a call, an argument is where the function keeps it, until the epilogue takes the register away.
// O2:      DW_AT_name ("f")
// O2:      DW_AT_low_pc (0x[[#%.16x,F:]])
// O2:      DW_AT_frame_base (DW_OP_call_frame_cfa)
// O2:      DW_AT_name ("n")
// O2:        [0x[[#F]], 0x{{.*}}): DW_OP_reg5 RDI
// O2-NEXT:   DW_OP_reg3 RBX
// O2-NEXT:   DW_OP_entry_value(DW_OP_reg5 RDI), DW_OP_stack_value)
// O2:      DW_AT_name ("behind")
// O2:      DW_AT_name ("p")
// O2:        [0x[[#%.16x,BEHIND:]], 0x[[#%.16x,CALL:]]): DW_OP_reg5 RDI
// O2-NEXT:   [0x[[#CALL]], 0x[[#CALL+30]]): DW_OP_reg3 RBX
// O2-NEXT:   DW_OP_entry_value(DW_OP_reg5 RDI), DW_OP_stack_value)
// O2:      DW_AT_name ("n")
// O2:        [0x[[#BEHIND]], 0x[[#CALL+4]]): DW_OP_reg4 RSI
// O2-NEXT:   DW_OP_entry_value(DW_OP_reg4 RSI), DW_OP_stack_value)
// A constant holds from the operation behind which the assignment is, not from the multiplication, which is earlier.
// O2:      DW_AT_name ("ahead")
// O2:      DW_AT_name ("r")
// O2:        [0x{{.*}}, 0x[[#%.16x,THIRD:]]): DW_OP_implicit_value 0x4 0x01 0x00 0x00 0x00
// O2-NEXT:   [0x[[#THIRD]], 0x[[#THIRD+7]]): DW_OP_implicit_value 0x4 0x07 0x00 0x00 0x00)
// The frame has only the low half of `v`.
// O2:      DW_AT_name ("spilled")
// O2:      DW_AT_name ("v")
// O2:      DW_AT_location (indexed
// O2-NEXT:   DW_OP_reg3 RBX)
// The two arms have the same end, in which one changes `n` and the other one `m`.
// O2:      DW_AT_name ("ends")
// O2:      DW_AT_name ("n")
// O2:        [0x[[#%.16x,ENDS:]], 0x[[#%.16x,TAIL:]]): DW_OP_implicit_value 0x4 0x01 0x00 0x00 0x00)
// O2:      DW_AT_name ("m")
// O2:        [0x[[#ENDS]], 0x[[#TAIL]]): DW_OP_implicit_value 0x4 0x02 0x00 0x00 0x00)
// O2:      DW_TAG_lexical_block
// O2:        , 0x[[#TAIL+16]]))
// The loop destroys the argument, so at its start, which is aligned to 16 bytes, the register may have something else.
// O2:      DW_AT_name ("again")
// O2:      DW_AT_low_pc (0x[[#%.16x,AGAIN:]])
// O2:      DW_AT_name ("n")
// O2:        [0x[[#AGAIN]], 0x[[#AGAIN+16]]): DW_OP_reg5 RDI
// O2-NEXT:   DW_OP_entry_value(DW_OP_reg5 RDI), DW_OP_stack_value)
// Nothing reads these. They are still there at the call, where a breakpoint on the function can stop.
// O2:      DW_AT_name ("unused")
// O2:      DW_AT_low_pc (0x[[#%.16x,UNUSED:]])
// O2:      DW_AT_name ("n")
// O2:        [0x[[#UNUSED]], 0x[[#UNUSED+6]]): DW_OP_reg5 RDI
// O2-NEXT:   DW_OP_entry_value(DW_OP_reg5 RDI), DW_OP_stack_value)
// O2:      DW_AT_name ("text")
// O2:        [0x[[#UNUSED]], 0x[[#%.16x,CALLED:]]): DW_OP_reg4 RSI
// O2-NEXT:   DW_OP_entry_value(DW_OP_reg4 RSI), DW_OP_stack_value)
// O2:      DW_AT_name ("half")
// O2:        [0x[[#UNUSED]], 0x[[#CALLED]]): DW_OP_reg17 XMM0
// O2-NEXT:   DW_OP_entry_value(DW_OP_reg17 XMM0), DW_OP_stack_value)
// An asm changes only the general registers that it names.
// O2:      DW_AT_name ("across")
// O2:      DW_AT_name ("n")
// O2:      DW_AT_location (DW_OP_reg5 RDI)
// The scheduler moves the multiplication behind the call, and the variable has a place from there on.
// O2:      DW_AT_name ("late")
// O2:      DW_AT_name ("tripled")
// O2:      DW_AT_location (indexed
// O2-NEXT:   DW_OP_reg0 RAX)
// The register of `old` is cleared, in 3 bytes, before the conversion writes its low half.
// O2:      DW_AT_name ("converted")
// O2:      DW_AT_low_pc (0x[[#%.16x,CONVERTED:]])
// O2:      DW_AT_name ("old")
// O2:        [0x[[#CONVERTED]], 0x[[#CONVERTED+3]]): DW_OP_reg17 XMM0
// O2-NEXT:   DW_OP_entry_value(DW_OP_reg17 XMM0), DW_OP_stack_value)
// The scheduler moves the address in front of the store of the argument, and a breakpoint can stop between them.
// O2:      DW_AT_name ("in_memory")
// O2:      DW_AT_low_pc (0x[[#%.16x,IN_MEMORY:]])
// O2:      DW_AT_name ("n")
// O2:        [0x[[#IN_MEMORY]], 0x[[#%.16x,STORED:]]): DW_OP_reg5 RDI
// O2-NEXT:   [0x[[#STORED]], {{.*}}): DW_OP_fbreg -16)
// The parameters in registers do not wait for the load of the one on the stack.
// O2:      DW_AT_name ("on_stack")
// O2:      DW_AT_name ("a")
// O2:      DW_AT_location (DW_OP_reg5 RDI)
// No instruction computes the new value of `left`. It starts behind the load, which is 4 bytes long, although the
// operation between them, the address of the row, is in another block.
// O2:      DW_AT_name ("after_load")
// O2:      DW_AT_low_pc (0x[[#%.16x,AFTER_LOAD:]])
// O2:      DW_AT_name ("left")
// O2:        [0x[[#AFTER_LOAD]], 0x[[#AFTER_LOAD+4]]): DW_OP_reg5 RDI
// O2-NEXT:   DW_OP_breg5 RDI-1, DW_OP_stack_value
// The code of the inlined call ends with the jump back to the head of a loop.
// O2:      DW_AT_name ("filled")
// O2:      DW_TAG_inlined_subroutine
// O2:      DW_AT_abstract_origin ({{.*}} "to")
// O2-NEXT: DW_AT_location (DW_OP_reg5 RDI)
