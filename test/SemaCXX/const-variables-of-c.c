// RUN: %S/Inputs/verify.py %s -std=gnu17
// Const variables in constant expressions
const int A = 5;
int g = A;
enum { E = A };
struct S1 { int b : A; };
struct U { int b[A]; };
_Static_assert(A == 5, "");
double const D = 2.0;
int h[(int)D];
double dd = D;
int *const P = &g;
int *q = P;
void f(int x) {
  switch (x) { case A: break; }
  static int s = A;
  static int t[A];
  int u[A] = {0};
  struct { int m[A]; } v;
  extern int w[A];
  _Static_assert(sizeof(u) == 20, "");
  const int L = 3;
  static int y[L];
  struct { int m[L]; } z;
  goto *(&&l + A); l:;
}
int par(int a[A][A]);
extern const int X; int l[X]; // expected-error {{variable length array declaration not allowed at file scope}}
const volatile int V = 3; int m[V]; // expected-error {{variable length array declaration not allowed at file scope}}

_Static_assert((2 + 3i) * (4 + 5i) == -7 + 22i, "");
_Static_assert((8 + 30i) / (4 + 5i) == 4 + 1i, "");
_Static_assert((2 + 4i) * 3 == 6 + 12i, "");
_Static_assert((2 + 4i) / 2 == 1 + 2i, "");
_Static_assert(3 * (2 + 4i) == 6 + 12i, "");
_Static_assert(20 / (2 + 4i) == 2 - 4i, "");
_Static_assert((1 + 1i) / (0 + 0i) == 0, ""); // expected-error {{constant expression}}
