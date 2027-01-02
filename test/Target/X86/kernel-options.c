// The options that the Linux kernel is compiled with.
// RUN: rm -rf %t && split-file %s %t && cd %t
// RUN: lamvil -fno-clang -fno-PIE -mcmodel=kernel -mno-sse -mno-sse2 -mno-mmx -mno-80387 -mno-fp-ret-in-387 -mno-red-zone -mstack-alignment=8 -mskip-rax-setup -fno-asynchronous-unwind-tables -fno-delete-null-pointer-checks -falign-functions=32 -falign-loops=1 -O2 -S a.c -o - | FileCheck a.c --implicit-check-not=.cfi --implicit-check-not=xmm
// RUN: lamvil -fno-clang -fno-PIE -mcmodel=kernel -mno-sse -mno-red-zone -mstack-alignment=8 -O0 -S a.c -o - | FileCheck a.c --check-prefix=O0 --implicit-check-not=xmm

// At most 16 stores for a memset and 8 loads and stores for a memcpy, half of that for size.
// RUN: lamvil -fno-clang -fno-PIE -mcmodel=kernel -mno-sse -O2 -S memory.c -o - | FileCheck memory.c --check-prefixes=CHECK,SPEED
// RUN: lamvil -fno-clang -fno-PIE -mcmodel=kernel -mno-sse -Os -S memory.c -o - | FileCheck memory.c --check-prefixes=CHECK,SIZE

// Addresses in the last 2 GB do not fit into an unsigned number of 32 bits.
// RUN: lamvil -fno-clang -fno-PIE -mcmodel=kernel -mno-sse -O2 -c a.c -o a.o && llvm-readelf -r a.o > a.rel && not grep "R_X86_64_32 " a.rel

// RUN: lamvil -fno-clang -fno-PIE -mcmodel=kernel -mno-sse -fno-jump-tables -O2 -S a.c -o a.s && not grep "jmp rax" a.s

// Thunks for indirect calls and returns. The program defines them.
// RUN: lamvil -fno-clang -verify -O0 -mretpoline-external-thunk -mfunction-return=thunk-extern -mindirect-branch-cs-prefix thunks.c -o O0 && ./O0
// RUN: lamvil -fno-clang -verify -O2 -mretpoline-external-thunk -mfunction-return=thunk-extern -mindirect-branch-cs-prefix thunks.c -o O2 && ./O2
// RUN: lamvil -fno-clang -O2 -mretpoline-external-thunk -mfunction-return=thunk-extern -mindirect-branch-cs-prefix -S thunks.c -o - | FileCheck thunks.c --implicit-check-not="call {{r|qword}}" --implicit-check-not="jmp {{r|qword}}"
// RUN: lamvil -fno-clang -O2 -mretpoline-external-thunk -mfunction-return=thunk-extern -mfunction-return=keep -S thunks.c -o - | FileCheck thunks.c --check-prefix=KEEP
// RUN: echo '__attribute__((function_return("keep"))) void f(void) {}' | not lamvil -fno-clang -fsyntax-only -xc - 2>&1 | grep "'function_return' is not supported"

// __fentry__ is called before the frame is there, and int3 follows each return and indirect jump.
// RUN: lamvil -fno-clang -verify -O0 -pg -mfentry -mharden-sls=all fentry.c -o fentry0 && ./fentry0
// RUN: lamvil -fno-clang -verify -O2 -pg -mfentry -mharden-sls=all fentry.c -o fentry2 && ./fentry2
// RUN: lamvil -fno-clang -O2 -fno-PIE -fcf-protection=branch -pg -mfentry -mharden-sls=all -S fentry.c -o - | FileCheck fentry.c --check-prefixes=CHECK,RET,JMP
// RUN: lamvil -fno-clang -O2 -fno-PIE -fcf-protection=branch -pg -mfentry -mharden-sls=return -S fentry.c -o - | FileCheck fentry.c --check-prefixes=CHECK,RET,NOJMP
// RUN: lamvil -fno-clang -O2 -fno-PIE -fcf-protection=branch -pg -mfentry -mharden-sls=indirect-jmp -S fentry.c -o - | FileCheck fentry.c --check-prefixes=CHECK,NORET,JMP
// RUN: lamvil -fno-clang -O2 -mfentry -S fentry.c -o fentry.s && not grep int3 fentry.s && not grep "call.*__fentry__" fentry.s
// RUN: not lamvil -fno-clang -pg -c fentry.c 2>&1 | grep "pg without -mfentry is not supported"

// Nops in front of functions, and their addresses for each section.
// RUN: lamvil -fno-clang -verify -O2 -fno-PIE -no-pie -falign-functions=16 -fpatchable-function-entry=16,16 entry.c -o entry && ./entry
// RUN: lamvil -fno-clang -O2 -fpatchable-function-entry=16,16 -c entry.c -o entry.o && llvm-readelf -S entry.o | grep -A8 -E " \.text|\.init" | grep -E " \.text|\.init|patchable" | FileCheck entry.c
// RUN: not lamvil -fno-clang -fpatchable-function-entry=5,2 -c entry.c 2>&1 | grep "function-entry=5,2 is not supported"
// RUN: not lamvil -fno-clang -fpatchable-function-entry=2,2x -c entry.c 2>&1 | grep "function-entry=2,2x is not supported"
// RUN: not lamvil -fno-clang -fpatchable-function-entry=16,16 -S entry.c -o - 2>&1 | grep "function-entry= with -S"

// What needs the registers or the alignment goes to clang.
// RUN: seq 4 | xargs -I{} sh -c 'lamvil -fno-clang -mno-sse -mno-80387 -O0 -DN={} -c b.c; lamvil -fno-clang -mno-sse -mno-80387 -O2 -DN={} -c b.c; true' 2>&1 | FileCheck b.c
// RUN: printf "%%s\\n" -mno-sse2 -mcmodel=kernel -mno-fp-ret-in-387 | xargs -I{} sh -c "lamvil -fno-clang {} -c a.c; true" 2>&1 | FileCheck a.c --check-prefix=ERR
//--- fentry.c
// The registers with arguments must survive.
volatile int calls;
__asm__(".text\n__fentry__: incl calls(%rip)\nret");
#define NOINLINE __attribute__((noinline))
// CHECK-LABEL: sum:
// CHECK:       endbr64
// CHECK-NEXT:  call "__fentry__"
// RET:         ret
// RET-NEXT:    int3
// NORET:       ret
// NORET-NOT:   int3
// CHECK:       .cfi_endproc
NOINLINE int sum(int a, int b, int c, int d, int e, int f, int g) { return a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * f + 7 * g; }
struct Ops { int (*f)(int); } *ops;
// CHECK-LABEL: through_pointer:
// CHECK:       call "__fentry__"
// JMP:         jmp {{rax|qword}}
// JMP-NEXT:    int3
// NOJMP:       jmp {{rax|qword}}
// NOJMP-NOT:   int3
// CHECK:       .cfi_endproc
NOINLINE int through_pointer(int x) { return ops->f(x); }
// CHECK-LABEL: table:
// CHECK:       jmp r
// JMP-NEXT:    int3
// CHECK-NEXT:  .LBB
NOINLINE int table(int x, int (*p)(int)) {
  switch (x) {
  case 0: return p(5);
  case 1: return p(7) + 1;
  case 2: return p(1) * 3;
  case 3: return p(8) - 2;
  case 4: return p(4) ^ 9;
  default: return 0;
  }
}
// The attribute holds for redeclarations.
int not_traced(int);
__attribute__((no_instrument_function)) int not_traced(int);
// CHECK-LABEL: not_traced:
// CHECK-NOT:   __fentry__
// CHECK:       .cfi_endproc
NOINLINE int not_traced(int x) { return x + 1; }
int main(void) {
  struct Ops o = {not_traced};
  ops = &o;
  if (calls != 1 || sum(1, 2, 3, 4, 5, 6, 7) != 140 || calls != 2)
    return 1;
  return through_pointer(4) != 5 || calls != 3 || table(2, not_traced) != 6 || calls != 4;
}

//--- memory.c
// CHECK-LABEL: set128:
// SPEED-COUNT-16: mov qword ptr [rdi{{.*}}], rax
// SPEED-NOT:      call
// SIZE:           memset
// CHECK-LABEL: set60:
// CHECK-COUNT-7: mov qword ptr [rdi{{.*}}], rax
// CHECK-NEXT:    mov dword ptr [rdi + 56], eax
// CHECK-LABEL: set136:
// CHECK:       memset
// CHECK-LABEL: copy64:
// SPEED-NOT:   memcpy
// SIZE:        memcpy
// CHECK-LABEL: copy32:
// CHECK-NOT:   memcpy
// CHECK-LABEL: copy72:
// CHECK:       memcpy
void set128(void *p) { __builtin_memset(p, 0, 128); }
void set60(void *p) { __builtin_memset(p, 0, 60); }
void set136(void *p) { __builtin_memset(p, 0, 136); }
void copy64(void *p, void *q) { __builtin_memcpy(p, q, 64); }
void copy32(void *p, void *q) { __builtin_memcpy(p, q, 32); }
void copy72(void *p, void *q) { __builtin_memcpy(p, q, 72); }

//--- a.c
// ERR:      -mno-sse2 is not supported
// ERR-NEXT: -mcmodel=kernel is not supported
// ERR-NEXT: -mno-fp-ret-in-387 is not supported
#ifdef __SSE2__
#error
#endif
struct S { long a[5]; };
int v;
void use(void *);

// CHECK:      .p2align 5
// CHECK:      copy:
// CHECK-COUNT-5: mov qword ptr [rdi
void copy(struct S *p, struct S *q) { *p = *q; }

// CHECK:      clear:
// CHECK-COUNT-5: mov qword ptr [rdi{{.*}}], rax
void clear(struct S *p) { __builtin_memset(p, 0, sizeof *p); }

// CHECK:      count:
// CHECK:      je
// CHECK-NEXT: .LBB{{.*}}:
// CHECK-NEXT: inc
int count(struct S *p, long n) {
  int i = 0;
  for (; n; n = p->a[n])
    i++;
  return i;
}

// The stores are merged into one of 32 bytes.
// CHECK:      merged:
// CHECK-COUNT-4: mov qword ptr [rdi{{.*}}], rax
// CHECK-NEXT: ret
void merged(struct S *p) { p->a[0] = 0, p->a[1] = 0, p->a[2] = 0, p->a[3] = 0; }

// The address is an immediate operand only with a sign.
// CHECK:      address:
// CHECK:      lea rax, [rip + "v"]
void *address(void) { return &v; }

// The check stays.
// CHECK:      null:
// CHECK:      test rdi, rdi
int null(int *p) {
  v = *p;
  return p != 0;
}

// CHECK:      leaf:
// CHECK-NEXT: push rax
int leaf(int i) {
  volatile int a = i;
  return a;
}

// The stack pointer is aligned for 16, but not for 8.
// CHECK:      aligned16:
// CHECK:      and rsp, -16
// O0:         aligned16:
// O0:         and rsp, -16
void aligned16(void) {
  __attribute__((aligned(16))) char c[16];
  use(c);
}
// CHECK:      aligned8:
// CHECK-NEXT: sub rsp, 16
// CHECK-NOT:  and rsp
// CHECK:      ret
void aligned8(void) {
  long a, b;
  use(&a);
  use(&b);
}

// The stack of the kernel is small. Operands are in registers, except for the third output and those behind it, whose
// place the statements share.
// CHECK:      operands:
// CHECK-NOT:  sub rsp
// CHECK:      add eax, ecx
// CHECK:      ret
int operands(int a, int b) {
  asm volatile("addl %1, %0" : "+r"(a) : "r"(b));
  use(0);
  return a;
}
// CHECK:      outputs:
// CHECK:      sub rsp, {{[0-9][0-9]$}}
// CHECK-NOT:  and rsp
// CHECK:      ret
int outputs(int *p) {
  asm volatile("cpuid" : "=a"(p[0]), "=b"(p[1]), "=c"(p[2]), "=d"(p[3]) : "a"(0));
  use(0);
  asm volatile("cpuid" : "=a"(p[4]), "=b"(p[5]), "=c"(p[6]), "=d"(p[7]) : "a"(1));
  return p[0];
}

// CHECK:      variadic:
// CHECK-NOT:  test al, al
// CHECK:      ret
int variadic(int n, ...) {
  __builtin_va_list l;
  __builtin_va_start(l, n);
  int r = __builtin_va_arg(l, int);
  __builtin_va_end(l);
  return r;
}

// The table has numbers with a sign.
// CHECK:      table:
// CHECK:      movsxd rax, dword ptr [4*rax + {{.*}}]
// CHECK-NEXT: jmp rax
int table(int i) {
  switch (i) {
  case 0: use(&v); return 4;
  case 1: return v;
  case 2: use(0); return v + 2;
  case 3: v = 3; return 1;
  case 4: use(&i); return 9;
  case 5: v = i; return 7;
  }
  return 0;
}

// CHECK:      .rodata,"a"
// CHECK:      pointer:
int *const pointer = &v;
//--- b.c
// CHECK-COUNT-2: -mno-sse with floating-point or vector values is not supported
// CHECK-COUNT-2: -mno-sse with floating-point or vector values is not supported
// CHECK-COUNT-2: -mno-sse with floating-point or vector values is not supported
// CHECK-COUNT-2: -mno-80387 with long double is not supported
#if N == 1
double f(double x) { return x + 1; }
#elif N == 2
int f(float *p) { return *p > 0; }
#elif N == 3
typedef int V __attribute__((vector_size(16)));
void g(V);
void f(V *p) { g(*p); }
#else
void f(long double *p) { *p += 1; }
#endif
//--- thunks.c
#define THUNK(r) __asm__(".globl __x86_indirect_thunk_" #r "; __x86_indirect_thunk_" #r ": incl calls(%rip); jmpq *%" #r);
THUNK(rax) THUNK(rcx) THUNK(rdx) THUNK(rbx) THUNK(rsi) THUNK(rdi) THUNK(rbp) THUNK(r8)
THUNK(r9) THUNK(r10) THUNK(r11) THUNK(r12) THUNK(r13) THUNK(r14) THUNK(r15)
__asm__(".globl __x86_return_thunk; __x86_return_thunk: incl returns(%rip); ret");
int calls, returns;
struct Ops { long pad; int (*op)(int); };
__attribute__((noinline)) int inc(int i) { return i + 1; }
// CHECK:      member:
// CHECK:      mov [[R:r[a-d]x|r[ds]i]], qword ptr [rdi + 8]
// CHECK:      call "__x86_indirect_thunk_[[R]]"
// CHECK:      cs jmp "__x86_return_thunk"
// KEEP:       member:
// KEEP:       ret
__attribute__((noinline)) int member(struct Ops *o) { return o->op(3) + 1; }
// CHECK:      tail:
// CHECK:      jmp "__x86_indirect_thunk_r
__attribute__((noinline)) int tail(int (*f)(int), int i) { return f(i); }
// A register with the prefix rex: the call gets a byte more.
// CHECK:      high:
// CHECK:      cs call "__x86_indirect_thunk_r1{{[01]}}"
__attribute__((noinline)) long high(long (*f)(long, ...), long a) { return f(a, 2L, 3L, 4L, 5L, 6L) + 1; }
__attribute__((noinline)) long last(long a, long b, long c, long d, long e, long f) { return a + f; }
// A switch without a jump table.
__attribute__((noinline)) int table(int i) {
  switch (i) {
  case 0: return inc(7);
  case 1: return inc(1) * 5;
  case 2: return inc(3) * 9;
  case 3: return inc(i) - 70;
  case 4: return i * i;
  }
  return 0;
}
int main(void) {
  struct Ops o = {0, inc};
  const int sum = member(&o) + tail(inc, 4) + high((long (*)(long, ...))last, 10) + table(2);
  return !(sum == 5 + 5 + 17 + 36 && calls == 3 && returns >= 6);
}
//--- entry.c
// CHECK:      .init.text
// CHECK-NEXT: [[#%u,N:]]] __patchable_function_entries PROGBITS {{.*}} 000008 00 WAL
// CHECK:      .text
// CHECK-NEXT: __patchable_function_entries PROGBITS {{.*}} 000010 00 WAL
extern unsigned char *__start___patchable_function_entries[], *__stop___patchable_function_entries[];
__attribute__((section(".init.text"), noinline)) int init(void) { return 1; }
__attribute__((noinline)) int first(void) { return 2; }
int main(void) {
  // Those of this file are behind others, if the C library has any.
  unsigned char **p = __stop___patchable_function_entries;
  int found = 0;
  for (; p-- != __start___patchable_function_entries;) {
    for (int i = 0; i < 16; i++)
      if ((*p)[i] != 0x90)
        return 1;
    found += *p + 16 == (unsigned char *)init || *p + 16 == (unsigned char *)first || *p + 16 == (unsigned char *)main;
  }
  return found + (unsigned long)first % 16 + init() + first() - 6;
}
