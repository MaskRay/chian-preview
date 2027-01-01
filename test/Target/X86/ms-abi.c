// Calls of functions with the attribute ms_abi, between code of clang and of lamvil.
// RUN: rm -rf %t && mkdir %t && cd %t
// RUN: clang -w -O1 -DSUM -c %s -o sum.o && clang -w -O1 -DCALLEES -c %s -o callees.o && clang -w -O1 -DCALLERS -c %s -o callers.o
// RUN: clang sum.o callees.o callers.o -o ref && ./ref > expected
// RUN: lamvil -w -fno-clang -verify -DCALLEES -c %s -o a.o && clang sum.o a.o callers.o -o O0.a && ./O0.a | diff expected -
// RUN: lamvil -w -fno-clang -verify -DCALLERS -c %s -o b.o && clang sum.o callees.o b.o -o O0.b && ./O0.b | diff expected -
// RUN: lamvil -w -fno-clang -verify -O2 -DCALLEES -c %s -o a.o && clang sum.o a.o callers.o -o O2.a && ./O2.a | diff expected -
// RUN: lamvil -w -fno-clang -verify -O2 -DCALLERS -c %s -o b.o && clang sum.o callees.o b.o -o O2.b && ./O2.b | diff expected -
// RUN: lamvil -w -fno-clang -mno-sse -O2 -DNO_SSE -S %s -o - | FileCheck %s
#define MS __attribute__((ms_abi))
#ifdef NO_SSE
// As the kernel calls UEFI.
// CHECK:      call:
// CHECK:      sub rsp, [[#]]
// CHECK:      mov qword ptr [rsp + 32], 5
// CHECK-NOT:  al,
// CHECK:      call
long call(long(MS *service)(long, ...), long x) { return 1 + service(x, 2L, 3L, 4L, 5L); }
// CHECK:      leaf:
// CHECK-NOT:  rsi
// CHECK:      lea rax, [rcx + rdx]
// CHECK-NEXT: ret
long MS leaf(long a, long b) { return a + b; }
// CHECK:      calls:
// CHECK-DAG:  rdi
// CHECK-DAG:  rsi
// CHECK:      call "other"
long other(void);
long MS calls(void) { return other() + 1; }
#else
#include <stdio.h>
double MS mixed(int a, double b, char c, float d, double e, short f, void *g, float h);
double MS sum(int n, ...);
long MS keeps(long a);
void other(void);
#ifdef SUM
double MS sum(int n, ...) {
  __builtin_ms_va_list l;
  __builtin_ms_va_start(l, n);
  double r = 0;
  for (int i = 1; i <= n; ++i)
    r += i * (i & 1 ? __builtin_va_arg(l, double) : __builtin_va_arg(l, int));
  __builtin_ms_va_end(l);
  return r;
}
#elif defined CALLEES
double MS mixed(int a, double b, char c, float d, double e, short f, void *g, float h) { return a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * f + 7 * *(int *)g + 8 * h; }
// Changes what a function of the default convention may change.
long MS keeps(long a) { other(); return a + 1; }
#else
__attribute__((noinline)) void other(void) {
  __asm__ volatile("mov $-1, %%rsi; mov %%rsi, %%rdi; movq %%rsi, %%xmm6; movaps %%xmm6, %%xmm7; movaps %%xmm6, %%xmm10; movaps %%xmm6, %%xmm15" : : : "rsi", "rdi", "xmm6", "xmm7", "xmm10", "xmm15");
}
int main(void) {
  int i = 11;
  printf("%g\n", mixed(1, 2.5, -3, 4.5f, 5.5, -6, &i, 7.5f));
  printf("%g\n", sum(6, 1.5, 2, 3.5f, -4, 5.5, 6));
  double low[2];
  long r, si, di;
  // All of the registers, also their upper halves.
  __asm__("movaps %[x], %%xmm6; movaps %[x], %%xmm7; movaps %[x], %%xmm10; movaps %[x], %%xmm15; mov $77, %%esi; mov $88, %%edi;"
          "sub $160, %%rsp; call *%[f]; add $160, %%rsp;"
          "addpd %%xmm7, %%xmm6; addpd %%xmm10, %%xmm6; addpd %%xmm15, %%xmm6; movups %%xmm6, %[low]; mov %%rsi, %[si]; mov %%rdi, %[di]"
          : "=a"(r), [low] "=m"(*(double(*)[2])low), [si] "=b"(si), [di] "=r"(di)
          : [f] "r"(keeps), "c"(41L), [x] "x"((double __attribute__((vector_size(16)))){1.5, 2.5})
          : "rdx", "rsi", "rdi", "r8", "r9", "r10", "r11", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7", "xmm10", "xmm15", "memory", "cc");
  printf("%ld %g %g %ld %ld\n", r, low[0], low[1], si, di);
}
#endif
#endif
