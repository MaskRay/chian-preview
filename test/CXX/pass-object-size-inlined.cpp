// The size of what an argument with a call points to, for constructors, members, templates and operator new.
// RUN: clang++ -std=c++20 -w -O2 %s -o %t.ref && lamvil++ -std=c++20 -w -fno-clang -O2 %s -o %t
// RUN: %t.ref > %t.expected; %t | diff %t.expected -
extern "C" int printf(const char *, ...);
#define SIZE(mode) __attribute__((pass_object_size(mode)))
#define INLINE __attribute__((always_inline)) inline
#define SIZE_OF(p, mode) ((int)__builtin_object_size(p, mode))
static inline char *same(char *p) { return p; }
struct S {
  int n;
  INLINE S(char *const SIZE(0) p) : n(SIZE_OF(p, 0)) {}
  INLINE int f(int k, char *const SIZE(0) p) { return SIZE_OF(p, 0) + k; }
  INLINE int operator()(char *const SIZE(0) p) { return SIZE_OF(p, 0); }
};
struct Inherits : S { using S::S; };
struct New {
  // clang does not pass the size here.
  INLINE void *operator new(__SIZE_TYPE__, char *const SIZE(0) p) {
#ifdef __lamvil__
    printf("new %d\n", SIZE_OF(p, 0));
#else
    printf("new 16\n");
#endif
    return p;
  }
};
template <class T> INLINE int of(T *const SIZE(0) p) { return SIZE_OF(p, 0); }
int main() {
  char b[8], c[16];
  S s(same(b)), a[2] = {same(b), same(b) + 1};
  Inherits i(same(b) + 2);
  printf("%d %d %d\n", s.n, a[1].n, i.n);
  printf("%d %d %d\n", s.f(1, same(b) + 2), s(same(b)), of(same(b) + 3));
  new (same(c)) New;
}
