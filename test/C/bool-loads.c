// A bool in memory is 0 or 1 at -O2 and needs no mask.
// RUN: lamvil -fno-clang -verify -O2 -c %s -o %t.o && llvm-objdump -d --no-show-raw-insn %t.o | FileCheck %s
// RUN: lamvil -fno-clang -verify -O2 --target=arm64-apple-macosx15 -c %s -o %t.arm64.o
// RUN: %if aarch64-objdump %{ %aarch64-objdump --macho -d --no-show-raw-insn %t.arm64.o | FileCheck %s --check-prefix=ARM64 %}
struct S {
  _Bool a, b;
  int n;
};
void f(void);
// CHECK-LABEL: <equal>:
// CHECK:         movzbl (%rdi), %ecx
// CHECK-NEXT:    cmpb 0x1(%rdi), %cl
// CHECK-NEXT:    sete %al
// ARM64-LABEL: _equal:
// ARM64-DAG:     ldrb w[[#]], [x0]
// ARM64-DAG:     ldrb w[[#]], [x0, #0x1]
// ARM64-NEXT:    cmp
_Bool equal(struct S *s) { return s->a == s->b; }
// CHECK-LABEL: <widen>:
// CHECK-NEXT:    movzbl (%rdi), %eax
// CHECK-NEXT:    addl 0x4(%rdi), %eax
// CHECK-NEXT:    retq
// ARM64-LABEL: _widen:
// ARM64-NOT:     and
// ARM64:         ret
int widen(struct S *s) { return s->a + s->n; }
// CHECK-LABEL: <copy>:
// CHECK-NEXT:    movzbl 0x1(%rdi), %eax
// CHECK-NEXT:    retq
// ARM64-LABEL: _copy:
// ARM64-NEXT:    ldrb w0, [x0, #0x1]
// ARM64-NEXT:    ret
_Bool copy(struct S *s) { return s->b; }
// CHECK-LABEL: <branch>:
// CHECK-NEXT:    testb $0x1, (%rdi)
// CHECK-NEXT:    jne
void branch(struct S *s) {
  if (s->a)
    f();
}
// The other half of the register is not part of the bool.
// ARM64-LABEL: _known:
// ARM64:         bl
// ARM64:         csel
// ARM64-NEXT:    and w[[#]], w[[#]], #0x1
struct Known {
  _Bool value, is_known;
};
struct Known get(int n);
_Bool known(int n) {
  static const _Bool no = 0;
  if (n > 5)
    return 1;
  struct Known k = get(n);
  return *(k.is_known ? &k.value : &no);
}
// The copy of the byte is no bool if `c` is set.
// CHECK-LABEL: <either>:
// CHECK-NEXT:    movzbl (%rsi), %esi
// CHECK-NEXT:    andb $0x1, %sil
// CHECK-NEXT:    orb %sil, %dil
// ARM64-LABEL: _either:
// ARM64-NEXT:    ldrb w[[B:[0-9]+]], [x1]
// ARM64-NEXT:    and w[[B]], w[[B]], #0x1
// ARM64-NEXT:    orr w0, w0, w[[B]]
union U {
  _Bool b;
  unsigned char n;
};
int either(_Bool c, union U *p) {
  union U u = *p;
  return c || u.b;
}
// A comparison is 0 or 1 in any case.
// CHECK-LABEL: <compare>:
// CHECK-NOT:     and
// CHECK:         retq
// ARM64-LABEL: _compare:
// ARM64-NOT:     and
// ARM64:         ret
int compare(_Bool c, int *p) { return c || *p < 5; }
