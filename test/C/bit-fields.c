// Bit-fields and packed structs, against clang.
// RUN: clang -w %s -o %t.ref -lm
// RUN: lamvil -w -fno-clang -verify %s -o %t.O0 -lm && lamvil -w -fno-clang -verify -O2 %s -o %t.O2 -lm
// RUN: %t.ref > %t.expected; %t.O0 | diff %t.expected - && %t.O2 | diff %t.expected -
// RUN: lamvil -w -fno-clang -O2 -c -emit-llvm %s -o - | FileCheck %s
#include <stdio.h>
#include <string.h>
struct A { int a : 3; unsigned b : 7; int c : 22; } ;
struct B { char x; long long l : 40; int m : 10; unsigned char q : 1; _Bool z : 1; };
struct __attribute__((packed)) C { char x; int a : 17; unsigned long long b : 61; int c : 5; };
union U { struct { unsigned lo : 4, hi : 28; }; unsigned v; };
struct D { int : 0; short s : 9; int : 5; short t : 9; enum { X, Y, Z } e : 2; };
static void dump(void *p, int n) { for (int i = 0; i < n; i++) printf("%02x", ((unsigned char *)p)[i]); puts(""); }
struct A ga = {1, 2, 3}; struct B gb = {'x', -5, 511, 1, 1}; struct C gc = {1, -2, 0x123456789abcdefull, -3}; struct D gd = {-1, 3, Z};
int main(void) {
  struct A a; memset(&a, 0, sizeof a); a.a = 5; a.b = 200; a.c = -7; a.a++; a.b += 3; a.c <<= 2; dump(&a, sizeof a); printf("%d %d %d\n", a.a, a.b, a.c);
  struct B b; memset(&b, 0, sizeof b); b.l = -123456789012; b.m = 1000; b.q = 3; b.z = 7; dump(&b, sizeof b); printf("%lld %d %d %d %d\n", (long long)b.l, b.m, b.q, b.z, (int)sizeof b);
  struct C c; memset(&c, 0, sizeof c); c.a = -70000; c.b = ~0ull / 3; c.c = 17; dump(&c, sizeof c); printf("%d %llu %d %d\n", c.a, (unsigned long long)c.b, c.c, (int)sizeof c);
  int r = (a.a = 13); printf("%d %d %d\n", r, a.b++, --a.a); union U u = {.v = 0xdeadbeef}; printf("%x %x\n", u.lo, u.hi);
  dump(&ga, sizeof ga); dump(&gc, sizeof gc); dump(&gd, sizeof gd); printf("%d %d %d %lld %d\n", gd.s, gd.t, gd.e, (long long)gb.l, gb.m);
  c.b >>= 3; c.b ^= 5; printf("%llu %d %d\n", (unsigned long long)c.b, c.a, c.c);
}
#pragma pack(push, 2)
struct __attribute__((packed)) P2 { int a; int b : 4; int c : 32; };
#pragma pack(pop)
enum Wide { SMALL = 1, WIDE = 0xffffffffffull };
struct U3 { unsigned x : 3; unsigned long y : 40; };
#define T(e) _Generic((e), int: 1, unsigned: 2, long: 3, unsigned long: 4, default: 5)
enum { E0, E1 };
__attribute__((constructor)) static void later(void) {
  struct U3 u = {1, 2};
  printf("%zu %zu %zu\n", sizeof(struct P2), _Alignof(struct P2), sizeof(SMALL));
  printf("%d %d %d %d %d\n", T((u.x += 1) + 1), T(u.x << 1), T(++u.x + 0), T((0, u.x) + 0), T(+({ u.x; })));
  printf("%d\n", (u.x = 0) - 1 < 0);
  if (sizeof(enum {E1, E0}) == 4) printf("%d\n", E0);
  printf("%d\n", E0);
  printf("%d %d\n", (double _Complex)(__extension__ 2.0i) * 3.0 == __extension__ 6.0i, (int)__imag__((1.0 + 4.0i) / 2.0));
}
// Neighbours share an access, but not across a field of width 0 or with other members.
// CHECK-LABEL: @shared(
// CHECK-COUNT-1: load i32
// CHECK-NOT:     load
// CHECK-LABEL: @separate(
// CHECK:         load i8
// CHECK:         load i16
struct Shared { unsigned a : 5, b : 7, c : 10; }; struct Separate { char x; char a : 3; char : 0; short b : 9; char y; };
int shared(struct Shared *s) { return s->a + s->b + s->c; }
int separate(struct Separate *s) { return s->a + s->b; }
