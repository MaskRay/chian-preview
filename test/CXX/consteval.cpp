// Calls of consteval functions are constants and leave no symbol; constinit variables have
// their values before the program starts.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
#include <concepts>
extern "C" int printf(const char *, ...);

constexpr int helper(int x) { return x + 1; }
consteval int square(int x) { return helper(x) * x; }
consteval int when() { return __builtin_is_constant_evaluated() ? 1 : 2; }
consteval void nothing() {}
template <std::integral T> consteval T twice(T x) { return x + x; }
extern const int global = 5;
consteval const int &ref() { return global; }

struct P {
  int a;
  const char *s;
  consteval P(int a, const char *s) : a(a), s(s) {}
  constexpr P(const P &) = default;
  consteval int get() const { return a; }
};
consteval P make(int a) { return P(square(a), "make"); }

struct Format {
  const char *s;
  int n = 0;
  consteval Format(const char *p) : s(p) {
    while (p[n])
      ++n;
  }
};
template <class... A> int format(Format f, A... a) { return f.n * 10 + sizeof...(a); }

constinit int number = square(3);
constinit const char *text = "abc";
constinit thread_local int local = 4;
struct S {
  static inline constinit int member = square(4);
};

int main() {
  P p = make(3);
  constexpr P q(1, "q");
  auto lambda = [](int x) consteval { return x * 3; };
  auto generic = [](auto x) consteval { return x * 4; };
  static constinit int in_function = twice(6);
  nothing();
  printf("%d %d %s %d %d\n", square(5), p.a, p.s, q.get(), when());
  printf("%d %d %d\n", &ref() == &global, format("hello", 1, 2), lambda(4) + generic(5));
  printf("%d %s %d %d %d\n", number, text, local, S::member, in_function);
}
