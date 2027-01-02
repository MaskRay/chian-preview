// What inline assembly may read and write, and when it can be merged or deleted.
// RUN: lamvil -fno-clang -verify -O2 -S %s -o - | grep -v '^\s*[.]' | FileCheck %s
#define READ "movl %%gs:16, %0"
static inline int get(void) {
  int r;
  asm(READ : "=r"(r));
  return r;
}
// Without volatile, a text runs once for equal operands, in front of a loop, and not at all without a use.
// CHECK-LABEL: merged:
// CHECK:       gs:[16]
// CHECK-NOT:   gs:[16]
// CHECK-LABEL: unused:
// CHECK-NEXT:  ret
// CHECK-LABEL: repeated:
// CHECK:       gs:[16]
// CHECK:       gs:[16]
int merged(int *p, int n) {
  int sum = get();
  for (int i = 0; i < n; ++i)
    p[i] = get(), sum += get();
  return sum;
}
void unused(void) { get(); }
int repeated(void) {
  int a, b;
  asm volatile(READ : "=r"(a));
  asm volatile(READ : "=r"(b));
  return a + b;
}

// "memory" and basic asm access any memory, others only that of their operands.
// CHECK-LABEL: no_access:
// CHECK-NOT:   mov eax, dword
// CHECK:       nop
// CHECK-NEXT:  ret
// CHECK-LABEL: clobber:
// CHECK:       nop
// CHECK-NEXT:  mov eax, dword ptr [rdi]
// CHECK-LABEL: basic:
// CHECK:       nop
// CHECK-NEXT:  mov eax, dword ptr [rdi]
// CHECK-LABEL: operand:
// CHECK-NEXT:  mov dword ptr [rdi], 1
// CHECK-NEXT:  mov dword ptr [rsi], 2
// CHECK-NEXT:  add dword ptr [rdi], 2
// CHECK-NEXT:  mov eax, dword ptr [rdi]
int no_access(int *p) {
  *p = 1;
  asm volatile("nop" :);
  return *p;
}
int clobber(int *p) {
  *p = 1;
  asm volatile("nop" ::: "memory");
  return *p;
}
int basic(int *p) {
  *p = 1;
  asm("nop");
  return *p;
}
int operand(int *restrict p, int *restrict q) {
  *p = 1;
  *q = 2;
  asm("addl $2, %0" : "+m"(*p));
  return *p;
}
