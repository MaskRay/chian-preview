// __PRETTY_FUNCTION__ has the types as they are written.
// RUN: clang -w %s -o %t.ref
// RUN: lamvil -w -fno-clang -verify %s -o %t.O0
// RUN: %t.ref > %t.expected; %t.O0 | diff %t.expected -
#include <stddef.h>
#include <stdio.h>
#define SHOW puts(__PRETTY_FUNCTION__)
typedef struct { int i; } Unnamed;
typedef struct S { int i; } Alias;
typedef int Array[3];
typedef int Function(int);
void none(void) { SHOW; }
int no_prototype() { SHOW; return 0; }
int old(x, y) int x; char *y; { SHOW; return x; }
Alias *names(struct S *a, Alias b, Unnamed c, const Unnamed *d, enum { E } e) { SHOW; return 0; }
size_t decayed(size_t n, int vla[n], Array a, Function f, int rows[n][3], const int c[const]) { SHOW; return n; }
static unsigned long more(const char *restrict s, _Bool b, void (*f)(void), ...) { SHOW; return 0; }
int (*result(void))[3] { SHOW; return 0; }
struct T { int i; } defined(int register r) { SHOW; return (struct T){0}; }

int main(int argc, char **argv) {
  SHOW;
  none(), no_prototype(), old(1, 0), names(0, (Alias){0}, (Unnamed){0}, 0, 0);
  decayed(1, 0, 0, 0, 0, 0), more("", 1, 0), result(), defined(1);
}
