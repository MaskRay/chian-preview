// Operators with pass_object_size, and the order in which their operands are evaluated.
// RUN: clang++ -std=c++20 -w -O2 %s -o %t.ref && lamvil++ -std=c++20 -w -fno-clang -O2 %s -o %t
// RUN: %t.ref > %t.expected; %t | diff %t.expected -
extern "C" int printf(const char *, ...);
#define SIZE __attribute__((pass_object_size(0)))
#define INLINE __attribute__((always_inline)) inline
#define SIZE_OF(p) ((int)__builtin_object_size(p, 0))
static inline char *same(char *p, int i) { printf("arg%d ", i); return p; }
struct S {
  int n = 0;
  INLINE int operator<<(char *const SIZE p) { return SIZE_OF(p); }
  INLINE S &operator=(char *const SIZE p) { n = SIZE_OF(p); return *this; }
  INLINE S &operator+=(char *const SIZE p) { n += SIZE_OF(p); return *this; }
  INLINE int operator[](char *const SIZE p) { return SIZE_OF(p); }
  INLINE int operator==(char *const SIZE p) const { return SIZE_OF(p); }
};
static S s;
static inline S &object() { printf("object "); return s; }
static int operator-(const S &, char *const SIZE p) { return SIZE_OF(p); }
static S &operator-=(S &s, char *const SIZE p) { s.n -= SIZE_OF(p); return s; }
static int operator*(char *const SIZE p, const S &) { return SIZE_OF(p); }
int main() {
  char b[8];
  printf("%d\n", object() << same(b, 1) + 1);
  object() = same(b, 2); printf("%d\n", s.n);
  object() += same(b, 3) + 3; printf("%d\n", s.n);
  printf("%d\n", object()[same(b, 4) + 2]);
  printf("%d\n", object() == same(b, 5));
  printf("%d\n", object() - same(b, 6));
  object() -= same(b, 7) + 7; printf("%d\n", s.n);
  printf("%d\n", same(b, 8) + 4 - 4 == nullptr);
  printf("%d\n", same(b, 9) * object());
  s = b; printf("%d\n", s.n);
}
