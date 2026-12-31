// What an index gets of tags in C is what it gets in C++: their names without "struct", and the class around one
// that is declared in another.
// RUN: lamvil -fno-clang -fsyntax-only -print-references %s | sed '/: file$/d; s/[^ ]*index.c://g; s/ id [0-9a-f]*$//' > %t.c
// RUN: lamvil++ -fno-clang -fsyntax-only -x c++ -print-references %s | sed '/: file$/d; s/[^ ]*index.c://g; s/ id [0-9a-f]*$//' | diff %t.c -
// RUN: FileCheck %s --match-full-lines < %t.c
struct P { int x; };
enum E { E1 } e;
enum E e2;
struct Outer {
  union { int i; } u;
  struct Inner { enum Mode { On } mode; } in;
  struct Inner *next;
};
int use(struct P *p) { return p->x; }
// 32 structs in one another: each is walked once, or this would take 2^32 steps.
#define N(x) struct { x int a; } m;
#define N8(x) N(N(N(N(N(N(N(N(x))))))))
struct Deep { N8(N8(N8(N8()))) };

// CHECK: 6:8: P: struct definition from 6:1 to 6:19
// CHECK-NEXT: 6:16: x: field definition from 6:12 to 6:16 at 0 in 6:8
// CHECK-NEXT: 7:6: E: enum definition from 7:1 to 7:13
// CHECK-NEXT: 7:10: E1: enumerator definition from 7:10 to 7:10 = 0 in 7:6
// CHECK-NEXT: 7:15: e: variable definition from 7:1 to 7:15 of 7:6
// CHECK-NEXT: 8:6: E -> 7:6
// CHECK-NEXT: 8:8: e2: variable definition from 8:1 to 8:8 of 7:6
// CHECK-NEXT: 9:8: Outer: struct definition from 9:1 to 13:1
// CHECK-NEXT: 10:3: : union definition from 10:3 to 10:18 in 9:8
// CHECK-NEXT: 10:15: i: field definition from 10:11 to 10:15 at 0 in 10:3
// CHECK-NEXT: 10:20: u: field definition from 10:3 to 10:20 at 0 in 9:8 of 10:3
// CHECK-NEXT: 11:10: Inner: struct definition from 11:3 to 11:41 in 9:8
// CHECK-NEXT: 11:23: Mode: enum definition from 11:18 to 11:33 in 11:10
// CHECK-NEXT: 11:30: On: enumerator definition from 11:30 to 11:30 = 0 in 11:23
// CHECK-NEXT: 11:35: mode: field definition from 11:18 to 11:35 at 0 in 11:10 of 11:23
// CHECK-NEXT: 11:43: in: field definition from 11:3 to 11:43 at 32 in 9:8 of 11:10
// CHECK-NEXT: 12:10: Inner -> 11:10 in 9:8
// CHECK-NEXT: 12:17: next: field definition from 12:3 to 12:17 at 64 in 9:8 of 11:10
// CHECK-NEXT: 14:5: use: function definition from 14:1 to 14:37
// CHECK-NEXT: 14:16: P -> 6:8 in 14:5
// CHECK-NEXT: 14:19: p: param definition from 14:9 to 14:19 in 14:5 of 6:8
// CHECK-NEXT: 14:31: p -> 14:19 [read] in 14:5
// CHECK-NEXT: 14:34: x -> 6:16 [read] in 14:5
// CHECK-NEXT: 16:9: N: macro definition from {{.*}}
// CHECK-NEXT: 17:9: N8: macro definition from {{.*}}
// CHECK-COUNT-8: 17:{{[0-9]+}}: N -> 16:9
// CHECK-NEXT: 18:8: Deep: struct definition from 18:1 to 18:32
