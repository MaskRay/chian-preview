// Programs that are wrong. Without -fno-clang, clang explains them.
// RUN: seq 25 | xargs -I{} sh -c 'lamvil -fno-clang -c %s -DT={} -o /dev/null 2>/dev/null; test $? = 1 || echo {}' | count 0
// RUN: not lamvil -stats -c %s -DT=1 -o /dev/null 2>&1 | FileCheck %s --check-prefix=CLANG
// CLANG: stats	front end: error	1
// CLANG: use of undeclared identifier 'x'
#if T == 1
int a = x;
#elif T == 2
int a; float a;
#elif T == 3
int f(void) { return 1 +; }
#elif T == 4
int f(void) { int a[2] = 5; return a[0]; }
#elif T == 5
void f(int *p) { *p.x = 1; }
#elif T == 6
int f(int x) { switch (x) { case 1: case 1: return 1; } return 0; }
#elif T == 7
int f(void) { break; }
#elif T == 8
int f(void) { goto l; }
#elif T == 9
struct S { int x; }; int f(struct S s) { return s.y; }
#elif T == 10
int f(int); int g(void) { return f(1, 2); }
#elif T == 11
const int c = 1; void f(void) { c = 2; }
#elif T == 12
void f(void) { 1 = 2; }
#elif T == 13
int f(void) { return undeclared(); }
#elif T == 14
int *p = 1.5;
#elif T == 15
_Static_assert(sizeof(int) == 8, "size");
#elif T == 16
int n; int a[n];
#elif T == 17
struct T t;
#elif T == 18
static int f(void); int f(void) { return 1; } int f(void) { return 2; }
#elif T == 19
int x = 1; int y = x;
#elif T == 20
void v; 
#elif T == 21
int f(void) { int i = "s"; return i; }
#elif T == 22
struct S { int x; }; int f(struct S s) { return s; }
#elif T == 23
int f(struct U *u) { return u->x; }
#elif T == 24
int a[-1];
#elif T == 25
int f(int *p) { return (__float128)p; }
#endif
