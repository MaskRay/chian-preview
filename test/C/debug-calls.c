// Calls and what the caller still knows of their arguments, from which debuggers find what parameters had at the entry.
// RUN: lamvil -fno-clang -g -O2 -c %s -o %t.o && llvm-dwarfdump --verify %t.o
// RUN: llvm-dwarfdump --debug-info %t.o | FileCheck %s
// RUN: lamvil -fno-clang -g -O0 -c %s -o %t0.o
// RUN: llvm-dwarfdump --debug-info %t0.o | FileCheck %s --check-prefix=O0 --implicit-check-not=DW_TAG_call_site
// O0: DW_TAG_subprogram
struct pair {
  long x, y;
};
int declared(int, long, struct pair *, const char *, double);
__attribute__((noinline)) int after(int n) {
  __asm__ volatile("" ::: "rbx", "rdi");
  return declared(1, 2, 0, 0, 0) + 1;
}
int arguments(int n, long y) {
  struct pair local = {n, y};
  int r = declared(-1, y, &local, "text", 2.5);
  return r + after(n) + (int)y;
}
typedef double vector __attribute__((vector_size(16)));
void declared2(vector, double);
void vectors(vector v, double d) {
  declared2(v, d);
  declared2(v, d);
}
int pointer(int (*function)(int, int), int n) {
  function(100, n);
  return function(n, 3) + 1;
}
struct table {
  long unused;
  int (*function)(struct table *, int);
};
int memory(struct table *t) { return t->function(t, 7) + 1; }
int tail(int n) { return after(n); }
// An asm may have left anything in the register.
int unknown(void) {
  int n;
  __asm__("" : "=r"(n));
  return after(n) + 1;
}
// Two calls that share their code pass different values.
int shared(int c, int n) {
  if (c)
    n = declared(5, 6, 0, 0, 0) + 1;
  else
    n = declared(7, 6, 0, 0, 0) + 1;
  return n;
}

// The function does not keep the parameter.
// CHECK:      DW_AT_name ("after")
// CHECK:      DW_AT_call_all_calls (true)
// CHECK:      DW_AT_name ("n")
// CHECK:        DW_OP_entry_value(DW_OP_reg5 RDI), DW_OP_stack_value)

// CHECK:      DW_AT_name ("arguments")
// CHECK:      DW_TAG_call_site{{$}}
// CHECK-NEXT: DW_AT_call_return_pc
// CHECK-NEXT: DW_AT_call_origin (0x[[#%.8x,DECLARED:]] "declared")
// CHECK:      DW_AT_location (DW_OP_reg5 RDI)
// CHECK-NEXT: DW_AT_call_value (DW_OP_constu 0xffffffff)
// CHECK:      DW_AT_location (DW_OP_reg4 RSI)
// CHECK-NEXT: DW_AT_call_value (DW_OP_{{fbreg -[0-9]+, DW_OP_deref|breg.*}})
// CHECK:      DW_AT_location (DW_OP_reg1 RDX)
// CHECK-NEXT: DW_AT_call_value (DW_OP_fbreg -{{[0-9]+}})
// CHECK:      DW_AT_location (DW_OP_reg2 RCX)
// CHECK-NEXT: DW_AT_call_value (DW_OP_addrx
// CHECK:      DW_AT_location (DW_OP_reg17 XMM0)
// CHECK-NEXT: DW_AT_call_value (DW_OP_constu 0x4004000000000000)
// CHECK:      NULL
// CHECK:      DW_AT_call_origin ({{.*}} "after")

// An expression has 8 bytes: nothing is said of the vector.
// CHECK:      DW_AT_name ("vectors")
// CHECK:      DW_AT_name ("v")
// CHECK:        : DW_OP_fbreg -{{[0-9]+}})
// CHECK:      DW_TAG_call_site{{$}}
// CHECK-NOT:  XMM0
// CHECK:      DW_AT_location (DW_OP_reg18 XMM1)

// CHECK:      DW_AT_name ("pointer")
// CHECK:      DW_AT_call_target (DW_OP_{{.*}})
// CHECK:      DW_AT_location (DW_OP_reg5 RDI)
// CHECK-NEXT: DW_AT_call_value (DW_OP_constu 0x64)

// No register has the address of the function.
// CHECK:      DW_AT_name ("memory")
// CHECK:      DW_TAG_call_site{{$}}
// CHECK-NEXT: DW_AT_call_return_pc
// CHECK-EMPTY:
// CHECK:      DW_AT_call_value (DW_OP_lit7)

// The frame is gone, and with it all but constants and what the caller knows.
// CHECK:      DW_AT_name ("tail")
// Debuggers look at the last byte of the jump for the variables of this frame.
// CHECK:      DW_AT_high_pc (0x[[#%.16x,TAIL_END:]])
// CHECK:        0x[[#TAIL_END-1]]): DW_OP_reg5 RDI
// CHECK-NEXT:   [0x[[#TAIL_END-1]], 0x[[#TAIL_END]]): DW_OP_entry_value(DW_OP_reg5 RDI), DW_OP_stack_value)
// CHECK:      DW_TAG_call_site{{$}}
// CHECK-NEXT: DW_AT_call_return_pc
// CHECK-NEXT: DW_AT_call_tail_call (true)
// CHECK-NEXT: DW_AT_call_origin ({{.*}} "after")
// CHECK:      DW_AT_call_value (DW_OP_entry_value(DW_OP_reg5 RDI))

// CHECK:      DW_AT_name ("unknown")
// CHECK:      DW_AT_call_origin ({{.*}} "after")
// CHECK-EMPTY:
// CHECK-NEXT: NULL

// CHECK:      DW_AT_name ("shared")
// CHECK:      DW_AT_call_origin ({{.*}} "declared")
// CHECK-EMPTY:
// CHECK-NEXT: NULL

// CHECK:      0x[[#DECLARED]]: DW_TAG_subprogram
// CHECK-NEXT: DW_AT_name ("declared")
// CHECK-NEXT: DW_AT_external (true)
// CHECK-NEXT: DW_AT_declaration (true)
