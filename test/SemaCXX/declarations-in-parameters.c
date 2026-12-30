// RUN: %S/Inputs/verify.py %s -std=gnu17
// Declarations in parameters, __real, flexible arrays
int f1(enum {AA,BB} E) { int a[BB == 1 ? 1 : -1]; return BB + a[0]; }
int f2(struct T { int x; } *p) { struct T q = *p; return q.x; }
int f3(int (*g)(enum { CC } e), enum { DD } h) { return DD; }
void f4(void) { int a = 1; int *c = &__real a; __real a = 2; _Complex double z; double *p = &__real z, *q = &__imag z; }
struct one { int a; int values[]; } x = {5, {1, 2, 3}};
struct one x2 = { 5, 1, 2, 3 }; struct one x5 = { 5 }; struct one x6[] = {{ 5 }};
struct two { int a; struct { int b; } v[]; } y = {1, 2, 3, 4};
// expected-no-diagnostics
