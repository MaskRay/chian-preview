// Each number except 0 becomes true in an enumeration with the type bool.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
enum F : bool { No, Yes };
F f1(int x) { return static_cast<F>(x); }
F f2(double x) { return (F)x; }
F f3(void *p) { return F(p != nullptr); }
enum class SF : bool { a, b };
SF f4(unsigned long long x) { return SF(x); }
struct Bits {
  F f : 1;
  F g;
};
template <class T> struct TE {
  enum E : T { Z, O };
  static E of(int x) { return static_cast<E>(x); }
};
// The conversion to the fixed underlying type is a promotion, and better than the one to int.
int g(int) { return 1; }
int g(bool) { return 2; }
int h(long) { return 1; }
int h(bool) { return 2; }
int main() {
  printf("%d %d %d\n", g(Yes), h(Yes), g(+Yes));
  printf("%d %d %d %d %d %d ", f1(2), f1(256), f1(0), f2(0.5), f2(0), (int)f4(1ull << 40));
  Bits b{static_cast<F>(4), F(2)};
  printf("%d %d %d %d %d\n", b.f, b.g, TE<bool>::of(6), TE<char>::of(6), (int)F(6));
}
