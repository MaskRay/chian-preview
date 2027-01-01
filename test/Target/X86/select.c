// Instruction selection at -O2 against clang, with nothing left to LLVM's.
// RUN: clang -w -O2 %s -o %t.ref -lm && %t.ref > %t.expected
// RUN: lamvil -w -O2 -verify -stats %s -o %t.O2 -lm 2>&1 | FileCheck %s --implicit-check-not=select: && %t.O2 | diff %t.expected -
// CHECK: stats
// RUN: lamvil -w -O2 -c %s -o %t.o && llvm-objdump -d --no-print-imm-hex %t.o | FileCheck %s --check-prefix=ROTATE
// The same functions exported to LLVM.
// RUN: lamvil -w -O2 -codegen-limit=0 %s -o %t.export -lm && %t.export | diff %t.expected -
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#define N __attribute__((noinline))
typedef unsigned long u64;

// Vectors of 64 bits.
typedef float v2 __attribute__((vector_size(8))); typedef int i2 __attribute__((vector_size(8))); typedef short s4 __attribute__((vector_size(8)));
typedef long l1 __attribute__((vector_size(8)));
N float e0(v2 a) { return a[0]; } N float e1(v2 a) { return a[1]; } N v2 a0(v2 a, float x) { a[0] = x; return a; } N v2 a1(v2 a, float x) { a[1] = x; return a; }
N v2 make(float x, float y) { return (v2){x, y}; } N v2 zero(float x) { return (v2){x, 0}; } N v2 constant(void) { return (v2){3, 4}; } N l1 address(void) { return (l1){(long)constant}; }
N v2 select(int c, v2 a, v2 b) { return c ? a : b; } N void copy(v2 *p, v2 *q) { *p = *q; }
N int i0(i2 a) { return a[0]; } N int i1(i2 a) { return a[1]; } N i2 b0(i2 a, int x) { a[0] = x; return a; } N i2 b1(i2 a, int x) { a[1] = x; return a; }
N short s2(s4 a) { return a[2]; } N short s0(s4 a) { return a[0]; }
#define F2(v) do { v2 t = v; printf("%g %g\n", t[0], t[1]); } while (0)
#define I2(v) do { i2 t = v; printf("%d %d\n", t[0], t[1]); } while (0)
void vectors(void) {
  v2 a = {1, 2}, b = {5, 6}, c; i2 i = {7, -8}; s4 s = {1, 2, -3, 4};
  printf("%g %g\n", e0(a), e1(a)); F2(a0(a, 9)); F2(a1(a, 9)); F2(make(3, 4)); F2(zero(8)); F2(constant()); F2(select(0, a, b)); F2(select(1, a, b)); copy(&c, &b); F2(c);
  printf("%d %d %d %d %d\n", i0(i), i1(i), s2(s), s0(s), address()[0] == (long)constant); I2(b0(i, 3)); I2(b1(i, 3));
}

// Registers that va_start saves.
N double variadic(double d, int n, ...) { va_list ap; va_start(ap, n); for (int i = 0; i < n; i++) d = d * 3 + va_arg(ap, double) + va_arg(ap, int); va_end(ap); return d; }

// Names of library functions, and __builtin_constant_p after inlining.
void only_if_constant(void);
static inline int is_constant(int x) { return __builtin_constant_p(x); }
N double library(double d, float f, int x) { if (is_constant(x)) only_if_constant(); return floor(d) + floorf(f) + is_constant(3); }

// Rotations by constants and variables. The last is none.
N unsigned char rotate8(unsigned char v) { return v << 3 | v >> 5; }
N unsigned short rotate16(unsigned short v) { return (v & 0xff) << 8 | (v & 0xff00) >> 8; }
N unsigned long left(unsigned long v, int n) { return v << n | v >> (64 - n); }
N unsigned right(unsigned v, unsigned n) { return v >> (n & 31) | v << (-n & 31); }
N unsigned shifts(unsigned v, unsigned n) { return v >> (n & 31) | v << (31 - n & 31); }
// ROTATE-LABEL: <rotate8>:
// ROTATE: rolb $3
// ROTATE-LABEL: <rotate16>:
// ROTATE-NOT: and
// ROTATE: rolw $8
// ROTATE-LABEL: <left>:
// ROTATE: rolq %cl
// ROTATE-LABEL: <right>:
// ROTATE: rorl %cl
// ROTATE-LABEL: <shifts>:
// ROTATE-NOT: ro{{[lr]}}

// Masks that a shift of 32 bits or an extending load makes unnecessary.
N u64 crc(u64 a, signed char *p, u64 *t) { return t[((int)(a >> 24) ^ *p) & 0xff]; }
N unsigned half(u64 a, unsigned char *p) { return ((unsigned)(a >> 16) ^ (*p | 0x8000)) & 0xffff; } N unsigned either(u64 a, short *p) { return (unsigned short)(a >> 16 | *p); }
N unsigned top(u64 a) { return (a >> 20) & 0xfff; } N unsigned middle(u64 a) { return (a >> 20) & 0xff; }
// ROTATE-LABEL: <crc>:
// ROTATE: shrl $24
// ROTATE-NOT: movzbl %
// ROTATE-LABEL: <half>:
// ROTATE: shrl $16
// ROTATE-NOT: movzwl
// ROTATE-LABEL: <either>:
// ROTATE: movzwl (
// ROTATE: shrl $16
// ROTATE-NOT: movzwl
// ROTATE-LABEL: <top>:
// ROTATE: shrl $20
// ROTATE-NOT: and
// ROTATE-LABEL: <middle>:
// ROTATE: movzbl %

// The second result of a call or division, also with another width.
N int quotient(int a, int b) { return a / b * 100 + a % b; }
// One division, also if another block uses the results.
// ROTATE-LABEL: <parts>:
// ROTATE: idivl
// ROTATE-NOT: idivl
// ROTATE-LABEL: <sum_int>:
N int parts(int a, int b, int *p) { int q = a / b, r = a % b; if (*p > 2) *p = q * 100 + r; return *p; }
// Division by constants: multipliers of 31 to 33 and 63 to 65 bits, and powers of two.
#define QUOTIENTS(T) N T sum_##T(T x) { return x / 3 + x / 7 * 3 + x / 10 * 5 + x % 14 * 7 + x / 8 * 9 + x % 2 * 11 + x / 641 * 13 + x / (T)-7 * 15; }
typedef unsigned u32; QUOTIENTS(int) QUOTIENTS(u32) QUOTIENTS(long) QUOTIENTS(u64)
// Shifts of two registers by a constant.
// ROTATE-LABEL: <upper>:
// ROTATE-NEXT:  movq %rsi, %rax
// ROTATE-NEXT:  retq
N long upper(__int128 x) { return x >> 64; }
// ROTATE-LABEL: <nearer>:
// ROTATE-NOT:   %cl
// ROTATE:       shrdq $7,
// ROTATE:       sarq $7,
// ROTATE:       retq
N __int128 nearer(__int128 x) { return x >> 7; }
N int wide(__int128 a, long b) { return (int)(a >> 64) + (int)((a * b) >> 64); }

// Addresses without a base, and sizes of memset.
N long scaled(long x) { return x * 5 + 7; } N long shifted(long x) { return x * 8 - 3; } N long word(long i) { return ((long *)__builtin_thread_pointer())[i]; } N u64 largest(u64 x) { return x * 0x7fffffffffffffff; } N int choose(int c) { return c ? 12 : 4; } N int choose9(int c) { return c < 3 ? 1 : 10; }
struct Bytes { char c[45]; };
N void clear(short *p) { for (int i = 0; i < 52; i++) p[i] = 0; }
N void fill(struct Bytes *b, int c) { memset(b, c, 19); memset(b->c + 19, 0, 13); memset(b->c + 32, 0x5a, 13); }

// Float selects, compares with unordered operands.
N double least(double a, double b) { return a < b ? a : b; } N double most(double a, double b) { return a <= b ? b : a; } N float positive(float a) { return a > 0 ? a : 0; }
N int order(double a, double b) { return (a == b) + 2 * (a != b) + 4 * (a < b) + 8 * !(a < b) + 16 * (a >= b) + 32 * !(a == b) + 64 * __builtin_isunordered(a, b); }
N int branch(double a, double b) { if (a == b) return 1; if (a > b) return 2; return 3; }

// Narrow operations keep unknown upper bits, zero extension does not.
N unsigned narrow(unsigned char a, unsigned char b) { unsigned char c = a + b; return c / 3 + (unsigned char)(c << 1) + (unsigned char)~c; }
N int narrowSigned(short a, short b) { short c = a * b; return c >> 2 | (c < b); }
N long update(long *p, int n) { for (int i = 0; i < n; i++) { p[i] += i; p[i] <<= 1; p[i] ^= -1; --p[i]; } return p[0] - p[n - 1]; }

// Counters compared after the increment, extension through arithmetic, sqrt with errno.
N int sums(unsigned short *a, unsigned short *b, int *t) { int s = 0; for (int i = 0; i < 4; i++, a += 2, b += 2) s += t[a[0] - b[0]] + t[a[1] * 3 - b[1] - 7]; return s; }
N long extended(short a, int *p, unsigned char c) { return (long)(a * c - *p) + (long)(5 - c); }
N int counted(int *p, int *q) { int s = 0, i = 0; do s += p[i & 3], q[i] = s; while (i++ < 9); return s; } N unsigned down(unsigned n, int *p) { unsigned s = 0; for (unsigned i = n; i-- > 3;) s += p[i & 3] ^ s >> 1; return s; }
N int below(int *p, int from) { int s = 0; for (int i = from;; i++) { s += p[i & 3]; if (i >= 2147483647 - 1) break; } return s; }
N double root(double x) { return sqrt(x); } N float rootf(float x) { return sqrtf(x); }

// All registers have values that live through the join when 0 goes to the slot of `y`.
N double crowded(double *p, double *q, int n, int c) {
  double s = 0;
  for (int i = 0; i < n; ++i) {
    double a0 = p[i], a1 = p[i + 1], a2 = p[i + 2], a3 = p[i + 3], a4 = p[i + 4], a5 = p[i + 5], a6 = p[i + 6], a7 = p[i + 7], a8 = p[i + 8], a9 = p[i + 9], a10 = p[i + 10], a11 = p[i + 11], a12 = p[i + 12], a13 = p[i + 13], a14 = p[i + 14], a15 = p[i + 15], y = 0;
    if (i < c) y = q[i + 1];
    s += a13 / (a1 + a4 / (a2 - a14 / ((a3 * a0 + a15 + a12 - a7) * a10 * a8)) + y);
    q[i + 3] = a13 * a11 + a6; q[i + 4] = a5 * a9;
  }
  return s;
}

// Each part of a condition decides on its own, on both sides of an ||.
static _Bool isOneOf(int a) { return a == 36 || a == 42 || a == 88; }
// ROTATE-LABEL: <walk>:
// ROTATE-NOT:     set
// ROTATE:         ret
N int walk(const int *p) { int n = 0; while (isOneOf(*p)) p += p[1], n++; return n; }
// ROTATE-LABEL: <behind>:
// ROTATE-NOT:     neg
// ROTATE:         shlq $5,
// ROTATE-NOT:     neg
// ROTATE:         subq
// ROTATE-LABEL: <behind_one>:
// ROTATE-NOT:     neg
// ROTATE:         subq
N struct Bytes *behind(struct Bytes *p, unsigned n) { return (struct Bytes *)((char (*)[32])p - n); }
N char *behind_one(char *p, unsigned n) { return p - n; }
// The address is part of both instructions.
// ROTATE-LABEL: <after>:
// ROTATE-DAG:     cmpl %edx, (%rdi,%rsi,4)
// ROTATE-DAG:     leaq 4(%rdi,%rsi,4), %rax
N const int *after(const int *p, long i, int x) { const int *q = p + i; return *q < x ? q + 1 : p; }
// The order of std::atomic's functions is constant only after inlining.
// ROTATE-LABEL: <publish>:
// ROTATE-NOT:     {{xchg|mfence}}
// ROTATE:         movq %rsi, (%rdi)
// ROTATE-NEXT:    retq
// ROTATE-LABEL: <put>:
// ROTATE-NEXT:    xchgq %rsi, (%rdi)
// ROTATE-NEXT:    mfence
// ROTATE-NEXT:    retq
static inline void store_atomic(long *p, long x, int order) { __atomic_store_n(p, x, order); }
static inline void fence(int order) { __atomic_thread_fence(order); }
N void publish(long *p, long x) { fence(__ATOMIC_RELEASE); store_atomic(p, x, __ATOMIC_RELEASE); }
N void put(long *p, long x) { store_atomic(p, x, __ATOMIC_SEQ_CST); fence(__ATOMIC_SEQ_CST); }

// The upper bits of a narrow result are undefined, as gcc leaves them.
N unsigned wide_result(void) { return 0x10100; }
unsigned char (*volatile result8)(void) = (unsigned char (*)(void))wide_result; unsigned short (*volatile result16)(void) = (unsigned short (*)(void))wide_result;

int main(void) {
  __builtin_ia32_pause();
  unsigned narrow8 = result8(), narrow16 = result16(); printf("%u %u\n", narrow8, narrow16);
  const int row[] = {1, 5, 9}; printf("%d %d\n", *after(row, 1, 6), *after(row, 1, 5));
  long shared[2]; publish(shared, 3); put(shared + 1, 4); printf("%ld %ld\n", shared[0], shared[1]);
  const int list[] = {36, 2, 42, 3, 0, 88, 2, 37, 0}; printf("%d %d %d\n", walk(list), walk(list + 5), walk(list + 7));
  printf("%ld %ld\n", (char *)behind((void *)zero, 3) - (char *)zero, behind_one((char *)zero, 9) - (char *)zero);
  vectors(); printf("%g %g\n", variadic(0, 9, 1., 1, 2., 2, 3., 3, 4., 4, 5., 5, 6., 6, 7., 7, 8., 8, 9., 9), variadic(1, 0)); printf("%g\n", library(-1.5, 2.5, 7));
  int part = 1, part3 = 3; printf("%d %d\n", parts(-17, 5, &part), parts(-17, 5, &part3));
  printf("%d %d %d\n", quotient(-17, 5), quotient(100, 7), wide((__int128)5 << 64 | 3, 1l << 62)); printf("%ld %lx\n", upper((__int128)-5 << 64), (long)nearer((__int128)-5 << 64 | 3)); printf("%d\n", word(0) == (long)__builtin_thread_pointer()); printf("%lu %ld %ld %d %d %d %d\n", largest(3), scaled(3), shifted(3), choose(0), choose(1), choose9(2), choose9(3));
  for (int i = 0; i < 64; i += 7) for (int k = -1; k < 2; k++) { u64 x = (1ul << i) + k; printf("%d %d %u %lu %ld %ld\n", sum_int(x), sum_int(-x), sum_u32(x), sum_u64(x), sum_long(x), sum_long(-x)); }
  struct Bytes b; short zeros[52]; clear(zeros); printf("%d %d\n", zeros[0], zeros[51]); fill(&b, 0x81); unsigned h = 0; for (int i = 0; i < 45; i++) h = h * 31 + b.c[i]; printf("%u\n", h);
  double x[] = {1, 2, -0., 0, NAN}; for (int i = 0; i < 5; i++) for (int k = 0; k < 5; k++) printf("%g %g %g %d %d\n", least(x[i], x[k]), most(x[i], x[k]), positive(x[i] - x[k]), order(x[i], x[k]), branch(x[i], x[k]));
  printf("%u %d %d\n", narrow(200, 100), narrowSigned(300, 301), narrowSigned(-3, 7)); long l[] = {1, 2, 3, 4}; printf("%ld %ld\n", update(l, 4), l[2]);
  unsigned short a[] = {1, 2, 3, 4, 5, 6, 7, 65535}, d[] = {0, 9, 1, 8, 2, 7, 3, 2}; static int t[400000]; for (int i = 0; i < 400000; i++) t[i] = i * 7;
  int q[] = {-5, 3, 9, 1000000000}, o[10]; printf("%d %ld %d %d %u %d\n", sums(a, d, t + 100000), extended(-300, q, 255), counted(q, o), o[9], down(9, q), below(q, 2147483640));
  for (unsigned i = 1; i < 32; i += 6) printf("%x %x %lx %x %x\n", rotate8(i * 77), rotate16(i * 7777), left(0x123456789abcdef1, i), right(0x12345678, i - 1), shifts(0x12345678, i));
  signed char c[] = {-128, -1, 0, 127}; u64 w[256]; for (int i = 0; i < 256; i++) w[i] = i * 3;
  for (int i = 0; i < 4; i++) { u64 x = 0xfedcba9876543210ul >> i; short v = -30000 * i; printf("%lu %x %x %x %x\n", crc(x, c + i, w), half(x, (unsigned char *)c + i), either(x, &v), top(x), middle(x)); }
  double p[24], r[16]; for (int i = 0; i < 24; i++) p[i] = i % 7 + 1; for (int i = 0; i < 16; i++) r[i] = i; printf("%g\n", crowded(p, r, 6, 3)); for (int i = 0; i < 16; i++) printf("%g\n", r[i]);
  errno = 0; printf("%g %g %d", root(9), rootf(16), errno); printf(" %d", isnan(root(-1))); printf(" %d\n", errno == EDOM);
  return 0;
}
