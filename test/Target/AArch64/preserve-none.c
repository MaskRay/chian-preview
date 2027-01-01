// The registers that clang uses for the attribute preserve_none: x20 to x28 and then x0 to x7, which are the only ones
// for 8 and 16 bits.
// REQUIRES: aarch64-objdump
// RUN: lamvil -fno-clang --target=arm64-apple-macosx15 -O2 -c %s -o %t.o && %aarch64-objdump --macho -d --no-show-raw-insn %t.o | FileCheck %s
#define PN __attribute__((preserve_none))
struct Large { long a[4]; };
PN void many(int, int, int, int, int, int, int, int, int, int, int);
// CHECK-LABEL: _call_many:
// CHECK:       stp {{.*}}x28, x27
// CHECK-DAG:   mov x20, #0x1
// CHECK-DAG:   mov x28, #0x9
// CHECK-DAG:   mov x0, #0xa
// CHECK-DAG:   mov x1, #0xb
// CHECK:       bl _many
// CHECK:       ldp {{.*}}x28, x27
void call_many(void) { many(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11); }
PN struct Large narrow(short, int, char, double);
// The callee may change registers that this function does not use.
// CHECK-LABEL: _call_narrow:
// CHECK:       stp d15, d14
// CHECK-DAG:   mov x20, sp
// CHECK-DAG:   mov x0, #0x1
// CHECK-DAG:   mov x21, #0x2
// CHECK-DAG:   mov x1, #0x3
// CHECK-DAG:   fmov d0, #4.0
// CHECK:       bl _narrow
// CHECK:       ldp d15, d14
long call_narrow(void) { return narrow(1, 2, 3, 4).a[1]; }
// CHECK-LABEL: _next:
// CHECK-NOT:   stp
// CHECK:       br x
struct Table { PN int (*f)(struct Table *, int); };
PN int next(struct Table *t, int i) { __attribute__((musttail)) return t[i].f(t, i + 1); }
