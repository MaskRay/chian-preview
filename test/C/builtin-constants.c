// Where __builtin_strlen of a constant string is an integer constant expression, as in clang.
// RUN: clang -fsyntax-only -w %s
// RUN: lamvil -fsyntax-only -w -fno-clang %s

static const char ca[] = "abc";
static char ma[] = "abc";
static const char *cp = "abc";
static const char *const cpc = "abc";
static const char list[] = {'a', 'b', 0};
static const struct { char s[8]; const char *p; } st = {"ab", "abcd"};

// As the kernel's __is_constexpr: whether `x` is an integer constant expression.
#define IS_CONSTEXPR(x) (sizeof(int) == sizeof(*(8 ? (void *)((long)(x) * 0l) : (int *)8)))
#define LENGTH(x, n) _Static_assert(IS_CONSTEXPR(__builtin_strlen(x)) && __builtin_strlen(x) == n, "")
#define NO_CONSTANT(x) _Static_assert(!IS_CONSTEXPR(__builtin_strlen(x)), "")

void constants(int n) {
  LENGTH(ca, 3);
  LENGTH(ca + 1, 2);
  LENGTH(&ca[2], 1);
  LENGTH(cpc, 3);
  LENGTH(list, 2);
  LENGTH(st.s, 2);
  LENGTH(st.p, 4);
  LENGTH((char *)ca, 3);
  NO_CONSTANT(ma);
  NO_CONSTANT(cp);
  static unsigned long initialized = __builtin_strlen(ca);
  static char bound[__builtin_strlen(cpc) + 1];
  switch (n) { case __builtin_strlen(list): break; }
}

// clang reads no signed char or unsigned char here.
static const signed char sc[] = "abc";
NO_CONSTANT((const char *)sc);
