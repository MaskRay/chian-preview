// Where __builtin_strlen and __builtin_constant_p of constant objects are constants, as in clang.
// RUN: clang -fsyntax-only -w %s
// RUN: lamvil -fsyntax-only -w -fno-clang %s
// RUN: clang++ -fsyntax-only -w -x c++ %s
// RUN: lamvil++ -fsyntax-only -w -fno-clang -x c++ %s

static const char ca[] = "abc";
static char ma[] = "abc";
static const char *cp = "abc";
static const char *const cpc = "abc";
static const char list[] = {'a', 'b', 0};
static const struct { char s[8]; const char *p; } st = {"ab", "abcd"};
const int ci = 2;

#ifdef __cplusplus
void folded(void) {
  static_assert(__builtin_constant_p(__builtin_strlen(ca)), "");
  static_assert(__builtin_constant_p(__builtin_strlen(st.p + 1)), "");
  static_assert(__builtin_constant_p(ca[0]), "");
  static_assert(!__builtin_constant_p(__builtin_strlen(ma)), "");
  static_assert(!__builtin_constant_p(__builtin_strlen(cp)), "");
}
static_assert(__builtin_constant_p(ci + ca[1]), "");
#else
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

_Static_assert(__builtin_constant_p(__builtin_strlen(ca)), "");
_Static_assert(__builtin_constant_p(ci + ca[1]), "");
_Static_assert(!__builtin_constant_p(ma[0]), "");
#endif
