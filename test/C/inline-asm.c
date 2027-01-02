// Inline assembly against clang. One text pushes a register, which needs a function without red zone.
// RUN: clang -w -mno-red-zone %s -o %t.ref
// RUN: lamvil -w -fno-clang -verify %s -o %t.O0 && lamvil -w -fno-clang -verify -O2 %s -o %t.O2
// RUN: %t.ref > %t.expected; %t.O0 | diff %t.expected - && %t.O2 | diff %t.expected -
// RUN: lamvil -w -fno-clang -O1 -S %s -o - | grep 'call qword ptr .rip + "ops"+8.'
// RUN: lamvil -w -fno-clang -O2 -S %s -o - | grep 'call qword ptr .rip + "ops"+8.'
// RUN: not lamvil -w -fno-clang -c -DSIZE %s -o %t.o 2>&1 | grep "instruction 'movq'"
// RUN: not lamvil -w -fno-clang -c -DMASK %s -o %t.o 2>&1 | grep "instruction 'pmovmskb'"
// RUN: not lamvil -w -fno-clang -c -DFILE_SCOPE='".cfi_sections .x"' %s -o %t.o 2>&1 | grep "assembler outside of functions: directive '.cfi_sections'"
// RUN: not lamvil -w -fno-clang -c -DFILE_SCOPE='".weak main"' %s -o %t.o 2>&1 | grep "directive '.weak'"
// RUN: not lamvil -w -fno-clang -c -DFILE_SCOPE='"1: jmp 1f"' %s -o %t.o 2>&1 | grep "label '1f'"
// RUN: not lamvil -w -fno-clang -c -DFILE_SCOPE='"jmp .Lnone"' %s -o %t.o 2>&1 | grep "local symbol without a definition"
// RUN: not lamvil -w -fno-clang -c -DFILE_SCOPE='"main: ret"' %s -o %t.o 2>&1 | grep "second definition of 'main'"
// RUN: not lamvil -w -fno-clang -c -DFILE_SCOPE='".data; .p2align 2,1"' %s -o %t.o 2>&1 | grep "alignment"
// RUN: lamvil -w -fno-clang -emit-llvm -DFILE_SCOPE='".byte 1"' %s -o - | grep 'module asm ".byte 1"'
// RUN: echo 'double f(int *p, double d, unsigned char c, long e, long *q) { int i; asm volatile("" : "+r"(c), "+x"(d) : "r"(p) : "memory"); asm("" : "+a"(*q)); asm("" : "=r"(i) : "0"(e)); return c + d + i; }' | lamvil -fno-clang -O2 -emit-llvm -S -xc - -o %t.ll && clang -c %t.ll -o /dev/null
// An operand that is a constant after inlining. Each copy has its own.
// RUN: lamvil -w -fno-clang -O2 -emit-llvm -S -DCONSTANTS %s -o - | grep -o 'asm sideeffect "[#].*' | FileCheck %s
#ifdef CONSTANTS
struct Key {
  int a, b;
} key;
#define INLINE static inline __attribute__((always_inline))
INLINE void branch(struct Key *const k, const _Bool b) { asm volatile("# branch %c0 %c1" : : "i"(k), "n"(b)); }
INLINE void either(int *p, int n) {
  if (__builtin_constant_p(n))
    asm volatile("# constant %1, %0" : "+m"(*p) : "i"(n));
  else
    asm volatile("# register %1, %0" : "+m"(*p) : "ri"(n));
}
void constants(int *p, int n) {
  // CHECK: # branch %c0 %c1", "i,i"(ptr @key, i1 1)
  branch(&key, 1);
  // CHECK-NEXT: # branch %c0 %c1", "i,i"(ptr getelementptr (i8, ptr @key, i64 4), i1 0)
  branch((struct Key *)&key.b, 0);
  // CHECK-NEXT: # constant %1, %0", "i,r,~{memory}"(i32 9, ptr %{{[^,]*}})
  either(p, 9);
  // CHECK-NEXT: # register %1, %0", "r,r,~{memory}"(ptr %{{[^,]*}}, i32 %{{[^,]*}})
  either(p, n);
}
#else
#ifdef FILE_SCOPE
asm(FILE_SCOPE);
#endif
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
typedef unsigned long u64;
#define NOINLINE __attribute__((noinline))

// Fixed registers, ties by number and by register, variables in registers.
NOINLINE bool cpuid(void) { unsigned a, b, c, d; __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "0"(0), "2"(0)); return a > 0 && b; }
NOINLINE long write_(int fd, const void *p, size_t n) {
  long r; register long r10 __asm__("r10") = 0;
  __asm__ volatile("syscall" : "=a"(r) : "a"(1L), "D"((long)fd), "S"(p), "d"(n), "r"(r10) : "rcx", "%r11", "memory", "cc");
  return r;
}
NOINLINE u64 mul(u64 a, u64 b, u64 *hi) { u64 lo; __asm__("mulq %3" : "=a"(lo), "=d"(*hi) : "%0"(a), "rm"(b) : "cc"); return lo; }
// Prefixes, memory, names, flags, modifiers, alternatives of the syntax.
NOINLINE int xadd(int *p, int v) { __asm__ volatile("lock; xaddl %0,%1" : "+r"(v), "+m"(*p) : : "memory"); return v; }
NOINLINE bool cas(u64 *p, u64 o, u64 n) { bool ok; __asm__("lock cmpxchgq %[n], %[p]" : "=@cce"(ok), [p] "+m"(*p), "+a"(o) : [n] "r"(n)); return ok; }
NOINLINE unsigned short swap(unsigned short x) { __asm__("xchgb %b0,%h0" : "+Q"(x)); return x; }
NOINLINE unsigned char high(int x) { unsigned char r; __asm__("movb %h1, %0; {addb $1, %0|add %0, 1}" : "=r"(r) : "Q"(x)); return r; }
NOINLINE void copy(void *d, const void *s, size_t n) { __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory"); }
NOINLINE long address(long *p, long i) { long r; __asm__("leaq 8(%1,%2,8), %0; movq (%0), %0" : "=&r"(r) : "r"(p), "r"(i), "m"(*(long(*)[4])p)); return r; }
// Labels, comments, constants.
NOINLINE long loop(long n) { long s = 0; __asm__("1:\n\taddq %1, %0 # sum\n\tdecq %1\n\tjnz 1b\n" : "+r"(s), "+r"(n)); return s; }
NOINLINE int absolute(int x) { __asm__("testl %0,%0\n jns 2f\n negl %0\n2:" : "+r"(x)); return x; }
// An operand in memory with a segment, as mimalloc reads the slots of a thread: the address is an offset.
NOINLINE long thread(size_t at, long v) { long r; __asm__("movq %%fs:%1, %0" : "=r"(r) : "m"(*(long *)at)); __asm__("movq %1,%%fs:%0" : "=m"(*(long *)at) : "rn"(v)); return r; }
enum { shift = 2 };
// A constant has the sign that its width gives it, also if its type is unsigned, and is too large for "N" then.
NOINLINE long negative(long x) {
  long r, s = 0;
  __asm__("lea %c2(%1), %0" : "=r"(r) : "r"(x), "n"(0xfffff801u));
  __asm__("addq %1, %0; addq %2, %0" : "+r"(s) : "i"((unsigned char)200), "e"((unsigned short)65535));
  __asm__("shlq $8, %0; movb %1, %b0" : "+r"(s) : "Nd"((unsigned char)200));
  return r * 1000000 + s;
}
NOINLINE int constant(int x) { __asm__("addl %1, %0; shll %2, %0; subl $%c1+(1), %0" : "+r"(x) : "i"(sizeof(long) * 4), "ri"(shift)); return x; }
// A constant out of the range of a letter goes to a register: btq takes an immediate modulo 64.
#define BIT(constraint, n) ({ bool r; __asm__("btq %1, %2" : "=@ccc"(r) : constraint(n), "m"(bits[1])); r; })
NOINLINE int ranges(const u64 *bits) {
  return BIT("Jr", 63L) | BIT("Jr", 70L) << 1 | BIT("Kr", 127L) << 2 | BIT("rK", -128L) << 3 | BIT("rN", 256L) << 4 |
         BIT("Ir", -1L) << 5 | BIT("er", 64L) << 6 | BIT("Or", 128L) << 7 | BIT("Mr", 65L) << 8 | BIT("rI", 5L) << 9;
}
// An input that is smaller than the output it is tied to gets zeros above.
NOINLINE long tied(signed char x) { long r; __asm__("nop" : "=r"(r) : "0"(x)); return r; }
NOINLINE int tied_by_name(short x) { int r; __asm__("nop" : "=a"(r) : "a"(x)); return r; }
NOINLINE void fill(void) { volatile long l[40]; for (int i = 0; i < 40; ++i) l[i] = -1; }
NOINLINE long wide(void) { long r; __asm__("movabsq $0x123456789abcdef, %0" : "=r"(r)); return r; }
NOINLINE long nops(long x) { __asm__(".byte 0x90, 0x48; .byte 0x0f, 0xc8" : "+a"(x)); return x; }
// Vectors.
NOINLINE double root(double x, float *y) { double r; __asm__("sqrtsd %2, %0; mulss %1, %1" : "=x"(r), "+x"(*y) : "xm"(x)); return r; }
NOINLINE double magnitude(double x) { double t; __asm__("pcmpeqd %0, %0; psrlq $1, %0; andps %0, %1" : "=&x"(t), "+x"(x)); return x; }
NOINLINE long rounded(float x, double y) { long r, s; __asm__("cvtss2si %1, %0" : "=r"(r) : "x"(x)); __asm__("cvtsd2si %1, %0" : "=r"(s) : "xm"(y)); return r * 1000 + s; }
NOINLINE double named(double a, double b) {
  register double x __asm__("xmm9") = a, y __asm__("xmm11");
  __asm__("addsd %%xmm9, %1; movapd %1, %%xmm11" : "=x"(y), "+x"(b) : "x"(x));
  return y;
}
// All registers, with values that live across the text.
NOINLINE u64 clobbers(u64 a, u64 b, u64 c, u64 d, double e) {
  u64 f = a * 3, g = b * 5, h = c * 7, i = d * 9;
  for (int k = 0; k < 3; ++k) {
    __asm__ volatile("addq %1, %0; movq %0, %%rbx; movq %0, %%r12; movq %0, %%r13; movq %0, %%r14; movq %0, %%r15; movq %0, %%rsi; xorps %%xmm0, %%xmm0; pushq %0; popq %%r8"
                     : "+&r"(f) : "r"(g) : "rbx", "r12", "r13", "r14", "r15", "rsi", "r8", "xmm0", "cc", "cc");
    a += b ^ h, i += a;
  }
  return a + b * 3 + c * 5 + d * 7 + f + g + h + i + (u64)e;
}
NOINLINE long pushes(long x) {
  __asm__ volatile("movq %0, %%rbx; movq %0, %%r12; movq %0, %%r13; movq %0, %%r14; movq %0, %%r15; pushq %0; pushq %0; pushq %0; pushq %0; pushq %0; addq $40, %%rsp"
                   : "+r"(x) : : "rbx", "r12", "r13", "r14", "r15", "cc");
  return x;
}
// The loop makes it worth to have these in the registers that a function must not change.
NOINLINE long across(long a, long b, long c, long d) {
  long r = 0;
  for (int i = 0; i < 9; ++i)
    r = (((r ^ a) * 3 ^ b) * 3 ^ c) * 3 ^ pushes(i) ^ d;
  return r;
}
NOINLINE int many(int a, int b, int c, int d, int e, int f, int g, int h, int i, int j) {
  __asm__("addl %1,%0; addl %2,%0; addl %3,%0; addl %4,%0; addl %5,%0; addl %6,%0; addl %7,%0; addl %8,%0; addl %9,%0" : "+r"(a) : "r"(b), "r"(c), "r"(d), "r"(e), "r"(f), "r"(g), "r"(h), "r"(i), "r"(j));
  return a;
}
// Nothing but a barrier: the values are not known after it.
struct S { int a, b, c; };
// The input of a "+r" has a number behind the other inputs.
NOINLINE int hidden(int i, int j) { int c; __asm__("# %0 %1" : "+r"(c)); __asm__("addl %2, %0; addl %3, %1; incl %4" : "+r"(i), "+m"(j) : "r"(100)); return i * 1000 + j; }
NOINLINE int hidden_goto(int i, int j) { __asm__ goto("addl %2, %0; cmpl %1, %0; je %l3" : "+r"(i) : "r"(j) : : out); return i; out: return -i; }
// Values in registers of another kind or size, more outputs than results, and a condition.
NOINLINE long kinds(double d, short s, _Bool b, signed char c, long l, float *f) {
  int i, high; _Bool less; long wide; unsigned char low; float g = *f;
  __asm__("addq %1, %0; xorb $1, %b2" : "+r"(d), "+r"(l), "+q"(b));
  __asm__("addw $7, %0" : "+r"(s));
  __asm__("cltd" : "=a"(i), "=d"(high) : "0"((long)c));
  __asm__("cmpl %2, %1; movb %b1, %b3" : "=@ccl"(wide), "+r"(i), "+r"(high), "=q"(low), "=@ccl"(less));
  __asm__("addss %1, %0" : "+x"(g) : "x"(1.5f));
  *f = g;
  return (long)d + s * 3 + b * 11 + i * 13 + high * 17 + wide * 1000 + less * 2000 + low * 19;
}
typedef int V __attribute__((vector_size(16)));
NOINLINE V vectors(V a, V b, int *n) {
  int i; double d = 2.5; V c;
  __asm__("paddd %1, %0" : "+x"(a) : "x"(b));
  __asm__("movd %2, %0; movdqa %2, %1; paddd %2, %2" : "=r"(i), "=x"(c), "+x"(b));
  __asm__("addsd %1, %0" : "+x"(d) : "x"((double)i));
  __asm__("" : "+x"(a));
  *n = i * 100 + (int)d;
  return a * b - c;
}
// Variables are operands without a register.
struct Ops { long pad; int (*add)(int, int); int a[4]; } ops;
static int add(int a, int b) { return a + b; }
static int s = 5;
static __thread int local = 9;
NOINLINE int memory(int i, int j) {
  int r;
  ops = (struct Ops){1, add, {1, 2, 3, 4}};
  __asm__ volatile("call *%[f]" : "=a"(r), "+D"(i), "+S"(j) : [f] "m"(ops.add) : "rcx", "rdx", "r8", "r9", "r10", "r11", "memory", "cc");
  __asm__("addl %1, %0; addl %2, %0; addl $7, %3; addl %4, %0; addl %5, %0" : "+&r"(r) : "m"((&ops.a[3])[-1]), "m"(s), "m"(ops.a[1]), "m"(ops.a[j]), "m"(local) : "cc");
  return r * 100 + ops.a[1];
}
// Without a text, results are in registers that other values may have.
NOINLINE int empty(int *p, int i) { int a, s = i * 3; __asm__("" : "=a"(a) : "0"(p[0] + s)); __asm__("" : "=r"(*p) : "0"(p[1])); return a * 100 + s + p[0] + i; }
NOINLINE int hide(void) { struct S s = {1, 2, 3}; int x = 4, y[2] = {5, 6}; __asm__ volatile("" : "+m,m"(s), "+r,r"(x), "+m,r"(y)); __asm__ volatile("" : : "r,m"(s) : "memory"); return s.a + s.b + s.c + x + y[1]; }

// As a garbage collector, looks for registers of the callers above a variable.
NOINLINE int scan(long *p, long v) { for (int i = 0; i < 14; i++) if (p[i] == v) return 1; return 0; }
NOINLINE int roots(long inverted) { long top[2]; __asm__ volatile("" : : : "rbx", "r12", "r13", "r14", "r15"); return scan(top, ~inverted); }
#define IN_REGISTER(R) ({ long r; __asm__ volatile("movq %1, %%" R "; notq %1; movq %1, %%rdi; subq $128, %%rsp; call roots; addq $128, %%rsp; movslq %%eax, %0" \
  : "=&d"(r), "+S"(*(long[]){0x123456789abcdef1}) : : "rax", "rcx", "rdi", "r8", "r9", "r10", "r11", R, "memory"); r; })

// Output operands have their values at the labels, too. The numbers of labels count x twice.
NOINLINE int jumps(int x, int *p) {
  for (int i = 0; i != 3; ++i) {
    char array[i + 1];
    asm goto("incl %0; addl $2, %1; cmpl $5, %0; je %l4; jg %l[out]" : "+r"(x), "+m"(*p) : : "cc" : five, out);
    array[i] = x;
    __asm__ volatile("" : : "r"(array) : "memory");
  }
  return x;
five:
  return -x;
out:
  return x * 100;
}

#ifdef SIZE
void size(int x) { __asm__("movq %0, %%rax" : : "r"(x) : "rax"); }
#elif defined MASK
void mask(void) { __asm__("pmovmskb (%rax), %eax"); }
#endif

// Outside of braces, | and } are text.
int variants(int x) {
  asm("{addl $1, %0|add %0, 1%}}\n\taddl $2, %0 # a|b }\n\taddl ${100|200}, %0" : "+r"(x));
  return x;
}

// As call_on_stack() of the Linux kernel.
long read_twice(long v) {
  register long r asm("r11") = v;
  asm volatile("lea 1(%[in]), %[in]" : "+r"(r) : [in] "r"(r));
  return r;
}

// A class is in a register as an integer of its size, as pte_t of the Linux kernel.
typedef struct { struct { u64 bits; } entry; } Entry;
typedef struct { short x, y; } Point;
typedef union { unsigned char c; } Byte;
Entry exchange(Entry *p, Entry e) {
  asm volatile("xchgq %q0, %1" : "+r"(e), "+m"(*p));
  return e;
}
int classes(Point p, Point *out, Byte *last) {
  int x;
  asm("leal 1(%q1), %0" : "=r"(x) : "r"(p));
  asm("addl $0x20001, %0" : "=r"(*out) : "0"(p));
  asm("movb $7, %0" : "=q"(*last));
  return x;
}

int main(void) {
  printf("%d\n", cpuid());
  fflush(stdout);
  write_(1, "syscall\n", 8);
  u64 hi, lo = mul(0x123456789abcdefUL, 0xfedcba9876543210UL, &hi);
  int x = 5, old = xadd(&x, 7);
  u64 y = 9;
  int k1 = cas(&y, 8, 1), k2 = cas(&y, 9, 77);
  printf("%lx %lx %d %d %d %d %lu %x %x\n", hi, lo, old, x, k1, k2, y, swap(0x1234), high(0x5678));
  char buffer[20];
  copy(buffer, "hello, world", 13);
  long l[4] = {1, 2, 3, 4};
  printf("%s %ld\n", buffer, address(l, 1));
  float z = 1.5;
  printf("%g %ld\n", magnitude(-2.5), rounded(3.5f, -7.5));
  double r = root(2.25, &z);
  printf("%f\n", named(1.5, 2));
  printf("%ld %d %d %lx %lx %g %g\n", loop(100), absolute(-42), constant(3), wide(), nops(0x1122334455667788), r, z);
  fill();
  long low = tied(-1);
  fill();
  printf("%lx %x\n", low, tied_by_name(-2));
  u64 bits[8] = {1UL << 63, 1UL << 5, 1UL << 6 | 2, 1, 0, 1, 0};
  printf("%x\n", ranges(bits));
  int n;
  V v = vectors((V){1, 2, 3, 4}, (V){50, 60, 70, 80}, &n);
  printf("%d %d %d %d %d\n", v[0], v[1], v[2], v[3], n);
  float four = 4;
  printf("%ld %d %d %d\n", kinds(2.5, -3, 1, -7, 9, &four), hidden(3, 7), hidden_goto(4, 8), hidden_goto(4, 9));
  printf("%g\n", four);
  printf("%lx %ld %d %d\n", clobbers(1, 2, 3, 4, 5.5), across(1, 2, 3, 4), many(1, 2, 3, 4, 5, 6, 7, 8, 9, 10), hide());
  printf("%d %d\n", empty((int[]){3, 4}, 5), memory(4, 3));
  static __thread long slot = 11;
  const size_t at = (char *)&slot - (char *)__builtin_thread_pointer();
  const long before = thread(at, 12);
  printf("%ld %ld\n", before, slot);
  printf("%ld %ld\n", IN_REGISTER("rbx"), IN_REGISTER("r15"));
  printf("%ld %ld %d\n", negative(10000), read_twice(41), variants(5));
  const int after = jumps(1, &x), at_five = jumps(3, &x), above = jumps(5, &x);
  printf("%d %d %d %d\n", after, at_five, above, x);
  Entry entry = {{1UL << 40}}, old_entry = exchange(&entry, (Entry){{6}});
  Point p[2] = {{3, 4}, {0, 0}};
  Byte bytes[3] = {{1}, {2}, {3}};
  const int point = classes(p[0], &p[1], &bytes[1]);
  printf("%lx %lx %x %d %d %d %d %d\n", entry.entry.bits, old_entry.entry.bits, point, p[1].x, p[1].y, bytes[0].c, bytes[1].c, bytes[2].c);
}
#endif
