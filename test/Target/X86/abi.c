// Calls between code of lamvil and of clang, both ways.
// RUN: clang -w -O1 -c -DCALLEE %s -o %t.callee.o && clang -w -O1 -c %s -o %t.caller.o
// RUN: lamvil -w -O0 -c -DCALLEE %s -o %t.callee0.o -stats 2>&1 | FileCheck %s --implicit-check-not=direct:
// RUN: lamvil -w -O0 -c %s -o %t.caller0.o -stats 2>&1 | FileCheck %s --implicit-check-not=direct:
// RUN: lamvil -w -O1 -c -DCALLEE %s -o %t.callee1.o && lamvil -w -O1 -c %s -o %t.caller1.o
// RUN: clang %t.caller.o %t.callee.o -o %t.ref && %t.ref > %t.expected
// RUN: clang %t.caller0.o %t.callee.o -o %t.x && %t.x | diff %t.expected - && clang %t.caller.o %t.callee0.o -o %t.x && %t.x | diff %t.expected -
// RUN: clang %t.caller1.o %t.callee.o -o %t.x && %t.x | diff %t.expected - && clang %t.caller.o %t.callee1.o -o %t.x && %t.x | diff %t.expected -
// CHECK: stats
#include <stdarg.h>
#include <stdio.h>

typedef float V2 __attribute__((vector_size(8)));
typedef double V16 __attribute__((vector_size(16)));
typedef __int128 I128;
typedef struct { char c; } S1;
typedef struct { char c[3]; } S3;
typedef struct { char c[6]; } S6;
typedef struct { char c[13]; } S13;
typedef struct { int a; float b; } SIF;
typedef struct { float x, y, z; } F3;
typedef struct { double d; long l; } DL;
typedef struct { long l; double d; } LD;
typedef struct { V2 lo, hi; } VV;
typedef struct { char c[17]; } S17;
typedef struct { long a[40]; } Big;
typedef struct { long double x; } X;
typedef struct { } Empty;
typedef struct { int a, b; short c; } S12;
typedef union { long double x; char *p[2]; } XP;
typedef struct { int n; int rest[]; } Flexible;
typedef struct { char c; float none[0]; } Unaligned;
typedef struct { _Alignas(32) long a[4]; } A32;
typedef struct { _Alignas(64) int a[16]; } A64;
typedef struct __attribute__((packed)) { int a; char c; long b : 40; } Packed;

#ifndef CALLEE
#define DEFINE(T, NAME, PARAMS, ...) T NAME PARAMS;
#else
#define DEFINE(T, NAME, PARAMS, ...) T NAME PARAMS __VA_ARGS__
#endif
DEFINE(S1, s1, (S1 a, int k), { a.c += k; return a; })
DEFINE(S3, s3, (S3 a, int k), { a.c[2] += k; return a; })
DEFINE(S6, s6, (S6 a, int k), { a.c[5] += k; return a; })
DEFINE(S13, s13, (S13 a, S6 b), { a.c[12] += b.c[5]; return a; })
DEFINE(SIF, sif, (SIF a, float k), { a.a += k; a.b *= k; return a; })
DEFINE(F3, f3, (F3 a, F3 b), { a.x += b.x; a.y -= b.y; a.z *= b.z; return a; })
DEFINE(DL, dl, (DL a, LD b), { a.d += b.d; a.l += b.l; return a; })
DEFINE(LD, ld, (LD a, DL b), { a.d -= b.d; a.l -= b.l; return a; })
DEFINE(VV, vv, (VV a, V2 b), { a.lo[0] += b[1]; a.hi[1] -= b[0]; return a; })
DEFINE(S17, s17, (int k, S17 a), { a.c[16] += k; return a; })
DEFINE(Big, big, (Big a, char k, Big b), { for (int i = 0; i < 40; ++i) a.a[i] += k * b.a[i]; return a; })
DEFINE(X, x, (X a, long double b), { a.x *= b; return a; })
DEFINE(Empty, empty, (Empty a, int *p), { ++*p; return a; })
DEFINE(S12, s12, (S12 a, S12 b), { a.a += b.b; a.c -= b.c; return a; })
DEFINE(XP, xp, (XP a, int k), { a.p[0] += k; return a; })
DEFINE(Flexible, flexible, (Flexible a, int k), { a.n += k; return a; })
DEFINE(Unaligned, unaligned, (Unaligned a, int k), { a.c += k; return a; })
DEFINE(Packed, packed, (Packed a, int k), { a.b *= k; return a; })
DEFINE(I128, i128, (long a, I128 b, long c, long d, I128 e, long f), { return a + b * c - d + e * f; })
DEFINE(double, mixed, (double a, int b, float c, char d, double e, short f, double g, unsigned char h, double i, long j, double k, int l, double m, signed char n, double o, _Bool p, double q, float r),
       { return a + b * c + d * e + f * g + h * i + j * k + l * m + n * o + p * q + r; })
DEFINE(long, aligned, (int k, A32 a, int l, A64 b, long double c), {
  void *volatile p = &a, *volatile q = &b;
  return a.a[3] * k + b.a[15] * l + (long)c + 1000 * ((long)p % 32 + (long)q % 64);
})
DEFINE(V16, v16, (V16 a, V16 b), { return b; })
DEFINE(double, variadic, (int n, const char *kinds, ...), {
  va_list ap, copy;
  va_start(ap, kinds);
  va_copy(copy, ap);
  double s = va_arg(copy, int);
  va_end(copy);
  for (; *kinds; ++kinds)
    switch (*kinds) {
    case 'i': s = s * 2 + va_arg(ap, int); break;
    case 'd': s = s * 2 + va_arg(ap, double); break;
    case 'x': s = s * 2 + va_arg(ap, long double); break;
    case 'q': s = s * 2 + va_arg(ap, I128); break;
    case 'f': s = s * 2 + va_arg(ap, SIF).b; break;
    case 'l': s = s * 2 + va_arg(ap, LD).d; break;
    case 'a': s = s * 2 + va_arg(ap, A32).a[3]; break;
    case 'b': s = s * 2 + va_arg(ap, Big).a[39]; break;
    }
  va_end(ap);
  return s;
})
DEFINE(signed char, narrow, (signed char a, unsigned short b, _Bool c), { return a + b + c; })

#ifndef CALLEE
int main(void) {
  S1 a = s1((S1){5}, 300);
  S3 b = s3((S3){{1, 2, 3}}, 4);
  S6 b6 = s6((S6){{1, 2, 3, 4, 5, 6}}, 4);
  S13 b13 = s13((S13){{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13}}, b6);
  SIF c = sif((SIF){1, 2.5f}, 3);
  F3 d = f3((F3){1, 2, 3}, (F3){4, 5, 6});
  DL e = dl((DL){1.5, 2}, (LD){3, 4.5});
  LD f = ld((LD){1, 2.5}, (DL){3.5, 4});
  VV g = vv((VV){{1, 2}, {3, 4}}, (V2){5, 6});
  S17 h = s17(9, (S17){"0123456789abcdef"});
  Big i = {{1, 2, 3}}, j = {{4, 5, 6}};
  i.a[39] = 7, j.a[39] = 8;
  i = big(i, -3, j);
  X k = x((X){1.25L}, 3);
  int n = 0;
  empty((Empty){}, &n);
  S12 l = s12((S12){1, 2, 3}, (S12){4, 5, 6});
  V16 m = v16((V16){1, 2}, (V16){3, 4});
  I128 o = i128(1, (I128)3 << 70, 5, 6, (I128)7 << 65, -8);
  printf("%d %d %d %d %d\n", b6.c[0], b6.c[4], b6.c[5], b13.c[8], b13.c[12]);
  printf("%d %d %d %g %g %g %g\n", a.c, b.c[2], c.a, c.b, d.x, d.y, d.z);
  printf("%g %ld %ld %g %g %g %g %g\n", e.d, e.l, f.l, f.d, g.lo[0], g.lo[1], g.hi[0], g.hi[1]);
  printf("%d %ld %ld %Lg %d %d %d %g %g\n", h.c[16], i.a[0], i.a[39], k.x, n, l.a, l.c, m[0], m[1]);
  printf("%llx %llx\n", (long long)(o >> 64), (long long)o);
  printf("%g\n", mixed(1, 2, 3, -4, 5, -6, 7, 200, 9, 10, 11, 12, 13, -14, 15, 1, 17, 18));
  printf("%g\n", variadic(1, "idxqflbidddddddiiiiq", 1, 2.0, 3.0L, (I128)4, (SIF){5, 6}, (LD){7, 8}, j, 9, 1., 2., 3., 4.,
                          5., 6., 7., 1, 2, 3, 4, (I128)5));
  A32 aligned_32 = {{1, 2, 3, 4}};
  A64 aligned_64 = {.a[15] = 5};
  printf("%ld %g\n", aligned(6, aligned_32, 7, aligned_64, 8), variadic(1, "iaxa", 1, 2, aligned_32, 3.0L, aligned_32));
  // Allocas are above the arguments of calls.
  for (int i = 1; i < 4; ++i) {
    int before[i * 5], after[i];
    before[0] = before[i * 5 - 1] = after[0] = after[i - 1] = i;
    // The stack of clang is not aligned here.
    printf("%ld ", aligned(i, aligned_32, 2, aligned_64, 3) % 1000);
    printf("%d %d %d %d\n", before[0], before[i * 5 - 1], after[0], after[i - 1]);
  }
  printf("%d\n", narrow(-100, 65535, 7));
  char text[] = "text";
  XP p = xp((XP){.p = {text, text + 1}}, 2);
  printf("%s %s", p.p[0], p.p[1]);
  printf(" %d %d %d\n", flexible((Flexible){3}, 4).n, unaligned((Unaligned){5}, 6).c, (int)packed((Packed){1, 2, 3}, -7).b);
}
#endif
