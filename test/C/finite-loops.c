// Loops without an effect may be taken to end if their condition is no constant (C11 6.8.5), and are deleted.
// RUN: lamvil -fno-clang -O2 -c %s -o %t.o && llvm-objdump -d --no-show-raw-insn --no-leading-addr %t.o | FileCheck %s
// RUN: lamvil -fno-clang -O2 -std=c99 -c %s -o %t.o && llvm-objdump -d --no-show-raw-insn --no-leading-addr %t.o | FileCheck %s --check-prefix=C99
// RUN: lamvil -fno-clang -O2 -x c++ -c %s -o %t.o && llvm-objdump -d --no-show-raw-insn --no-leading-addr %t.o | FileCheck %s
struct Node { struct Node *next; int value; };
extern volatile int flag;
extern int number;
#ifdef __cplusplus
extern "C" {
#endif

// CHECK-LABEL: <list>:
// CHECK-NEXT:    retq
// C99-LABEL:   <list>:
// C99:           jne
void list(struct Node *n) {
  while (n)
    n = n->next;
}

// CHECK-LABEL: <last>:
// CHECK-NEXT:    retq
void last(struct Node *n) {
  do
    n = n->next;
  while (n && n->value);
}

// CHECK-LABEL: <bucket>:
// CHECK-NEXT:    retq
void bucket(struct Node **b) {
  for (; !*b; ++b)
    ;
}

// These stay.
// CHECK-LABEL: <forever>:
// CHECK-NEXT:    jmp
void forever(void) {
  while (1)
    ;
}

// CHECK-LABEL: <address>:
// CHECK-NEXT:    jmp
void address(void) {
  while (&number)
    ;
}

// CHECK-LABEL: <wait>:
// CHECK:         j{{n?}}e
void wait(void) {
  while (flag)
    ;
}

// The loop inside does not make the one around it finite.
// CHECK-LABEL: <outer>:
// CHECK:         jmp
void outer(struct Node *n) {
  for (;;)
    while (n)
      n = n->next;
}

// No block for the body that is not there: one jump.
// CHECK-LABEL: <copy>:
// CHECK:         jne
// CHECK-NOT:     j{{[a-z]+}}
// CHECK:         retq
void copy(int *to, const int *from) {
  while ((*to++ = *from++))
    ;
}
#ifdef __cplusplus
}
#endif
