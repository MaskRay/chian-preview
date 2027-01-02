// An operand in memory reads `t` after the arguments took its register and it was copied for the last of them.
// RUN: lamvil -fno-clang -verify -O2 -S %s -o - | FileCheck %s
struct T { long pad[13]; void *function, *manager; void (*invoke)(void *, void *, struct T *, void *, void *); };
void other(void *, struct T *, void *, void *);
// CHECK-LABEL: call_member:
// CHECK:       lea [[FUNCTION:[a-z0-9]+]], [rsi + 104]
// CHECK:       mov [[T:[a-z0-9]+]], rsi
// CHECK:       mov rsi, [[FUNCTION]]
// CHECK:       mov rdx, [[T]]
// CHECK:       call qword ptr {{\[}}[[T]] + 120]
void call_member(void *result, struct T *t, void *a, void *b) {
  if (t->manager)
    t->invoke(result, &t->function, t, a, b);
  else
    other(result, t, a, b);
  __asm__("");
}
