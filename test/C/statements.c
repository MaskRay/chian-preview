// Control flow, against clang.
// RUN: clang -w %s -o %t.ref -lm
// RUN: lamvil -w -fno-clang -verify %s -o %t.O0 -lm && lamvil -w -fno-clang -verify -O2 %s -o %t.O2 -lm
// RUN: %t.ref > %t.expected; %t.O0 | diff %t.expected - && %t.O2 | diff %t.expected -
#include <stdio.h>
static int sw(int x) { switch (x) { case 1: return 10; case 2: case 3: x += 5; break; case 10 ... 20: return 77; case 1000 ... 9000: return 88; default: x = -1; } return x; }
static int duff(int n) { int c = 0; switch (n % 4) { case 0: do { c++; case 3: c++; case 2: c++; case 1: c++; } while ((n -= 4) > 0); } return c; }
static int gt(int n) { int i = 0; again: if (i < n) { i += 2; goto again; } return i; }
static int cg(int n) { static void *t[] = {&&a, &&b, &&c}; int r = 0; goto *t[n % 3]; a: r += 1; b: r += 10; c: r += 100; return r; }
static int nest(void) { int s = 0; for (int i = 0; i < 10; i++) { if (i == 3) continue; for (int j = 0;; j++) { if (j > i) break; if (j == 5) goto out; s += j; } } out: return s; }
int glob; int side(int x) { glob += x; return x; }
int main(void) {
  for (int i = -1; i < 22; i++) printf("%d ", sw(i)); printf("%d %d\n", sw(5000), sw(9001));
  for (int i = 1; i < 9; i++) printf("%d ", duff(i));
  printf("%d %d %d %d %d\n", gt(7), cg(0), cg(1), cg(2), nest());
  int a = side(0) || side(3) && side(0) || side(4); printf("%d %d\n", a, glob);
  int b = a ? side(1), 5 : side(2); printf("%d %d %d\n", b, glob, !b);
  do { b--; if (b == 2) break; } while (b); printf("%d\n", b);
  if (0) { lab: printf("in dead\n"); return 0; }
  while (1) { if (b++ > 5) goto lab; }
}
