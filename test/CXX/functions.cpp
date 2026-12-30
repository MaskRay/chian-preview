// Namespaces, references, overloading and casts, against clang; also the names of the symbols.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
namespace a {
int f(int x) { return x + 1; }
int f(double) { return 2; }
int f(const char *) { return 3; }
int f(void *) { return 4; }
int f(bool, int) { return 5; }
int f(long, long, ...) { return 6; }
int f(int &x, const int &y) { x += y; return x; }
namespace b {
struct S { int x, y; };
enum E { e0, e1, e2 = 7 };
enum class C : unsigned char { red, green = 5, blue };
int g(S s) { return s.x * s.y; }
}
inline namespace v1 {
int h(const b::S &s, b::E e, b::C c) { return s.x + e + int(c); }
}
}
namespace { int hidden(int *const *p, const volatile char *q) { return **p + *q; } }
static int counter = 0;
static int next(int by = 1, int *out = nullptr) { counter += by; if (out) *out = counter; return counter; }
int &pick(bool b, int &x, int &y) { return b ? x : y; }
int over(int &) { return 1; }
int over(const int &) { return 2; }
int over(int &&) { return 3; }
int ptr(int *) { return 1; }
int ptr(const int *) { return 2; }
int chars(char) { return 1; }
int chars(int) { return 2; }
int chars(unsigned) { return 3; }
int chars(wchar_t) { return 4; }
int chars(char16_t) { return 5; }
typedef int (*Fn)(int, int);
int apply(Fn f, int x, int y) { return f(x, y); }
int add(int x, int y) noexcept { return x + y; }
int add(double x, double y) { return int(x * y); }
int apply2(int (&f)(int, int), int n) { return f(n, n); }
int arr(int (&a)[4]) { int s = 0; for (int i = 0; i != 4; ++i) s += a[i]; return s; }
const int size = 6;
extern const int visible;
const int visible = 9;
int &global_ref = counter;
inline int twice(int x) { return 2 * x; }
using namespace a::b;
using a::f;
using Int = int;
// Internal functions have no C linkage, and those in unnamed namespaces are not internal.
extern "C" { static int linkage(int x) { return x; } static int linkage(long x) { return x + 1; } int (*first_linkage)(int) = linkage; static int renamed() { return 5; } int other_name() __attribute__((alias("_ZL7renamedv"))); } namespace { extern "C" int in_unnamed(int x) { return linkage(x) + linkage(3l); } }
int main() {
  printf("%d %d %d\n", in_unnamed(2), first_linkage(3), other_name());
  int x = 3, y = 4;
  const int k = 5;
  printf("%d %d %d %d %d %d\n", f(1), f(1.5), f("s"), f(&x), f(true, 1), f(1L, 2L, 3));
  printf("%d %d\n", f(x, y), x);
  S s = {6, 7};
  printf("%d %d %d\n", a::b::g(s), a::h(s, e2, C::blue), a::v1::h(s, E::e1, C::green));
  int *p = &x;
  printf("%d\n", hidden(&p, "a"));
  int out;
  printf("%d %d ", next(), next(10));
  next(1, &out);
  printf("%d %d\n", out, global_ref);
  pick(true, x, y) = 100;
  pick(false, x, y) += 11;
  (x = 8) += 2;
  (x > y ? x : y)++;
  ++(++x);
  printf("%d %d\n", x, y);
  printf("%d %d %d %d\n", over(x), over(k), over(5), over(static_cast<int &&>(x)));
  printf("%d %d %d\n", ptr(&x), ptr(&k), ptr(nullptr == nullptr ? &k : &k));
  printf("%d %d %d %d %d %d\n", chars('a'), chars(1), chars(1u), chars(L'a'), chars(u'a'), chars(short(1)));
  printf("%d %d %d\n", apply(add, 3, 4), apply(&add, 5, 6), apply2(add, 9));
  int a4[4] = {1, 2, 3, 4}, sized[size];
  printf("%d %d %d\n", arr(a4), int(sizeof sized), int(sizeof(x == y)));
  const int &t = 5;
  const double &d = x;
  int &&r = 7;
  r++;
  printf("%d %g %d %d\n", t, d, r, visible);
  bool b = x && y;
  Int z(12), w{13};
  printf("%d %d %d %d %d\n", b, z, w, Int(3.9), twice(4));
  long l = reinterpret_cast<long>(&x);
  printf("%d\n", *reinterpret_cast<int *>(l) == x);
  const int *cp = &x;
  *const_cast<int *>(cp) = 77;
  { using namespace a; printf("%d\n", f(2) + x); }
  int i = 0;
  for (int i = 0, *q = &x; i < 3; ++i) *q += i;
  i = 1, x += i;
  printf("%d %d\n", x, i);
  return 0;
}
