// -fms-extensions: a struct or union that is only named in another one is an anonymous member.
// RUN: lamvil -fno-clang -fms-extensions -O0 -g %s -o %t && %t | FileCheck %s
// RUN: lamvil -fno-clang -fms-extensions -O2 -std=c23 %s -o %t && %t | FileCheck %s
// RUN: seq 4 | xargs -I{} sh -c 'lamvil -fno-clang -fms-extensions -DERRORS={} -fsyntax-only %s 2>&1 | grep error:' | FileCheck %s --check-prefix=ERR
// RUN: not lamvil -fno-clang -fms-extensions -fno-ms-extensions -fsyntax-only %s 2>&1 | grep "no such field in 'struct B'"
// RUN: not lamvil -fno-clang -fms-extensions -x c++ -fsyntax-only %s 2>&1 | grep 'fms-extensions is not supported'
int printf(const char *, ...);
struct A { int a; char c; };
typedef union { long l; char bytes[8]; } U;
typedef struct T { short t[3]; } T;
struct Z { struct { int z; }; struct A; };
struct B { char first; struct A; U; const T; int b; };
struct C { struct Z; struct B *next; struct Inner { int i; }; } __attribute__((packed));
struct B x = {1, {2, 3}, {4}, {{5, 6, 7}}, 8}, y = {.b = 9, .c = 10, .t = {[1] = 11}, .l = 12};

int get(struct B *p) { return p->a + p->c * 10 + p->bytes[0] * 100 + p->t[1] * 1000 + p->b * 10000; }

int main(void) {
  struct C c = {.z = 1, .a = 2, .next = &y, .i = 3};
  struct B copy = x;
  copy.a = 7, copy.l = 1;
  // CHECK: 40 8 26 24 8 20
  printf("%d %d %d %d %d %d\n", (int)sizeof(struct B), (int)__builtin_offsetof(struct B, c),
         (int)__builtin_offsetof(struct B, t[1]), (int)sizeof c, (int)__builtin_offsetof(struct C, c),
         (int)__builtin_offsetof(struct C, i));
  // CHECK-NEXT: 86432 102300 86137 9321
  printf("%d %d %d %d\n", get(&x), get(&y), get(&copy), c.z + c.a * 10 + c.i * 100 + c.next->b * 1000);
}

// An enumeration and a type without members declare nothing.
typedef int I;
typedef struct A *P;
struct Nothing { I; P; enum E { e }; int n; };
_Static_assert(sizeof(struct Nothing) == 4, "");
#if ERRORS == 1
struct Outer { struct None; }; // ERR: error: field has incomplete type 'struct None'
#elif ERRORS == 2
struct Self { struct Self; }; // ERR-NEXT: error: field has incomplete type 'struct Self'
#elif ERRORS == 3
struct Twice { struct A; int a; }; // ERR-NEXT: error: duplicate member 'a'
#elif ERRORS == 4
void set(struct B *p) { p->t[0] = 1; } // ERR-NEXT: error: cannot assign to
#endif
