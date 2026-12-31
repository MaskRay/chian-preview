// Items behind a designator are for the parts behind the one that it names, on each level that it goes through
// (C11 6.7.9p17), and a value replaces only what it covers. Ranges (GNU) can be at each level.
// RUN: clang -w %s -o %t.ref && lamvil -w -fno-clang -verify -DONCE %s -o %t.O0
// RUN: lamvil -w -fno-clang -verify -O2 -DONCE %s -o %t.O2
// RUN: %t.ref > %t.expected; %t.O0 | diff %t.expected - && %t.O2 | diff %t.expected -
// RUN: %t.O0 > %t.out && %t.O2 > %t.out
int printf(const char *, ...);
static void show(int line, const void *p, unsigned long size) {
  printf("%d:", line);
  for (const unsigned char *b = p; size--; ++b) printf(" %d", *b);
  printf("\n");
}
#ifdef ONCE
static int calls;
static int seven(void) { ++calls; return 7; }
#endif
#define LOCAL(T, ...) do { T a = __VA_ARGS__; show(__LINE__, &a, sizeof a); } while (0)
#define TEST(T, ...) do { static T s = __VA_ARGS__; show(__LINE__, &s, sizeof s); LOCAL(T, __VA_ARGS__); } while (0)
struct Q { int u, v, w; }; struct P { int x, a[4]; struct Q q; int z; }; struct PE { struct P p[2]; int e; };
union U { int i, b[3]; struct { char c, d; } s; }; struct UE { union U u; int e; };
struct N { struct { int m, n; }; union { int i; struct { int j, k; }; }; int e; }; struct B { int a : 3, b : 5, c : 9; int d; };
typedef struct P P2[2]; typedef struct Q Q2[2]; typedef int I32[3][2]; typedef union U U4[4]; typedef struct N N2[2]; typedef struct B B3[3]; typedef struct { char s[2][4]; int e; } S;
int main(void) {
  // Goes on in the inner object, then around it.
  TEST(struct P, {.a[1] = 1, 2, 3, 4, 5});
  TEST(struct P, {.q.v = 1, 2, 3});
  TEST(P2, {[0].q.w = 1, 2, 3, 4});
  TEST(P2, {[0].a[3] = 1, {2, 3}, 4});
  TEST(struct PE, {.p[0].a[2] = 1, 2, 3, 4, 5, 6, 7, 8, 9, 10});
  TEST(I32, {[1][0] = 1, 2, 3});
  TEST(struct UE, {.u.b[1] = 1, 2, 3});
  TEST(struct UE, {.u.i = 1, 2});
  TEST(S, {.s[0] = "ab", "cd", 7});
  // Through members without a name.
  TEST(struct N, {.m = 1, 2, 3, 4});
  TEST(N2, {[0].k = 1, 2, 3, 4, 5});
  // The last element of a range.
  TEST(P2, {[0 ... 1].a[2] = 1, 2, 3});
  TEST(P2, {[0 ... 1] = {1, {2}}, [1].a[1] = 9, 8});
  // Ranges behind other designators.
  TEST(struct P, {.a[1 ... 2] = 3, 4, 5});
  TEST(struct PE, {.p[0 ... 1].a[1 ... 2] = 6, 7, 8, .p[0].a[2] = 9});
  TEST(I32, {[0 ... 2][0 ... 1] = 5, [1][1] = 6});
  TEST(P2, {[0 ... 1].q = {1, 2}, [0 ... 1].a[1 ... 3] = 4, [1].a = {5}});
  TEST(U4, {[0 ... 1].b[1 ... 2] = 2, [2 ... 3].s.d = 1, [1 ... 2].b[0 ... 1] = 3});
  // Without braces only the parts that get a value are replaced.
  TEST(I32, {[0][1] = 2, 3, [0] = 4, [1][1] = 5});
  TEST(struct P, {1, 2, 3, 4, 5, .a[0] = 7, 8});
  TEST(struct P, {.q = {1, 2, 3}, .q.u = 4, 5, .q = 6});
  TEST(struct P, {.q = {1, 2, 3}, .a[3] = 4, {5}});
  // Another member of a union replaces all of the one before, the same one does not.
  TEST(union U, {.b[1] = 1, 2, .b[0] = 3});
  TEST(union U, {.b = {1, 2, 3}, .s.d = 4, .s.c = 5});
  TEST(struct UE, {.u.b[2] = 1, .u.i = 2});
  TEST(U4, {[1].b[1] = 1, [3].b[2] = 2, [0 ... 3].b[0] = 3, [2].s = {4}});
  TEST(struct N, {.k = 1, .j = 2, .i = 3});
  // Items without braces for the parts of a structure replace a value from one expression, a designator only a part.
  struct Q q = {1, 2, 3};
  LOCAL(struct { struct Q q[2]; int z; }, {.q[0] = q, q, 5, .q[0].w = 1, 2});
  LOCAL(Q2, {[1] = q, [0 ... 1] = 4, 5});
  LOCAL(struct { struct Q q[2]; int z; }, {.q[0] = q, .q[0].v = 4, 5, 6});
  // Also if a designator has replaced a part of the value before.
  LOCAL(struct { struct Q q[2]; int z; }, {.q[0] = q, .q[0].v = 4, .q = 5});
  LOCAL(struct { struct Q q[2]; int z; }, {.q[0] = (struct Q){1, 2, 3}, .q[0].v = 4, .q[0] = 5});
  LOCAL(Q2, {[0 ... 1] = q, [1].v = 4, [0 ... 1] = 5});
  LOCAL(struct { Q2 q; }, {.q[0] = q, .q[0].v = 4, .q[0] = q, .q[0].u = 5, 6});
  // The value of an object around the union: no member of the union is known to be active.
  struct { union U u; } u = {{.b = {5, 6, 7}}};
  LOCAL(struct { __typeof__(u) u; int e; }, {.u.u.i = 1, .u = u, .u.u.b[1] = 9, 8});
  // Of a compound literal it is.
  TEST(struct UE, {.u = (union U){.b = {1, 2, 3}}, .u.i = 4, 5});
  TEST(struct UE, {.u = (union U){.b = {1, 2, 3}}, .u.b[0] = 4, 5});
  // Bit-fields in the same byte.
  TEST(B3, {[0 ... 2].b = 3, 4, 5, [1].a = 2, [0 ... 1].c = 6, 7});
#ifdef ONCE
  // The value of a range is evaluated once, as by GCC; clang cannot compile it. What replaces elements leaves that.
  struct Q once[2] = {[0 ... 1].v = seven(), [0] = {0}};
  int plain[2][2] = {[0 ... 1][0 ... 1] = seven()};
  return calls != 2 || once[0].v || once[1].v != 7 || plain[0][0] != 7 || plain[1][1] != 7;
#endif
}
