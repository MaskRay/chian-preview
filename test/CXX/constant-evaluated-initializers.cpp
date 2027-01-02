// The initializer of a local variable that is usable in constant expressions is evaluated as a constant if it is one:
// the object has the same value as the name.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t output
extern "C" int printf(const char *, ...);
constexpr int f(int i) { return __builtin_is_constant_evaluated() ? i + 100 : i; }
int at(const int &r) { return *&r; }
int global = 3;
const int other = 5;
struct S { const int m = f(1); int n = f(2); };
enum E : int { zero, one };

void constants(int x) {
  const int a = f(1);
  const int b = a + f(2);
  const int c = f(x);          // not constant
  const int d = (f(3), x);     // not constant
  const volatile int e = f(4); // not usable in constant expressions
  const E g = E(f(0) != 0);
  int h = f(5);
  const double i = f(6);
  printf("%d %d %d %d %d %d %d %g\n", at(a), at(b), at(c), at(d), e, *&g, h, *&i);
  printf("%d %d\n", [&] { return at(a); }(), [=] { return at(b); }());
}
void parts() {
  const int a[2] = {f(1), f(2)};
  const S s;
  static const int b = f(3);
  static int c = f(4);
  thread_local const int d = f(5);
  printf("%d %d %d %d %d %d %d\n", at(a[0]), a[1], at(s.m), s.n, at(b), c, at(d));
  for (int i = 0; i != 2; ++i) {
    const int j = f(6), k = f(i);
    printf("%d %d ", at(j), at(k));
  }
  if (const int l = f(7); at(l) > 100)
    printf("if\n");
}
template <class T> void references(T x) {
  const T &a = f(0) ? global : other;
  T &b = f(0) ? global : x; // refers to `global`, a constant
  T &c = f(0) ? x : global; // `x` is none, so f(0) is 0
  static const T &d = f(0) ? global : other;
  printf("%d %d %d %d\n", a, b, c, d);
}
int main() {
  constants(9);
  parts();
  references(7);
}
