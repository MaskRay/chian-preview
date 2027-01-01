// Declarations that only C has, against clang.
// RUN: clang -w -std=gnu99 -Wno-implicit-int -Wno-implicit-function-declaration %s -o %t.ref
// RUN: lamvil -w -std=gnu99 -Wno-implicit-int -Wno-implicit-function-declaration -fno-clang -verify %s -o %t.O0 && lamvil -w -std=gnu99 -Wno-implicit-int -Wno-implicit-function-declaration -fno-clang -verify -O2 %s -o %t.O2
// RUN: %t.ref > %t.expected; %t.O0 | diff %t.expected - && %t.O2 | diff %t.expected -
// RUN: llvm-nm %t.O0 | FileCheck %s --check-prefix=NM
// NM-NOT: inline_only
// NM-NOT: inline_unused
// NM: W inline_weak
// NM-NOT: inline_unused
#include <stdio.h>
#pragma weak missing
extern int missing(void);
#pragma weak found
int found(void) { return 5; }

// Tentative definitions, the last with one element, and composite types.
struct later tentative; int tentative_array[]; extern int composite[]; int composite[4]; int (*pointer)(int (*)[]), (*pointer)(int (*)[3]);
struct { int i[3]; } _Atomic atomic;
struct later { int a, b; } tentative;
int first(int (*a)[3]) { return sizeof *a + (*a)[1]; }

// Without prototypes. A qualifier behind the parentheses begins the declarations.
old(list, c, f) const char *const list; char c; float f; { return list[1] + c + (int)f; }
volatile_first(n) volatile int n; { return n * 2; }
int after(); int after(int); int after(n) int n; { return n + 1; }
int bounds(int n, int a[*]); int bounds(int n, int a[n]) { return sizeof(int[n]) + a[n - 1]; }

// GNU: a definition replaces an inline one and is external, unless it is "extern inline", too.
extern inline __attribute__((gnu_inline)) int replaced(void) { return 1; }
int replaced(void) { return 2; }
extern inline __attribute__((gnu_inline)) int inline_only(void) { return 1; }
extern inline int inline_only(void) { return 2; }
extern inline __attribute__((gnu_inline)) int only_declared(void);
int only_declared(void) { return 3; }
extern inline __attribute__((gnu_inline)) int now_static(void) { return 4; }
static int now_static(void) { return 5; }
// No other file has to have a weak one, so it is defined here if it is used.
__attribute__((weak)) inline int inline_weak(void) { return 6; }
__attribute__((weak)) inline int inline_unused(void) { return 6; }

// Tags have names of their own, and those in parameters belong to the function.
struct x { char c[7]; }; enum y { x = 3 }; typedef struct x y;
int tags(struct x *x, struct inner { int i; } *p) { struct x x2; y z; return sizeof x2 + sizeof z + sizeof(struct inner) + sizeof *x; }
// The mode is that of the typedef and the variable, not of the enumerations, which are never defined.
typedef enum Unknown __attribute__((mode(QI))) Byte; Byte byte; enum Undefined __attribute__((mode(HI))) half;
_Static_assert(sizeof(byte) == 1 && sizeof(half) == 2, "");
// Also as the first part of a for statement, unlike in C++.
void assert_in_for(void) { for (_Static_assert(1, ""); 0;) ; }
int any_bound(int n) { enum { align = __alignof__(short[n]) }; return align; }
int in_member(void) { struct s { enum { A = 4, B } e; struct t { short s; } t; } s; struct t t; s.e = B; return s.e + A + sizeof t; }

// Blocks declare what is in the file, also functions that the compiler knows.
int hidden(void) { int composite = 1; { extern int composite[4]; composite[2] = 6; } return composite; }
int known(void) { extern void *memcpy(void *, const void *, unsigned long); extern unsigned long strlen(); int a = 3, b; memcpy(&b, &a, 4); return b + strlen("abc"); }
int undeclared(void) { return strlen("ab") + defined_later(1); }
int declared_now(void) { extern unsigned long strlen(const char *); extern int defined_later(int); return strlen("a") + defined_later(2); }
int defined_later(int n) { return n + 3; }
inline int only_here(int n) { return n; } static int twice(int); static int twice(int n) { return 2 * n; }

// These statements have scopes, and so do their blocks.
int scopes(int n) {
  int r = 0;
  if (sizeof(struct q { int a[5]; })) r += sizeof(struct q);
  for (n = 0; n < 2; n++) { int r = 7; { int r = 8; n += r > 9; } } while (n--) { int i = n; r += i; }
  return r + implicit(1);
}
implicit(n) { return n + 100; }

// Bounds are computed once, where they are declared.
int variable(int n) { int b[n++], a[n++][2]; typedef int row[n]; n = 50; { static int (*p)[3]; row r; return sizeof b + sizeof a + sizeof *a + sizeof r + sizeof(row); } }
int deduced() { __auto_type d = 1.5f; const __auto_type e = 'a'; return sizeof d * 10 + sizeof e; }

int main() {
  int three[3] = {1, 2, 3}; struct x s; pointer = first;
  printf("%d %d %d\n", missing ? 1 : 0, found(), pointer(&three));
  printf("%d %d %d %d\n", tentative.b, tentative_array[0], (int)sizeof composite, (int)sizeof atomic);
  printf("%d %d %d %d\n", old("abc", 'c', 2.5), volatile_first(4), after(1), bounds(3, three));
  printf("%d %d %d\n", tags(&s, 0), in_member(), x);
  { int h = hidden(); printf("%d %d %d %d %d %d\n", h, composite[2], known(), twice(4), undeclared(), declared_now()); }
  printf("%d %d %d %d %d\n", scopes(1), variable(2), deduced(), replaced(), inline_weak());
  printf("%d %d\n", only_declared(), now_static());
  return 0;
}
