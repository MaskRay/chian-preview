// Control flow, against clang.
// RUN: clang -w %s -o %t.ref -lm
// RUN: lamvil -w -fno-clang -verify %s -o %t.O0 -lm && lamvil -w -fno-clang -verify -O2 %s -o %t.O2 -lm
// RUN: %t.ref > %t.expected; %t.O0 | diff %t.expected - && %t.O2 | diff %t.expected -
// RUN: lamvil -fno-clang -fsyntax-only -Werror=return-type %s
#include <stdio.h>
static int sw(int x) { switch (x) { case 1: return 10; case 2: case 3: x += 5; break; case 10 ... 20: return 77; case 1000 ... 9000: return 88; default: x = -1; } return x; }
static int duff(int n) { int c = 0; switch (n % 4) { case 0: do { c++; case 3: c++; case 2: c++; case 1: c++; } while ((n -= 4) > 0); } return c; }
static int gt(int n) { int i = 0; again: if (i < n) { i += 2; goto again; } return i; }
static int cg(int n) { static void *t[] = {&&a, &&b, &&c}; int r = 0; goto *t[n % 3]; a: r += 1; b: r += 10; c: r += 100; return r; }
static int nest(void) { int s = 0; for (int i = 0; i < 10; i++) { if (i == 3) continue; for (int j = 0;; j++) { if (j > i) break; if (j == 5) goto out; s += j; } } out: return s; }
// The ways through a body follow the value of a const variable, as in scoped_guard() of Linux.
static const _Bool conditional = 0;
static int guarded(int (*p)(void)) { for (; p() || !conditional; ({ goto done; })) if (0) { done: break; } else return 1; }
// Computed goto beside a cleanup, and out of the scope of a variable array.
static void gone(int *p) { printf("gone %d\n", *p); }
static int beside(int n) { int o __attribute__((cleanup(gone))) = n; static void *t[] = {&&a, &&b}; goto *t[n % 2]; a: o += 10; b: o += 100; return o; }
static int out_of(int n) { static void *t[] = {&&a, &&b}; int i = 0; a:; { int v[n]; v[n - 1] = i; if (++i < 5) goto *t[0]; i += v[n - 1]; goto *t[1]; } b: return i; }
// The declaration of the array is not reached, the label behind it neither.
static int dead(int n) { switch (15) { case 6: { int v[n]; again: v[0] = n; if (v[0] & 1) goto again; return v[0]; } } if (0) { int w[n]; more: w[0] = 1; if (w[0] == n) goto more; } return n; }
int glob; int side(int x) { glob += x; return x; }
// C2y, and an extension before.
static void conditions(void) {
  for (int k = 0; k < 4; ++k) {
    if (int i = k & 1) printf("%d ", i); else printf("none %d ", i);
    switch (int i = k) { case 2: printf("two %d ", i); int i = 5; printf("%d ", i); break; default: printf("default %d ", i); }
    if (char *p = k & 1 ? "odd" : 0) printf("%s ", p);
    if (int i = k; i > 1) printf("> %d ", i);
  }
  printf("\n");
}
int main(void) {
  conditions();
  for (int i = -1; i < 22; i++) printf("%d ", sw(i)); printf("%d %d\n", sw(5000), sw(9001));
  for (int i = 1; i < 9; i++) printf("%d ", duff(i));
  printf("%d %d %d %d %d\n", gt(7), cg(0), cg(1), cg(2), nest());
  int a = side(0) || side(3) && side(0) || side(4); printf("%d %d\n", a, glob);
  int b = a ? side(1), 5 : side(2); printf("%d %d %d\n", b, glob, !b);
  do { b--; if (b == 2) break; } while (b); printf("%d\n", b);
  printf("%d %d %d %d\n", beside(2), beside(3), out_of(50), dead(4));
  if (0) { lab: printf("in dead\n"); return 0; }
  while (1) { if (b++ > 5) goto lab; }
}
