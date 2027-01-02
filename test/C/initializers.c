// Initializers of static and local objects, against clang.
// RUN: clang -w %s -o %t.ref -lm
// RUN: lamvil -w -fno-clang -verify %s -o %t.O0 -lm && lamvil -w -fno-clang -verify -O2 %s -o %t.O2 -lm
// RUN: %t.ref > %t.expected; %t.O0 | diff %t.expected - && %t.O2 | diff %t.expected -
#include <stdio.h>
#include <stddef.h>
#include <wchar.h>
struct P { int x, y; }; struct Q { struct P p[3]; char name[8]; const char *s; union { int i; double d; } u; }; 
struct Q g = {.p[1] = {3, 4}, .p[2].y = 9, .name = "hey", .s = "str" + 1, .u.d = 2.5}; int arr[] = {[5] = 1, 2, [0] = 7, 8}; int *ip = &arr[3]; char *cp = (char *)&g + offsetof(struct Q, name); long diff = (long)&((struct Q *)0)->u; 
static const char page[(1 << 21) + 1] = "page";
int (*fn)(const char *, ...) = printf; const wchar_t ws[] = L"w\u00e9"; unsigned short u16[] = u"\U0001F600"; char multi[2][3][2] = {{{1, 2}, {3}}, {{4}, 5, 6}}; struct Flex { int n; int d[]; } fl = {2, {11, 22}}; struct P *pp = &(struct P){5, 6}; double dd = 1 / 3.0; float fa[3] = {1, 2.5}; _Bool bb = 5; char esc[] = "a\0b\x41\101"; struct P pa[] = {{1}, {2, 3}, 4, 5};
// What const variables and strings contain.
const int five = 5, small[] = {1, 2}; const double two = 2; int *const at = &arr[1]; const struct { int a, b[2]; const char *s; } k = {1, {2, 3}, "in k"};
int *from = at, letter = "abc"[1], parts[] = {five, small[1], k.b[1]}; double quarter = two / 8; const char *inner = k.s;
static int cnt(void) { static int n = 3; return n++; } int big[100] = {[50 ... 60] = 3};
// Ranges whose values are neither numbers nor addresses of objects.
struct R { struct P p[5]; } range = {.p = {[0 ... 4] = (struct P){.y = 2}}};
static int jump(int i) { static const void *const to[] = {[0 ... 3] = &&some, [4] = &&last}; goto *to[i]; some: return 1; last: return 2; }
static int locals(int n) { struct P p[] = {[0 ... 2] = (struct P){n, 7}, [1].y = n}; return p[0].y + 10 * p[1].y + 100 * p[2].x; }
// clang limits the amount of a shift.
enum { Shifted = 1 << 32, Backwards = 8 >> -2, None = 0 << 1000 };
long shifts[] = {1 << 40, 1 << -1, 7 >> 99, 1ul << 64, Shifted, Backwards, None};
// A number that does not fit becomes the nearest one, that of NaN is 0.
static signed char tiny = 1e3;
static int large = 3e9, sum = (int)-1e30L + 1, no_number = __builtin_nan("");
static unsigned negative = -1.0;
static unsigned long all = __builtin_inf();
enum { Largest = (int)3e9 };
// The quotient that does not fit wraps around.
static int quotient = (-2147483647 - 1) / -1, left_over = (-2147483647 - 1) % -1;
enum { Wrapped = (-2147483647 - 1) / -1 };

// GNU: the value of a const object is a constant.
struct Copy { int a; const char *p; };
extern const struct Copy later; const struct Copy first = {3, "g"}, later = {6, "l"};
struct Copy copied = first, copied_later = later; struct { struct Copy s[2]; int b; } copies = {{first, {4, "u"}}, 5};
const union { int i; float f; } copied_union = {.f = 1.5f}; __typeof__(copied_union) second_union = copied_union;
// Also that of a part of it.
const struct { int i; struct Copy s, a[3]; struct { int i, j; } zero[2]; } whole = {1, {2, "two"}, {[1] = {3, "three"}, {4, "four"}}};
struct Copy parts_of_whole[] = {whole.s, whole.a[1], *(whole.a + 2), *&first, whole.a[0]}; __typeof__(whole.zero[0]) zero_part = whole.zero[1];
typedef int V4 __attribute__((vector_size(16)));
const V4 vector = {1, 2, 3, 4}, vector_copy = vector; const struct { int i; V4 v[2]; } with_vectors = {1, {vector, {5, 6}}};
V4 copied_vectors[] = {vector_copy, with_vectors.v[0], with_vectors.v[1]};
struct Copy variable = {1, "m"};
static void copy(int n) {
  static const struct Copy s = {7, "x"}; static struct Copy t = s; const struct Copy dynamic = {n, "d"};
  struct Copy a[4] = {s, dynamic, variable, {9, "nine"}}; t.a++, variable.a++;
  printf("%d%s %d%s %d%s %d%s %d%s %g\n", copied.a, copied.p, copied_later.a, copied_later.p, copies.s[0].a, copies.s[0].p, copies.s[1].a, copies.s[1].p, t.a, t.p, second_union.f);
  for (int i = 0; i < 4; i++) printf("%d%s ", a[i].a, a[i].p);
  for (int i = 0; i < 5; i++) printf("%d%s ", parts_of_whole[i].a, parts_of_whole[i].p ? parts_of_whole[i].p : "null");
  printf("%d ", zero_part.i + zero_part.j);
  for (int i = 0; i < 12; i++) printf("%d%c", copied_vectors[i / 4][i % 4], " \n"[i == 11]);
}

// Later initializers replace addresses: nothing of those may stay in the object.
int target_1, target_2;
struct Addresses { struct { int *p; long x; } s; int *t[4]; } replaced[] = {
    {.s = {&target_1, 1}, .s = {.x = 2}, .t = {[0 ... 3] = &target_2}, .t[2] = 0},
    {.t = {[3] = &target_1, [1] = &target_2}, .s.p = &target_1, .s.p = 0, .t[3] = &target_2},
    [3] = {{&target_1, 1}}, [2] = {{&target_2, 2}, {&target_1, &target_1, 0, &target_2}}, [3].s.p = 0, [3].s.x = 7};
union { int *p; char c[8]; } shared = {.p = &target_1, .c = {1, 2}};
void showAddresses(void) {
  for (int i = 0; i < 4; i++) {
    printf("%d %ld", (replaced[i].s.p == &target_1) + 2 * (replaced[i].s.p == &target_2), replaced[i].s.x);
    for (int j = 0; j < 4; j++)
      printf(" %d", (replaced[i].t[j] == &target_1) + 2 * (replaced[i].t[j] == &target_2) + 4 * !replaced[i].t[j]);
    printf("\n");
  }
  printf("%d %d %d %d\n", shared.c[0], shared.c[1], shared.c[2], shared.c[7]);
}

// A static initializer can cast to a variably modified type, whose size it does not need.
static void variably(int n) {
  static int (*p)[n] = (int (*)[n])arr;
  static int *q = (int *)(int (*)[n])(arr + 1);
  printf("%d %d %zu ", (*p)[1], *q, sizeof *p / sizeof **p);
}

int main(void) {
  copy(1), copy(2);
  variably(3), variably(4);
  printf("%d %d %d ", quotient, left_over, Wrapped);
  for (int i = 0; i < 7; ++i) printf("%ld ", shifts[i]);
  printf("%d %d %d %d %u %lu %d\n", tiny, large, sum, no_number, negative, all, Largest);
  printf("%d %d %d %s %s %g\n", g.p[1].x, g.p[2].y, g.p[0].x, g.name, g.s, g.u.d); for (int i = 0; i < sizeof arr / 4; i++) printf("%d ", arr[i]); printf("%s %ld %d\n", cp, diff, (int)(ip - arr)); fn("%d %d %x %x %d\n", (int)sizeof ws, ws[1], u16[0], u16[1], (int)sizeof u16);
  for (int i = 0; i < 12; i++) printf("%d", ((char *)multi)[i]); printf(" %d %d %d %g %g %d %d %d %d\n", fl.d[1], pp->y, pa[2].y, dd, fa[1], bb, (int)sizeof esc, esc[3], esc[4]);
  static int twice = five * 2; printf("%d %d %d %d %d %g %s %d\n", (int)(from - arr), letter, parts[0], parts[1], parts[2], quarter, inner, twice);
  int n = cnt() + cnt(); struct Q q = {.p = {{n, 2}, {.y = n}}, .name = {'a', 'b'}, .u = {n}}; struct Q q2 = q; q.p[0].x = 0; printf("%d %d %d %s %d\n", q2.p[0].x, q2.p[1].y, q2.p[2].x, q2.name, q2.u.i); int la[6] = {n, [4] = 2}; printf("%d%d%d%d\n", la[0], la[1], la[4], la[5]); char ls[10] = "abc"; printf("%s %d\n", ls, ls[9]); const char *t[] = {"x", "yy", "zzz"}; printf("%s\n", t[n % 3]);
  int s = 0; for (int i = 0; i < 100; i++) s += big[i]; struct P arrp[2] = {q2.p[0], {.x = 1}}; printf("%d %d %d\n", s, arrp[0].y, arrp[1].x); struct P cl = n > 3 ? (struct P){1, 2} : (struct P){3, 4}; printf("%d %d\n", cl.x, (cl = arrp[1], cl).x); int z[3] = {}; printf("%d\n", z[2]); int tbl[] = {3, 1, 4, 1, 5, 9, 2, 6, 5, 3, 5, 9}; for (int i = 0; i < 12; i++) s += tbl[i] * i; printf("%d %s\n", s, __func__);
  printf("%d %d %d %d %d %d\n", range.p[4].y, range.p[2].x, range.p[0].y, jump(3), jump(4), locals(5));
  printf("%s %d %zu\n", page, page[cnt()] + page[1 << 21], sizeof page);
  showAddresses();
}
