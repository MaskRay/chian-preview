// C23: definitions of a structure, union or enumeration with the same members, in one scope and in several.
// RUN: clang -std=c23 -w %s -o %t.ref && lamvil -std=c23 -w -fno-clang -fnew-frontend -verify -O2 %s -o %t.out
// RUN: %t.ref > %t.expected; %t.out | diff %t.expected -
// RUN: %S/../SemaCXX/Inputs/verify.py %s -std=c23 -DINVALID -fnew-frontend
#include <stdio.h>
#define PAIR(A, B) struct pair_##A##_##B { A a; B b; }
typedef struct List { struct List *next; int bits : 3, : 0, more : 4; union { int i; float f; }; int (*call)(struct List *); } List;
typedef struct List { struct List *next; int bits : 3, : 0, more : 1 + 3; union { int i; float f; }; int (*call)(struct List *); } List;
enum Order { one = 1, two }; enum Order { two = 2, one = 1 };
enum Fixed : short { f } fixed; enum Fixed : short { f };
// Until the end a constant has a type of the sign of the one before it.
enum Large { max = 0xffffffff, above, next = _Generic(above, unsigned long: 7) };
// Tags in a value belong to the scope around.
enum Outer { size = sizeof(enum Inner { inner = 5 }), other = sizeof(struct Within { char c[3]; }) };
enum Inner in = inner; struct Within within = {"ab"};

static int sum(PAIR(int, long) p) { return p.a + p.b; }
static int call(List *l) { return l->i + l->bits; }
static int walk(List *list) {
  struct List { struct List *next; int bits : 3, : 0, more : 4; union { int i; float f; }; int (*call)(struct List *); };
  int n = 0;
  for (struct List *l = list; l; l = l->next) n += l->call(l);
  return n;
}
// The type of a member in another scope can be an enumeration and here its integer.
struct Member { enum Fixed e; int (*p)[]; };
extern struct Member member;
static int memberOf(void) { struct Member { short e; int (*p)[]; }; extern struct Member member; return member.e; }
struct Member member = {3, 0};
// While one is defined, a complete one is the same, and one that is only declared is not.
struct Open { char c[4]; } open; struct Declared *declared;
static void sizes(void) {
  struct Open { char c[_Generic(&open, struct Open *: 4, default: 9)]; } a;
  struct Declared { char c[_Generic(declared, struct Declared *: 4, default: 9)]; } b;
  printf("%zu %zu\n", sizeof a, sizeof b);
}
int main(void) {
  List b = {0, 1, 2, {5}, call}, a = {&b, 2, 3, {7}, call};
  PAIR(int, long) p = {3, 4};
  // An access to one is an access to the other.
  struct Order { int x; } o = {1}; { struct Order { int x; } *q = &o; q->x = 9; }
  printf("%d %d %d %d %d\n", walk(&a), sum(p), two, o.x, memberOf());
  printf("%d %d %d %d %s\n", size, inner, other, (int)next, within.c);
  printf("%d\n", _Generic(&a, struct List { struct List *next; int bits : 3, : 0, more : 4; union { int i; float f; }; int (*call)(struct List *); } *: 1, default: 0));
  sizes();
}

#ifdef INVALID
struct Name { int x; }; struct Name { int y; }; // expected-error {{type 'struct Name' has incompatible definitions}}
struct Quals { int x; }; struct Quals { const int x; }; // expected-error {{type 'struct Quals' has incompatible definitions}}
struct Width { int x : 1; }; struct Width { int x : 2; }; // expected-error {{type 'struct Width' has incompatible definitions}}
struct Bound { int (*p)[3]; }; struct Bound { int (*p)[]; }; // expected-error {{type 'struct Bound' has incompatible definitions}}
union Sequence { int x; float y; }; union Sequence { float y; int x; }; // expected-error {{type 'union Sequence' has incompatible definitions}}
struct Unnamed { struct { int x; }; }; struct Unnamed { int x; }; // expected-error {{type 'struct Unnamed' has incompatible definitions}}
enum Value { v = 1 }; enum Value { v = 2 }; // expected-error {{type 'enum Value' has incompatible definitions}}
enum Count { c0 }; enum Count { c0, c1 }; // expected-error {{type 'enum Count' has incompatible definitions}}
struct Nested { struct Nested { int x; } n; }; // expected-error {{redefinition of 'Nested'}}
enum Nest { nest = sizeof(enum Nest { nest2 }) }; // expected-error {{redefinition of 'Nest'}}
struct Kind { int x; }; union Kind { int x; }; // expected-error {{use of 'Kind' with}}
typedef struct { int x; } NoTag; typedef struct { int x; } NoTag; // expected-error {{typedef redefinition with different types}}
extern struct { int x; } no_tag; extern struct { int x; } no_tag; // expected-error {{redeclaration of 'no_tag' with a different type}}
struct Alias { int x; };
void other_type(void) {
  typedef struct Alias T; struct Alias { int x; };
  typedef struct Alias T; // expected-error {{typedef redefinition with different types}}
  enum Value { v = 3 } e, *p = &e;
  extern enum Value *q; p = q;
}
// An enumeration without a sign is not the integer with one.
int *pointer = &in; // expected-error {{'enum Inner *'}}
#endif
