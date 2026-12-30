// RUN: %S/Inputs/verify.py %s -std=c++20
// Bounds of arrays are known where their declaration is.
extern int a[];
int x = sizeof(a); // expected-error {{invalid application of 'sizeof' to an incomplete type 'int[]}}
int y = sizeof(int[]); // expected-error {{invalid application of 'sizeof' to an incomplete type 'int[]}}
int z = sizeof a; // expected-error {{invalid application of 'sizeof' to an incomplete type 'int[]}}
void f(int p[]) {
  int q = sizeof(p);
  int b[] = {1};
  int r = sizeof(b);
}
struct F {
  int n;
  int d[];
};
int w = sizeof(F::d); // expected-error {{invalid application of 'sizeof' to an incomplete type 'int[]}}
int v = alignof(int[]);
int *p = new int[sizeof(a)]; // expected-error {{invalid application of 'sizeof' to an incomplete type 'int[]}}
typedef int T[];
T t = {1, 2};
int tt = sizeof t;
int ttt = sizeof(T); // expected-error {{invalid application of 'sizeof' to an incomplete type}}
void g() {
  extern int array[];
  int z = sizeof(array); // expected-error {{invalid application of 'sizeof' to an incomplete type 'int[]}}
  {
    extern int array[4];
    int zz = sizeof array;
  }
}
extern int b[];
void h1() {
  extern int b[100];
  int x = sizeof(b);
  {
    int y = sizeof b;
  }
}
int b1 = sizeof b; // expected-error {{invalid application of 'sizeof' to an incomplete type 'int[]}}
void h2() {
  {
    extern int c[100];
  }
  extern int c[];
  int x = sizeof(c); // expected-error {{invalid application of 'sizeof' to an incomplete type 'int[]}}
}
int c[3]; // expected-error {{redefinition of 'c' with a different type: 'int[3]' vs 'int[100]}}
// The first declaration is that of a block.
void h3() {
  extern int d[], e[2];
  extern long j;
}
int d[3], e[2];
static_assert(sizeof d == 12 && sizeof e == 8, "");
int j; // expected-error {{redefinition of 'j' with a different type: 'int' vs 'long'}}
