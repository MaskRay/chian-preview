// Layouts, and stores next to other data, of bit-fields across the boundaries of
// their types, against clang.
// RUN: clang -w %s -o %t.ref
// RUN: lamvil -w -fno-clang -verify %s -o %t.O0 && lamvil -w -fno-clang -verify -O2 %s -o %t.O2
// RUN: %t.ref > %t.expected; %t.O0 | diff %t.expected - && %t.O2 | diff %t.expected -
#include <stdio.h>
#include <string.h>
typedef unsigned char U;
enum E3 { e3_m127 = -127, e3_0 = 0, e3_128 = 128 };
enum E7 { e7_m = -2147483647 - 1, e7_1 = 2147483647 };
typedef unsigned short __attribute__((aligned(4))) Tal4ushort;
#define PK __attribute__((packed))
struct PK S { char pad[3]; long n : 43; enum E3 o : 29; enum E7 p : 32; Tal4ushort q : 11; enum E3 r : 10; unsigned s : 7; unsigned t : 30; unsigned u : 2; struct {} v[3]; unsigned short w; char *x; };
struct PK S2 { char c; long a : 61; long b : 60; unsigned long d : 64; int e : 32; _Bool f : 1; long g : 57; };
#pragma pack(push, 1)
struct S3 { unsigned a : 3; unsigned long b : 63; unsigned c : 30; long d : 40; char e; };
#pragma pack(pop)
// Names of entries: "pop, one" also removes those above it.
#pragma pack(push, one, 1)
struct P1 { char a; long b; };
#pragma pack(push, two, 2)
struct P2 { char a; long b; };
#pragma pack(4)
#pragma pack(pop, one)
struct P3 { char a; long b; };
#pragma pack(push, 1
struct P4 { char a; long b; };
struct S4 { long a : 40; long b : 30; int : 0; char c : 3; short d : 9; int e : 31; };
static void dump(const char *name, const void *p, unsigned n) {
  printf("%s:", name);
  for (unsigned i = 0; i != n; ++i) printf(" %02x", ((const U *)p)[i]);
  printf("\n");
}
struct S g = { {1}, 3435671002539L, e3_m127, e7_m + 1, 705, e3_m127 + 1, 69, 959655932, 0, {}, 6812, 0 };
int main(void) {
  printf("%zu %zu %zu %zu\n", sizeof(struct P1), sizeof(struct P2), sizeof(struct P3), sizeof(struct P4));
  volatile long k = 3435671002539L;
  struct S s; struct S2 t; struct S3 u; struct S4 v;
  dump("g", &g, sizeof g);
  for (int fill = 0; fill != 2; ++fill) {
    memset(&s, fill ? 0xff : 0, sizeof s), memset(&t, fill ? 0xff : 0, sizeof t), memset(&u, fill ? 0xff : 0, sizeof u), memset(&v, fill ? 0xff : 0, sizeof v);
    s.n = k; s.o = (enum E3)(int)-k; s.p = (enum E7)(int)k; s.q = k; s.r = (enum E3)(int)(k >> 3); s.s = k >> 5; s.t = k >> 7; s.u = k; s.w = 9; s.x = 0;
    dump("s", &s, sizeof s);
    printf("%ld %d %d %d %d %d %d %d\n", (long)s.n, s.o, s.p, s.q, s.r, s.s, s.t, s.u);
    t.a = -k; t.b = k * 77777; t.d = ~k; t.e = k >> 9; t.f = k & 1; t.g = -k * 12345;
    dump("t", &t, sizeof t);
    printf("%ld %ld %lu %d %d %ld\n", (long)t.a, (long)t.b, (unsigned long)t.d, t.e, t.f, (long)t.g);
    u.a = k; u.b = -k; u.c = k >> 2; u.d = -k * 3; u.e = k;
    dump("u", &u, sizeof u);
    printf("%d %lu %u %ld %d\n", u.a, (unsigned long)u.b, u.c, (long)u.d, u.e);
    v.a = k; v.b = -k; v.c = k; v.d = k >> 4; v.e = -k;
    dump("v", &v, sizeof v);
    printf("%ld %ld %d %d %d\n", (long)v.a, (long)v.b, v.c, v.d, v.e);
  }
}
