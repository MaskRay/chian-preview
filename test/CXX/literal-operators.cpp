// Suffixes of literals that a program defines.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
#include <cstddef>

namespace kinds {
struct Len {
  long double m;
};
constexpr Len operator""_km(long double x) { return {x * 1000}; }
constexpr Len operator""_km(unsigned long long x) { return {(long double)x * 1000}; }
int operator"" _raw(const char *s) {
  int n = 0;
  while (s[n])
    ++n;
  printf("%s:", s);
  return n;
}
template <char... C> int operator""_t() {
  char s[] = {C..., 0};
  printf("%s ", s);
  return sizeof...(C);
}
int operator""_s(const char *s, size_t n) { return n * 100 + s[0]; }
int operator""_s(const wchar_t *s, size_t n) { return n * 1000 + s[0]; }
int operator""_s(char c) { return c; }
int operator""_s(char16_t c) { return c * 2; }
constexpr unsigned long long operator""_bin(unsigned long long v) { return v * 2; }
static_assert(21_bin == 42);
static_assert((1_km).m == 1000);
namespace lib {
inline namespace lits {
struct S {
  const char *p;
  size_t n;
};
S operator""_S(const char *p, size_t n) { return {p, n}; }
} // namespace lits
} // namespace lib
template <class T> T twice(T x) { return x * T(2_bin); }
struct V {
  int v;
  friend V operator""_v(unsigned long long);
};
V operator""_v(unsigned long long x) { return {(int)x}; }
V operator""_v(unsigned long long);
int (*pf)(const char *) = operator""_raw;
#define PR "d"
int run() {
  using namespace lib::lits;
  printf("%g %g %g\n", (double)(1.5_km).m, (double)(3_km).m, (double)(0x10_km).m);
  printf("%d ", 123_raw);
  printf("%d ", 0x1'fp3_raw);
  printf("%d ", 1.5e+3_raw);
  printf("%d\n", 1'000_t);
  printf("%d %d %d %d %d\n", "ab"_s,
         "ab"
         "cd"_s,
         L"xy"_s, 'c'_s, u'c'_s);
  lib::S s = "he\0llo"_S;
  printf("%d %s %" PR " %d %d\n", (int)s.n, s.p, 5, (int)twice(4L), (12_v).v);
  printf("%d %d %d\n", R"(raw)"_s, operator""_s('q'), pf("abc"));
  return 0;
}
} // namespace kinds

namespace templates {
template <bool, class T> struct If {};
template <class T> struct If<true, T> {
  typedef T type;
};
template <char... C> constexpr typename If<sizeof...(C) == 2, int>::type operator""_t() { return 2; }
template <char... C> constexpr typename If<(sizeof...(C) > 2), int>::type operator""_t() { return 100; }
int operator""_t(long double) { return 200; }
template <class T, T... C> int operator""_c() {
  T s[] = {C...};
  return s[0] * 10 + sizeof...(C);
}
int operator""_c(char c) { return c; }
int run() {
  printf("%d %d %d %d %d %d\n", 45_t, 4567_t, 2.0_t, "abc"_c, L"\x101"_c, 'a'_c);
  return 0;
}
} // namespace templates

// The exponent of a hexadecimal number begins with p, and its digits are decimal.
namespace hexadecimal {
int operator""_f(long double x) { return x * 100; }
int operator""_r(const char *s) { return printf("%s ", s); }
int operator""_e1(unsigned long long) { return 1; }
int operator""_e1(long double) { return 2; }
int run() {
  int length = 0x1.ap3_r + 0XA.Bp+1_r + 0x1e_r + 1e+1_r + 0x1p3_r;
  return printf("%d %d %d %d %d %d\n", 0x1.ap3_f, 0x.8P+1_f, 0xc.ffp-2_f, length, 0xe_e1, 1._e1);
}
} // namespace hexadecimal

int main() {
  hexadecimal::run();
  printf("kinds %d\n", kinds::run());
  printf("templates %d\n", templates::run());
}
