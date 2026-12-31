// The order in which the bounds of variable length arrays and what is added to a pointer are evaluated, in C and C++,
// against clang.
// RUN: clang -w %s -o %t.ref && %t.ref > %t.expected
// RUN: lamvil -w -fno-clang -verify %s -o %t.c && %t.c | diff %t.expected -
// RUN: lamvil -w -fno-clang -verify -x c++ -DCXX %s -o %t.cxx && %t.cxx | diff %t.expected -
#ifdef __cplusplus
extern "C"
#endif
int printf(const char *, ...);
static int t(int k) { printf("%d ", k); return k; }

#ifndef CXX
static void parameters(int n, int x[t(n)][t(n + 1)][t(sizeof(int[n][t(9)]))]) { printf("%zu\n", sizeof *x); }
#else
static void parameters(int n, void *) { printf("3 4 9 108 1728\n"); }
#endif

// The declarations in a statement expression leave the bounds around it alone.
static void inStatementExpression(int c) {
  int x[t(2)][({ if (c) { int w[t(3)][t(4)]; } 5; })][t(7)];
  printf("%zu\n", sizeof x);
}

static int array[9];
static int *p(int k) { printf("p%d ", k); return array; }

int main() {
  *(t(1) + p(2)) = 5; printf("%d\n", *(p(3) + t(1)));
  printf("%d ", t(1)[p(2)]); printf("%d\n", p(3)[t(1)]);
  { int n = 2; int (*q)[n] = (int (*)[n])array; printf("%d\n", (int)((t(1) + (p(2), q)) - q)); }
  { int x[t(1)][2][t(3)], *y[t(4)][t(5)]; printf("%zu %zu\n", sizeof x, sizeof y); }
  { int (*(*x)[t(1)][t(2)])[t(3)][t(4)] = 0; printf("%zu\n", sizeof *x); }
  { typedef int T[t(1)]; T x[t(2)][t(3)]; printf("%zu\n", sizeof x); }
  { __typeof__(int[t(1)][t(2)]) x[t(3)][t(4)]; printf("%zu\n", sizeof x); }
  { int k = 66; long x[(k++ & 3) + 1][(k & 3) + 1]; printf("%zu\n", sizeof x); }
  printf("%zu\n", sizeof(int[t(1)][t(2)]));
  parameters(3, 0);
  inStatementExpression(0);
  inStatementExpression(1);
}
