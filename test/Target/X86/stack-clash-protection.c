// -fstack-clash-protection: rsp moves by at most a page below the last place that was touched.
// RUN: lamvil -fno-clang -verify -O2 -fstack-clash-protection -c %s -o %t.o && llvm-objdump -d --no-show-raw-insn --no-addresses %t.o | FileCheck %s
// RUN: lamvil -fno-clang -verify -O0 -fstack-clash-protection -c %s -o %t.O0.o && llvm-objdump -d --no-show-raw-insn --no-addresses %t.O0.o | FileCheck %s --check-prefix=O0
// RUN: lamvil -fclang -O2 -fstack-clash-protection -c %s -o %t.bridge.o && llvm-objdump -d --no-show-raw-insn --no-addresses %t.bridge.o | FileCheck %s
// RUN: lamvil -fno-clang -O2 -fstack-clash-protection -fno-stack-clash-protection -c %s -o %t.none.o && llvm-objdump -d %t.none.o | FileCheck %s --check-prefix=NONE
// RUN: lamvil -fno-clang -O0 -fstack-clash-protection -DRUN %s -o %t.O0 && %t.O0
// RUN: lamvil -fno-clang -O2 -fstack-clash-protection -DRUN %s -o %t.O2 && %t.O2
// NONE-NOT: orq $0x0, (%rsp)

void use(void *);

// A call touches the stack below a smaller frame.
// CHECK-LABEL: <small>:
// CHECK-NOT:   orq
// O0-LABEL:    <small>:
// O0-NOT:      orq
void small(void) {
  char a[4000];
  use(a);
}

// CHECK-LABEL: <pages>:
// CHECK-NEXT:  subq $0x1000, %rsp
// CHECK-NEXT:  orq $0x0, (%rsp)
// CHECK-NEXT:  subq $0x1000, %rsp
// CHECK-NEXT:  orq $0x0, (%rsp)
// CHECK-NEXT:  subq $0x{{.*}}, %rsp
// O0-LABEL:    <pages>:
// O0:          leaq -0x2000(%rsp), %r10
// O0-NEXT:     subq $0x1000, %rsp
// O0-NEXT:     orq $0x0, (%rsp)
// O0-NEXT:     cmpq %r10, %rsp
// O0-NEXT:     jne
// O0-NEXT:     subq $0x{{.*}}, %rsp
void pages(void) {
  char a[9000];
  use(a);
}

// The probes are not where the flags and r10 may be live.
// CHECK-LABEL: <loop>:
// CHECK-NEXT:  pushq %rbx
// CHECK-NEXT:  leaq -0x18000(%rsp), %r10
// CHECK-NEXT:  subq $0x1000, %rsp
// CHECK-NEXT:  orq $0x0, (%rsp)
// CHECK-NEXT:  cmpq %r10, %rsp
// CHECK-NEXT:  jne
// CHECK-NEXT:  subq $0x{{.*}}, %rsp
int loop(int n) {
  if (n < 3)
    return n;
  char a[100000];
  use(a);
  return a[n];
}

// CHECK-LABEL: <variable>:
// CHECK:       cmpq %[[TO:r..]], %rsp
// CHECK-NEXT:  jb
// CHECK-NEXT:  orq $0x0, (%rsp)
// CHECK-NEXT:  subq $0x1000, %rsp
// CHECK-NEXT:  cmpq %[[TO]], %rsp
// CHECK-NEXT:  jae
// CHECK-NEXT:  movq %[[TO]], %rsp
// O0-LABEL:    <variable>:
// O0:          jb
// O0-NEXT:     orq $0x0, (%rsp)
// O0-NEXT:     subq $0x1000, %rsp
// O0:          jae
void variable(unsigned n) {
  char a[n];
  use(a);
}

// CHECK-LABEL: <aligned>:
// CHECK:       andq $-0x2000, %r10
// CHECK-NEXT:  cmpq %r10, %rsp
// CHECK:       movq %r10, %rsp
// O0-LABEL:    <aligned>:
// O0:          andq $-0x2000, %[[TO:r..]]
// O0-NEXT:     cmpq %[[TO]], %rsp
// O0:          movq %[[TO]], %rsp
void aligned(void) {
  _Alignas(8192) char a[10];
  use(a);
}

// The arguments on the stack of a function with an alloca belong to its frame.
struct Large {
  char a[5000];
};
void take(struct Large);
void argument(struct Large *p, unsigned n) {
  char a[n];
  use(a);
  take(*p);
}

#ifdef RUN
static int sum;
void use(void *p) { *(volatile char *)p = 1, sum += (unsigned long)p % 16; }
void take(struct Large x) { sum += x.a[4999] - 3; }
int main(void) {
  static struct Large large;
  large.a[4999] = 3;
  small(), pages(), loop(7), aligned(), argument(&large, 1), argument(&large, 20000);
  for (unsigned n = 1; n < 100000; n += 1111)
    variable(n);
  return sum;
}
#endif
