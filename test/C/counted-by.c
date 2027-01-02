// __builtin_dynamic_object_size with the attribute counted_by, against clang at run time.
// RUN: clang -w %s -o %t.ref && %t.ref > %t.expected
// RUN: lamvil -w -fno-clang -verify %s -o %t.O0 && %t.O0 | diff %t.expected -
// RUN: lamvil -w -fno-clang -verify -O2 %s -o %t.O2 && %t.O2 | diff %t.expected -
#include <stdio.h>
#include <stdlib.h>

#define CB(m) __attribute__((counted_by(m)))
#define ALL(e) show(#e, __builtin_dynamic_object_size(e, 0), __builtin_dynamic_object_size(e, 1), \
                    __builtin_dynamic_object_size(e, 2), __builtin_dynamic_object_size(e, 3))
static void show(const char *what, size_t a, size_t b, size_t c, size_t d) {
  printf("%s: %zd %zd %zd %zd\n", what, a, b, c, d);
}

struct plain { int count; short fam[] CB(count); };
struct c { char count; int fam[] CB(count); };
struct uc { unsigned char count; int fam[] CB(count); };
struct us { unsigned short count; char fam[] __attribute__((__counted_by__(count))); };
struct ul { unsigned long count; long fam[] CB(count); };
struct ll { long long count; int fam[] CB(count); };
struct bits { int low : 3; int count : 7; int fam[] CB(count); };
struct anonymous { long x; struct { char pad; short count; }; int fam[] CB(count); };
struct inner { int count; int fam[] CB(count); };
struct nested { long x; struct inner in; };
struct unnamed { long x; struct { int y; } in; int count; char fam[] CB(count); };
struct element { int a; char b[3]; };
struct elements { int count; struct element fam[] CB(count); };
// As the kernel's DECLARE_FLEX_ARRAY.
struct declared { int count; struct { struct {} empty; int fam[] CB(count); }; };
struct pointers {
  int count;
  int *a CB(count);
  void *v CB(count);
  struct element *s __attribute__((counted_by_or_null(count)));
  char *c CB(count);
};

// Not inlined, so that only counted_by knows how large the objects are.
__attribute__((noinline)) void *make(size_t n) { return calloc(1, n); }

__attribute__((noinline)) static void flexible(struct plain *p, int i) {
  printf("== %d %d\n", p->count, i);
  ALL(p->fam); ALL(&p->fam[0]); ALL(&p->fam[i]); ALL(&p->fam[2]); ALL(&i[p->fam]); ALL((char *)p->fam);
  ALL(&((char *)p->fam)[i]); ALL(&*p->fam); ALL(&p->fam); ALL(p->fam + i); ALL(p); ALL(&p->count);
}

__attribute__((noinline)) static void types(struct c *c, struct uc *uc, struct us *us, struct ul *ul, struct ll *ll,
                                            struct bits *b) {
  ALL(c->fam); ALL(uc->fam); ALL(us->fam); ALL(ul->fam); ALL(ll->fam); ALL(b->fam); ALL(&b->fam[1]);
}

__attribute__((noinline)) static void members(struct anonymous *a, struct nested *n, struct unnamed *u,
                                              struct elements *e, struct elements **pe, struct plain **pp, int i) {
  ALL(a->fam); ALL(&a->x); ALL(&a->count); ALL(n->in.fam); ALL(&n->x); ALL(u->fam); ALL(&u->x); ALL(&u->in.y);
  ALL(e->fam); ALL(&e->fam[1].b); ALL(e->fam[1].b); ALL(&e->fam[i].a); ALL((*pe)->fam); ALL(pe[0][0].fam);
  ALL(pp[i - 2]->fam);
}

__attribute__((noinline)) static void through_pointers(struct pointers *p, int i) {
  printf("== %d %d\n", p->count, i);
  ALL(p->a); ALL(&p->a[i]); ALL((char *)p->a); ALL(p->v); ALL(p->s); ALL(p->c); ALL(&p->c[i]);
  ALL(&p->a); ALL(p);
}

// An object on the stack, as the kernel's DEFINE_FLEX: the count stands, not the size of the union.
static void on_stack(struct declared *d) {
  union { unsigned char bytes[sizeof(struct plain) + 8 * sizeof(short)]; struct plain obj; } u = {.obj = {.count = 8}},
      none = {.obj = {.count = 0}};
  struct plain *eight = (struct plain *)&u, *empty = (struct plain *)&none;
  ALL(eight->fam); ALL(empty->fam); ALL(&eight->fam[3]); ALL(u.obj.fam); ALL(d->fam); ALL(&d->fam[1]);
}

// The pointer is evaluated once, or not at all.
static struct plain *the_plain;
static int calls;
static struct plain *get(void) { return ++calls, the_plain; }

static size_t passed(void *const p __attribute__((pass_dynamic_object_size(1)))) {
  return __builtin_dynamic_object_size(p, 1);
}

int main(void) {
  struct plain *p = make(sizeof *p + 10 * sizeof(short));
  static const int counts[] = {5, 0, -3, 100};
  for (int k = 0; k != 4; ++k)
    for (int i = -1; i <= 7; i += 4) {
      volatile int count = counts[k], index = i;
      p->count = count;
      flexible(p, index);
    }

  struct c *c = make(64);
  struct uc *uc = make(64);
  struct us *us = make(64);
  struct ul *ul = make(64);
  struct ll *ll = make(64);
  struct bits *b = make(64);
  volatile int minus = -1;
  c->count = minus, uc->count = minus, us->count = minus, ul->count = 3, ll->count = minus, b->count = 9;
  types(c, uc, us, ul, ll, b);

  struct anonymous *a = make(64);
  struct nested *n = make(64);
  struct unnamed *u = make(64);
  struct elements *e = make(64);
  a->count = 3, n->in.count = 4, u->count = 5, e->count = 3, p->count = 6;
  volatile int two = 2;
  members(a, n, u, e, &e, &p, two);

  struct declared *d = make(64);
  d->count = two;
  on_stack(d);

  struct pointers *q = make(sizeof *q);
  static int array[8];
  q->a = array, q->v = array, q->c = (char *)array;
  static const int sizes[] = {3, 0, -1};
  for (int k = 0; k != 3; ++k) {
    volatile int count = sizes[k], one = 1;
    q->count = count;
    through_pointers(q, one);
    q->s = make(64);
    through_pointers(q, count);
    q->s = 0;
  }

  the_plain = p;
  ALL(get()->fam);
  printf("%d calls\n", calls);
  printf("passed %zd %zd %zd\n", passed(p->fam), passed(&p->fam[two]), passed(get()->fam));
  printf("%d calls\n", calls);
  // Only the dynamic builtin reads the count.
  printf("static %zd %zd %zd\n", __builtin_object_size(p->fam, 0), __builtin_object_size(p->fam, 1),
         __builtin_object_size(p->fam, 2));
}
