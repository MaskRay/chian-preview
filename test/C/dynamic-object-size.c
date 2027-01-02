// The sizes that __builtin_dynamic_object_size computes at run time, against clang.
// RUN: clang -w -O2 -DREF=1 %s -o %t.ref && lamvil -w -fno-clang -verify -O2 -DREF=0 %s -o %t
// RUN: %t.ref > %t.expected; %t | diff %t.expected -
int printf(const char *, ...);
char *strcpy(char *, const char *), *strcat(char *, const char *), *strncpy(char *, const char *, unsigned long);
void *memcpy(void *, const void *, unsigned long), *memmove(void *, const void *, unsigned long), *memset(void *, int, unsigned long);
void *malloc(unsigned long), *calloc(unsigned long, unsigned long);
#define SIZE(p, mode) ((long)__builtin_dynamic_object_size(p, mode))
#define SHOW(p) printf("%d: %ld %ld\n", __LINE__, SIZE(p, 0), SIZE(p, 2))
// Where clang knows more: a size that lamvil leaves unknown.
#define UNKNOWN(p) if (!REF && (SIZE(p, 0) != -1 || SIZE(p, 2) != 0)) printf("%d: known\n", __LINE__)
__attribute__((alloc_size(1), noinline)) void *one(int n) { return malloc(n < 0 ? 0 : n); }
__attribute__((alloc_size(1, 2), noinline)) void *two(unsigned long n, unsigned long m) { return calloc(n, m); }
char global[40];
static __attribute__((noinline)) void use(void *p) { __asm__ volatile("" : : "r"(p) : "memory"); }

static __attribute__((noinline)) void heap(unsigned long n, long i) {
  char *p = malloc(n);
  SHOW(p), SHOW(p + i), SHOW(p + i - 20), SHOW(p + 8);
  printf("%ld\n", (long)__builtin_object_size(p + i, 0));
  use(p);
}

static __attribute__((noinline)) void declared(int n, long i) {
  int *p = one(n);
  SHOW(p), SHOW(p + i);
  char *c = calloc(n, 8), *d = two(n, 6), *e = two(7, n);
  SHOW(c + i), SHOW(d), SHOW(e + i);
  UNKNOWN(two(n, n));
  use(p), use(c), use(d), use(e);
}

static __attribute__((noinline)) void objects(int n, long i) {
  char local[24], variable[n];
  SHOW(local + i), SHOW(global + i), SHOW(variable), SHOW(variable + i), SHOW(n > 20 ? local + i : global);
  use(local), use(variable);
}

static __attribute__((noinline)) void joined(int n, long i) {
  char *p;
  if (n > 20)
    p = malloc(n), use("more");
  else
    p = one(n + 1), use("less");
  SHOW(p), SHOW(p + i);
  char *q = n & 1 ? p + 1 : global + i;
  SHOW(q);
  use(p);
  for (int k = 0; k != n; ++k)
    p += 1;
  UNKNOWN(p);
  use(p);
}

// A phi in a loop that the loop does not carry on.
static __attribute__((noinline)) void repeated(int n) {
  for (int k = 0; k != 3; ++k) {
    char *p;
    if (k & 1)
      p = malloc(n + k), use("more");
    else
      p = one(n + 2 * k), use("less");
    SHOW(p + k);
    use(p);
  }
}

// A null pointer has no size, but what else a pointer can be has one. clang says -1 for both.
static __attribute__((noinline)) void overflowing(unsigned long n) {
  unsigned long bytes;
  char *p = __builtin_mul_overflow(n, 4, &bytes) ? 0 : malloc(bytes);
  use("between");
  if (!REF && (SIZE(p, 0) != (long)bytes || SIZE(p, 2) != (long)bytes))
    printf("%d: not the size of the allocation\n", __LINE__);
  use(p);
}

// A pointer that is stored and loaded again is known once the store is found.
struct Holder { char *data; };
static __attribute__((noinline)) void stored(struct Holder *h, unsigned long n, const char *from) {
  h->data = malloc(n + 8);
  __builtin_memcpy(h->data, from, 4);
  SHOW(h->data), SHOW(h->data + 4);
  use(h->data);
}

// strcpy and the like return their first argument.
static __attribute__((noinline)) void returned(unsigned long n) {
  char local[24], *p = malloc(n);
  SHOW(strcpy(local, "ab")), SHOW(strcat(strcpy(p, "cd"), "e")), SHOW((char *)memcpy(p + 2, global, 4));
  SHOW((char *)memset(local + 3, 0, 5)), SHOW(strncpy(p, global, n)), SHOW((char *)memmove(p + 1, p, 3));
  use(local), use(p);
}

static __attribute__((noinline)) void passed(char *const __attribute__((pass_dynamic_object_size(0))) p) { SHOW(p); }

int main(int argc, char **argv) {
  for (long i = -4; i <= 60; i += 16) {
    heap(argc * 32, i), declared(argc * 12, i), objects(argc * 16, i), objects(argc * 30, i);
    joined(argc * 10, i), joined(argc * 25, i);
    repeated(argc * 32 + i), overflowing(argc * 8);
    struct Holder h;
    stored(&h, argc * 24, global), returned(argc * 40);
    char *p = malloc(argc * 50);
    passed(p + i), passed(global + i);
    use(p);
  }
}
