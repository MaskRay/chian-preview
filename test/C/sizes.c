// Operands of sizeof, _Countof and typeof that are evaluated, alignments of typedefs, and sizes of objects, against clang.
// RUN: clang -w -std=gnu17 %s -o %t.ref && lamvil -w -std=gnu17 -fno-clang -verify %s -o %t.O0
// RUN: lamvil -w -std=gnu17 -fno-clang -verify -O2 %s -o %t.O2
// RUN: %t.ref > %t.expected; %t.O0 | diff %t.expected - && %t.O2 | diff %t.expected -
int printf(const char *, ...);
static int used(void) { return 1; }
static void countof(void) {
  int n = 3, k = 0, v[n++][2], w[7][n];
  _Static_assert(_Countof(w) == 7 && _Countof *v == 2 && _Countof("abc") == 4 && _Countof(int[3][4]) == 3, "");
  int sizes[] = {_Countof(v), _Countof w, _Countof(*w), _Countof(int[k++ + 2]), _Countof(int[5][k++]), k};
  for (int i = 0; i != _Countof(sizes); i++) printf("%d ", sizes[i]);
}
// The counts are unknown outside a function.
void unknown_counts(int n, int a[_Countof(int[n])], int (*b)[*][5], int c[_Countof(*b)]);
static void operands(void) {
  int n = 3, i = 0, j = 0; int (*t)[n]; char b[2][n + 3]; int d[3][n];
  sizeof(b[i++ + sizeof(j++)]); printf("%d %d\n", i, j);
  int s = sizeof(d[i++ - 1]); printf("%d %d\n", i, s);
  __typeof__(b[i++ - 2]) c1; printf("%d %d\n", i, (int)sizeof c1);
  __typeof__(t + (i++, 0)) c2; printf("%d\n", i);
  __typeof__(i + (i++, 0)) c3; printf("%d\n", i);
  __alignof__(__typeof__(t + (i++, 0))); printf("%d\n", i);
  sizeof(__typeof__(t + (i++, 0))); printf("%d\n", i);
  s = sizeof(__typeof__(b[i++ - 4])); printf("%d %d\n", i, s);
  s = sizeof(int[i++]); printf("%d %d\n", i, s);
  s = sizeof(int (*)[i++]); printf("%d %d\n", i, s);
  (void)(int (*)[i++])0; printf("%d\n", i);
  __typeof__((n++, b)) c4; printf("%d\n", n);
  typedef __typeof__((n++, b)) T; printf("%d\n", n); T c5; printf("%d\n", n);
  __typeof__(int[i++]) c6; printf("%d %d\n", i, (int)sizeof c6);
  _Generic((int(*)[i++])0, default: 0); printf("%d\n", i);
  s = _Alignof(int[i++]); printf("%d\n", i);
  sizeof(sizeof(int[i++])); printf("%d\n", i);
  sizeof(d[i++ - i]) + sizeof(d[(j++, 0)]); printf("%d %d\n", i, j);
  s = 0 && sizeof(d[i++]); printf("%d\n", i);
  __typeof__(b[used()]) c7; printf("%d\n", (int)sizeof c7);
  for (int (*p)[sizeof(d[(i++, 0)])] = 0; j < 3; j++); printf("%d\n", i);
}

// The type is declared in the operand, or by a cast in it.
static void types_in_operands(void) {
  int n = 3, i = 0, s; int c[2][n]; void *v = c;
  __typeof__(({ ++i; int (*p)[n] = c; p; })) t = c; printf("%d %d\n", i, (int)sizeof *t);
  s = sizeof(*({ int w[n], (*p)[n] = c; if (n == 3) goto in; ++i; in: if (n == 3) goto out; ++i; p; })); printf("%d %d\n", i, s); out:
  s = sizeof *(int (*)[++i])v; printf("%d %d\n", i, s);
  s = sizeof(__typeof__(*(int (*)[++i])v)); printf("%d %d\n", i, s);
  s = (i += 5, sizeof *(int (*)[++i]){v}); printf("%d %d\n", i, s);
  s = --(int){5} + ++(int){7}; printf("%d\n", s);
}

typedef double T[4][4] __attribute__((aligned(16))); typedef int I __attribute__((aligned(16))); typedef T TA[2]; typedef const T CT;
typedef struct { char c; } __attribute__((aligned(8))) R; typedef R RA[2] __attribute__((aligned(16))); typedef T U;
struct S { char c; T s; }; struct S2 { char c; CT s; }; struct S3 { char c; I i; }; struct S5 { char c; RA a; }; struct S6 { char c; U a; };
T g; 
static void alignments(void) {
  T l; CT *p = 0; typedef int V __attribute__((aligned(2)));
  printf("%d %d %d %d %d %d\n", (int)__alignof__(T), (int)__alignof__(const T), (int)__alignof__(CT), (int)__alignof__(struct S), (int)__alignof__(const struct S), (int)sizeof(struct S));
  printf("%d %d %d %d %d\n", (int)__alignof__(I), (int)__alignof__(struct S2), (int)__alignof__(struct S3), (int)__alignof__(RA), (int)__alignof__(struct S5));
  printf("%d %d %d %d %d %d\n", (int)__alignof__(g), (int)__alignof__(l), (int)__alignof__(*p), (int)__alignof__(U), (int)__alignof__(struct S6), (int)__alignof__(V));
  printf("%d %d %d %d\n", (int)__alignof__(T[2]), (int)_Alignof(T), (int)__alignof__(g[1]), (int)__alignof__(((struct S *)0)->s));
}

struct In { char a[3], b[5]; }; struct A { int n; struct In in[2]; char mid[4]; struct In last; }; struct F { int n; char c[]; } fl = {1, "01234"}; struct F none = {1};
struct One { int n; char c[1]; }; struct Four { int n; char c[4]; int after; }; union U { struct { char vi[8], pi[16]; }; char all[28]; };
struct A object; char s[10]; int m[3][4]; struct Deep { int k; struct One o; } deep;
// In a trailing array behind an unknown pointer more can follow.
#define S(p) printf(#p " %ld %ld %ld %ld\n", (long)__builtin_object_size(p, 0), (long)__builtin_object_size(p, 1), (long)__builtin_object_size(p, 2), (long)__builtin_object_size(p, 3))
int main(int argc, char **argv) {
  countof();
  operands(), types_in_operands(), alignments();
  // For clang the lower bound is 0.
  printf("%d %d\n", (int)__builtin_object_size(fl.c, 0), (int)__builtin_object_size(&fl.c[1], 1));
  struct A *a = &object; struct A *pa = (struct A *)argv; struct One *o = (void *)argv; struct Four *f = (void *)argv; union U *u = (void *)argv; struct F *pf = (void *)argv; struct Deep *d = (void *)argv; char **pp = argv;
  S(s); S(s + 3); S(&s[4]); S(&s[10]); S(s + 11); S(s - 1); S(&object); S(&object.n); S(object.in); S(&object.in[1]); S(object.in[1].a); S(object.in[0].b + 1); S(&object.in[1].b[2]); S(object.mid); S(object.last.b); S((char *)&object + 5);
  S((char *)object.mid + 1); S((int *)&object.in[1]); S(m); S(m[1]); S(&m[1][2]); S(m + 1); S(&m[2]); S((void *)&object.last.a[1]); S("hello"); S(&"hello"[1]); S((char *)(void *)&object.n + 1);
  S(pa); S(pa + 1); S(&pa->n); S(pa->in); S(pa->in[1].a); S(pa->mid); S(&pa->mid); S(pa->last.a); S(pa->last.b); S(&pa->last.b[1]); S(&pa->last); S(pa[1].mid); S((*pa).last.b); S(&pa->in[0].b[1]); S(pa->in[1].b);
  S(o->c); S(&o->c); S(&o->c[0]); S(f->c); S(&f->after); S(u->all); S(u->vi); S(u->pi); S(pf->c); S(&pf->c); S(pf->c + 1); S(none.c); S(&fl); S(deep.o.c); S(d->o.c); S(&d->o); S(argv); S(*pp); S(&argc); S(s + argc); S(main); S(0);
}
