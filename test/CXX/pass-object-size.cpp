// RUN: %S/Inputs/compare.sh %s %t output
// pass_object_size for overloads, members, templates and lambdas.
extern "C" int printf(const char *, ...);
#define SIZE(mode) __attribute__((pass_object_size(mode)))
#define INLINE __attribute__((always_inline))
#define SIZE_OF(p, mode) ((int)__builtin_object_size(p, mode))

// A better conversion counts more than the size.
static int f(void *const SIZE(0) p) { return SIZE_OF(p, 0); }
static int f(void *p, unsigned long n) { return 100 + n; }
static int f(const char *p) { return -1; }
static int f(int *p) { return -2; }
static int f(int *const SIZE(0) p) { return SIZE_OF(p, 0); }
int (*address)(int *) = f;

struct S {
  int n;
  INLINE S(void *const SIZE(0) p) : n(SIZE_OF(p, 0)) {}
  INLINE int member(void *const SIZE(0) p, int x = 5) { return SIZE_OF(p, 0) + x; }
  static INLINE int ofClass(char *const SIZE(1) p) { return SIZE_OF(p, 1); }
  INLINE int operator()(char *const SIZE(0) p) const { return SIZE_OF(p, 0); }
};
template <class T> INLINE int instance(T *const SIZE(0) p, int x) { return SIZE_OF(p, 0) + sizeof(T) + x; }

int main() {
  char b[8];
  int i[3];
  short h[5];
  printf("%d %d %d %d %d\n", f(h), f(h, 3), f(b), f(i), address(i));
  S s(b);
  printf("%d %d %d %d %d\n", s.n, s.member(b), s.member(b, 1), S::ofClass(b + 2), s(b));
  auto lambda = [](void *const SIZE(0) p) INLINE { return SIZE_OF(p, 0); };
  printf("%d %d %d\n", instance(b, 1), instance(i, 2), lambda(i));
}
