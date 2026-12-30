// A string literal with a suffix as the argument of a template: an object of a class that is made of it.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
typedef decltype(sizeof 0) size_t;
template <size_t N> struct Fixed {
  char text[N]{};
  constexpr Fixed(const char (&s)[N]) {
    for (size_t i = 0; i != N; ++i)
      text[i] = s[i];
  }
};
struct Any {
  int n;
  constexpr Any(const char *s) : n(0) {
    while (s[n])
      ++n;
  }
};
struct Wide {
  int n;
  constexpr Wide(const wchar_t *s) : n(s[0]) {}
};
template <Fixed S> constexpr auto operator""_f() { return S; }
template <Fixed S> int operator""_p() { return printf("%s %d ", S.text, (int)sizeof(S)); }
template <Any A> int operator""_a() { return A.n; }
// Before the function that takes the characters, but only if the class can be made.
template <Wide A> int operator""_w() { return A.n; }
int operator""_w(const char *, size_t n) { return -int(n); }
template <Any A> int operator""_b() { return A.n; }
int operator""_b(const char *, size_t n) { return -int(n); }
template <class T> int in_template(T t) { return "xyz"_a + t; }
static_assert("ab"_f.text[1] == 'b' && sizeof("abc"_f) == 4);
int main() {
  printf("%d\n", "hello"_p);
  printf("%d %d %d %d %d %d\n", "four"_a, "four"_w, L"four"_w, "four"_b, in_template(1),
         "a"
         "b"_a);
}
