// Arguments, results and va_arg, against clang.
// RUN: clang -w %s -o %t.ref -lm
// RUN: lamvil -w -fno-clang -verify %s -o %t.O0 -lm && lamvil -w -fno-clang -verify -O2 %s -o %t.O2 -lm
// RUN: %t.ref > %t.expected; %t.O0 | diff %t.expected - && %t.O2 | diff %t.expected -
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
typedef struct { char c; } S1; typedef struct { short a; char b; } S3; typedef struct { int a, b, c; } S12; typedef struct { double d; int i; } Sdi;
typedef struct { float x, y, z; } Sf3; typedef struct { long a, b, c; } S24; typedef struct { long double l; } Sl; typedef struct { char c[7]; } S7; typedef struct { } E; typedef struct { float f; int i; double d; } Sfid; typedef union { int i; float f; } Ufi; typedef struct { __int128 v; } S16;
S1 f1(S1 a) { a.c++; return a; } S3 f3(S3 a) { a.a += a.b; return a; } S12 f12(S12 a) { a.c = a.a + a.b; return a; } Sdi fdi(Sdi a) { a.d += a.i; return a; }
Sf3 ff3(Sf3 a) { a.z = a.x + a.y; return a; } S24 f24(S24 a, int k) { a.c = a.a + a.b + k; return a; } Sl fl(Sl a) { a.l *= 2; return a; } S7 f7(S7 a) { a.c[6] = a.c[0]; return a; }
Sfid ffid(Sfid a) { a.d = a.f + a.i; return a; } Ufi fu(Ufi a) { a.i++; return a; } S16 f16(int x, S16 a) { a.v += x; return a; }
long many(int a, S12 b, Sdi c, S24 d, S12 e, S12 f, float g, long double h, char i, S3 j, E k, __int128 l) { return a + b.a + c.d + d.b + e.c + f.b + g + h + i + j.a + (long)l; }
long va(int n, ...) { va_list ap, aq; va_start(ap, n); long s = 0; va_copy(aq, ap); for (int i = 0; i < n; i++) { s = s * 3 + va_arg(ap, int); s += va_arg(ap, double); S12 x = va_arg(ap, S12); s += x.c; s += va_arg(ap, long double); Sdi y = va_arg(ap, Sdi); s += y.d + y.i; s += va_arg(ap, S24).b; s += va_arg(ap, __int128); s += va_arg(ap, Sf3).z; s += *va_arg(ap, char *); s += va_arg(ap, S7).c[6]; } s += va_arg(aq, int); va_end(ap); va_end(aq); return s; }
int kr(a, b, c) char a; float b; short c; { return a + b * 2 + c; }
int noproto();
// After an old-style definition a pointer to the function fits all parameters, but calls still convert to the prototype.
int order(long *, float);
int order(a, b) long *a; float b; { return *a + b; }
int apply(int (*f)(const void *, double), long n) { return f == (void *)order ? n : 0; }
int main(void) {
  S1 a = {'a'}; a = f1(a); S3 b = f3((S3){5, 6}); S12 c = f12((S12){1, 2, 3}); Sdi d = fdi((Sdi){1.5, 3}); Sf3 e = ff3((Sf3){1, 2, 9}); S24 f = f24((S24){1, 2, 3}, 4); Sl g = fl((Sl){1.25L}); S7 h = f7((S7){"abcdef"});
  Sfid i = ffid((Sfid){1.5f, 2}); Ufi j = fu((Ufi){41}); S16 k = f16(3, (S16){(__int128)1 << 64});
  printf("%c %d %d %d %g %g %g %ld %Lg %s %g %d %ld %ld\n", a.c, b.a, b.b, c.c, d.d, e.z, e.x, f.c, g.l, h.c, i.d, j.i, (long)(k.v >> 64), (long)k.v);
  printf("%ld\n", many(1, c, d, f, c, c, 2.5f, 3.5L, 'x', b, (E){}, 77));
  char ch = 9; 
#define V(q) q, 2.5 * q, c, 1.25L, d, f, (__int128)q, e, &ch, h
  printf("%ld %ld\n", va(1, V(1)), va(3, V(1), V(2), V(3)));
  printf("%d %d\n", kr('a', 1.5f, 7), noproto(1, 2.5, 'c'));
  long n = 5;
  printf("%d %d\n", apply(order, n), order(&n, 2));
}
int noproto(int a, double b, int c) { return a + b + c; }
