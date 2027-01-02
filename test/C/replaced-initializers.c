// Designators that replace a part of a value: the rest of it stays, against clang. GCC keeps it only in static objects.
// RUN: clang -w %s -o %t.ref && lamvil -w -fno-clang -verify -DBITS %s -o %t.O0
// RUN: lamvil -w -fno-clang -verify -O2 -DBITS %s -o %t.O2
// RUN: %t.ref > %t.expected; %t.O0 | diff %t.expected - && %t.O2 | diff %t.expected -
// RUN: %t.O0 > %t.out && %t.O2 > %t.out
int printf(const char *, ...);
struct P { int x, y; }; struct Q { struct P p, q; int z; }; struct T { struct Q q; int a, b, c, d; };
struct N { char name[8]; short w[3]; struct P p[2]; struct { int in; }; }; struct M { struct N n; int k; };
#define LITERAL (struct Q){{1, 2}, {3, 4}, 5}
struct T s1 = {.q = LITERAL, .q.p.x = 6, .q.q = {7}}, s2 = {.q = LITERAL, .q.p = {}, .q.z = 0};
struct P s3[] = {[0 ... 2] = (struct P){.y = 2}, [1].x = 1, [2].y = 0};
struct M s4 = {.n = {.name = "hey"}, .n.name[1] = 'o', .n.name[3] = '!'};
char s5[][4] = {[0] = "abc", [0][0] = 'x', [1] = "def", [1][2] = 0};

// Clang refuses it in a static object, and loses the bit-fields that are not replaced in others.
#ifdef BITS
struct Bits { int a : 3, b : 5, c; }; struct { struct Bits b; } bits = {.b = (struct Bits){1, 2, 3}, .b.b = 7};
#endif

static void showT(const struct T *t) { printf("%d %d %d %d %d %d\n", t->q.p.x, t->q.p.y, t->q.q.x, t->q.q.y, t->q.z, t->d); }
static void showN(const struct N *n) {
  printf("%s %d %d %d  %d %d %d %d  %d\n", n->name, n->w[0], n->w[1], n->w[2], n->p[0].x, n->p[0].y, n->p[1].x, n->p[1].y, n->in);
}
// {} resets a scalar.
struct R { int a[2]; int b : 3, c : 4; int *p; union { int i; float f; } u; };
#define RESET {[0 ... 2] = {{1, 2}, 3, 4, &num_resets, {5}}, [1].a[0] = 6, {}, {}, 7, {}, [0 ... 1].u.i = {}}
static int num_resets;
struct R s6[3] = RESET;
static void showR(const struct R *r) { printf("%d %d %d %d %d %d\n", r->a[0], r->a[1], r->b, r->c, !r->p, r->u.i); }
static int num_calls;
static struct P call(void) { ++num_calls; return (struct P){7, 8}; }
int main(void) {
  struct Q q = LITERAL; struct N n = {"var", {1, 2, 3}, {{4, 5}, {6, 7}}, {3}}, *pn = &n;
  // Zeros and constants among many are stored apart from the rest.
  struct T t[] = {{.q = q, .q.p.x = 0, .a = 1, .b = 2, .c = 3, .d = 4}, {.q = q, .q.q = {}, .a = 1, .b = 2, .c = 3, .d = 4}, [2 ... 4] = {.q = q}, [3].q.q.y = 9, [4].q.p = {8}};
  struct M m[] = {{.n = n, .n.name[0] = 'j', .n.w[2] = 9, .n.p[1].x = 0}, {.n = *pn, .n.p = {[1] = {.y = 1}}}, {.n = *pn, .n.in = 4, .n.name = "x"}};
  showT(&s1), showT(&s2), showN(&s4.n);
  for (int i = 0; i < 3; i++) printf("%d %d ", s3[i].x, s3[i].y), showN(&m[i].n);
  for (int i = 0; i < 5; i++) showT(&t[i]);
  printf("%s %s\n", s5[0], s5[1]);
  struct R resets[3] = RESET;
  for (int i = 0; i < 3; i++) showR(&s6[i]), showR(&resets[i]);
  // The value of a call is that of one call. A range replaces a part of each element.
  struct Q called = {.p = call(), .p.x = 1, .q = call(), .q.y = 2}; union U { char c; struct Q q; }; struct { union U u; } in_union = {.u = {.q = q}, .u.q.p.y = 0};
  struct Q ranges[] = {[0 ... 2] = {called.p, called.q, 5}, [1 ... 2].p = {.y = 1}, [0 ... 1].z = 0};
  printf("%d %d %d %d %d  %d %d\n", called.p.x, called.p.y, called.q.x, called.q.y, num_calls, in_union.u.q.p.x, in_union.u.q.p.y);
  for (int i = 0; i < 3; i++) printf("%d %d %d\n", ranges[i].p.x, ranges[i].p.y, ranges[i].z);
#ifdef BITS
  struct Bits b = {1, 2, 3}; struct { struct Bits b; } copy = {.b = b, .b.a = 0};
  return bits.b.a != 1 || bits.b.b != 7 || bits.b.c != 3 || copy.b.a || copy.b.b != 2 || copy.b.c != 3;
#endif
}
