// The size of what an argument with a call points to is known after the call is inlined, as with clang.
// RUN: clang -w -O2 %s -o %t.ref && lamvil -w -fno-clang -verify -O2 %s -o %t
// RUN: %t.ref > %t.expected; %t | diff %t.expected -
int printf(const char *, ...);
#define SIZE(mode) __attribute__((pass_object_size(mode)))
#define SIZE_OF(p, mode) ((int)__builtin_object_size(p, mode))
static int calls;
static char *same(char *p) { calls++; return p; }
struct Big { long a[4]; };
static int big(struct Big b, char *const SIZE(0) p, int i, const char *const SIZE(1) q) { return SIZE_OF(p, 0) * 100 + SIZE_OF(q, 1) + b.a[1] + i; }
static int many(int a, int b, int c, int d, int e, int f, int g, char *const SIZE(0) p) { return SIZE_OF(p, 0) + g; }
static int least(char *const SIZE(2) p) { return SIZE_OF(p, 2); }
static int least_member(char *const SIZE(3) p) { return SIZE_OF(p, 3); }
static int first(char *const SIZE(0) p, char *q) { return SIZE_OF(p, 0); }

int main(int argc, char **argv) {
  char b[8], c[20], *p = c;
  struct Big g = {{1, 2, 3, 4}};
  printf("%d %d\n", big(g, same(b) + 1, argc, same(c)), many(1, 2, 3, 4, 5, 6, 7, same(c + 2)));
  printf("%d %d %d\n", least(same(b)), least_member(same(b)), first(0, 0));
  printf("%d\n", first(argc ? same(b) : same(c), 0));
  printf("%d\n", first(p++, 0));
  // Each argument is evaluated once.
  printf("%d calls\n", calls);
}
