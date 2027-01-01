// RUN: %S/Inputs/compare.sh %s %t
// Constant expressions; the output is the same as that of clang.
extern "C" int printf(const char *, ...);
constexpr int fib(int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
constexpr int sum(const int *p, int n) { int s = 0; for (int i = 0; i != n; ++i) s += p[i]; return s; }
#if __cplusplus >= 202002L
#define VIRTUAL constexpr virtual
#define VIRTUAL2 constexpr
static_assert(__builtin_strlen("x") == 1);
#else
#define VIRTUAL virtual
#define VIRTUAL2
#endif
struct P { int x, y; constexpr P(int x, int y) : x(x), y(y) {} constexpr P operator+(const P &o) const { return {x + o.x, y + o.y}; } constexpr int norm() const { return x * x + y * y; } };
constexpr P origin{1, 2}; constexpr P two = origin + P(3, 4);
struct Table { int v[10]; char name[4]; double d; const char *s; const int *p; constexpr Table() : v(), name{'a', 'b'}, d(1.5), s("hey"), p(&v[3]) { for (int i = 0; i < 10; ++i) v[i] = fib(i); } };
constexpr Table table;
extern const Table outside; const Table outside;
constexpr int array[] = {1, 2, 3, 4};
template <int N> struct Num { static constexpr int value = N; int a[fib(N)]; };
constexpr int classify(int c) { switch (c) { case 1: case 2: return 10; case 5 ... 7: return 20; default: break; } return 30; }
constexpr unsigned gcd(unsigned a, unsigned b) { while (b) { unsigned t = a % b; a = b; b = t; } return a; }
struct Base { int b = 1; VIRTUAL int f() const { return b; } }; struct Derived : Base { int d = 7; VIRTUAL2 int f() const override { return d; } };
constexpr Derived derived; constexpr const Base &as_base = derived;
constexpr int length(const char *s) { int n = 0; while (*s++) ++n; return n; }
constexpr double half(double d) { return d / 2; }
struct Bits { unsigned a : 3, b : 5; int c : 7; }; constexpr Bits bits = {5, 17, -3};
union U { int i; char c[8]; constexpr U(int i) : i(i) {} }; constexpr U u(77);
constexpr int (*pointer)(int) = fib; constexpr int P::*member = &P::y; constexpr int (P::*method)() const = &P::norm;
template <class T> constexpr T maximum(T a, T b) { return a < b ? b : a; }
static_assert(fib(10) == 55, ""); static_assert(sum(array, 4) == 10, ""); static_assert(two.norm() == 52, ""); static_assert(table.v[9] == 34 && *table.p == 2, "");
static_assert(classify(2) + classify(6) + classify(9) == 60, ""); static_assert(gcd(48, 18) == 6, ""); static_assert(length("hello") == 5 && length(table.s) == 3, "");
static_assert(half(3) == 1.5, ""); static_assert(bits.a + bits.b + bits.c == 19, ""); static_assert(u.i == 77, ""); static_assert(pointer(6) == 8, ""); static_assert(origin.*member == 2, ""); static_assert((origin.*method)() == 5, "");
static_assert(maximum(3, 4) == 4, ""); static_assert(__builtin_strlen("abc") == 3 && __builtin_clz(1u) == 31, ""); 
#if __cplusplus >= 202002L
static_assert(as_base.f() == 7, "");
#endif
int runtime(int n) { constexpr int k = fib(7); int a[fib(5)] = {}; static int s = fib(8); switch (n) { case fib(3): return k; } return s + sizeof(a); }
P global(3, fib(6)); int from_call = fib(9); const int *element = &table.v[2];
static void values() {
  constexpr P local(5, 6); constexpr auto lambda = [](int i) { return i * 2; }; static_assert(lambda(4) == 8, "");
  if constexpr (local.norm() > 60) printf("big\n"); else printf("small\n");
  printf("%d %d %d %s %g %d %s\n", two.x, two.y, table.v[7], table.name, table.d, *table.p, table.s); printf("%d %d %d %d\n", runtime(2), runtime(3), (int)sizeof(Num<6>::a), Num<9>::value);
  printf("%d %d %d %d %d\n", global.x, global.y, from_call, *element, outside.v[8]); printf("%d %d %d %d %d %d\n", bits.a, bits.b, bits.c, u.c[0], derived.f(), as_base.f()); printf("%d %d\n", pointer(9), origin.*member);
}
struct A {}; int main1() { A a; constexpr A b = a; return sizeof(b); }
struct Self { const Self *x = this; int y = 3; }; constexpr const Self &self = Self{};
typedef __complex__ double CD; constexpr CD cd = CD{1.5, -2}; constexpr CD ce = cd * cd + cd / CD{3, 4} - 1.0; 
struct Cx { CD v; constexpr Cx(double r = 0, double i = 0) : v{r, i} {} constexpr double real() const { return __real__ v; } constexpr double imag() const { return __imag__ v; } constexpr Cx operator*(const Cx &o) const { Cx r; r.v = v * o.v; return r; } };
constexpr Cx cx = Cx(1, 2) * Cx(3, -1); static_assert(cx.real() == 5 && cx.imag() == 5, "");
template <class T> struct Holder { constexpr static const int array[] = {1, 2, 3}; enum { F = array[1] }; };
struct Members { int v() { return 1; } virtual int w() { return 2; } int d; };
template <int (Members::*F)()> int callm(Members *q) { return F ? (q->*F)() : -1; }
template <int Members::*M> int get(Members *q) { return q->*M; }
struct E { bool d; constexpr explicit operator bool() const { return d; } }; constexpr E yes{true}; void nt() noexcept(yes) {} static_assert(yes, ""); static_assert(noexcept(nt()), "");
template <class T> static constexpr T make() { return T(5); } template <class T> struct Fns { using type = T (*)(); static constexpr type value[1] = {&make<T>}; }; template <class T> constexpr typename Fns<T>::type Fns<T>::value[1];
constexpr auto plus = [](int n) { return n + 1; }; constexpr int (*fp)(int) = plus; static_assert(fp(3) == 4, "");
static void objects() {
  Members q; q.d = 9; printf("%d %d %d\n", main1(), self.x == &self, self.y); printf("%g %g %g %g\n", __real__ ce, __imag__ ce, cx.real(), cx.imag());
  printf("%d %d %d %d %d\n", (int)Holder<int>::F, callm<&Members::v>(&q), callm<&Members::w>(&q), callm<nullptr>(&q), get<&Members::d>(&q)); constexpr int x = Fns<int>::value[0](); printf("%d %d\n", x, fp(7));
  const int i = 4; static int st; constexpr const int *ps = &st; struct R { const int *r; }; constexpr R r = {&st};
  auto l1 = [] { constexpr int x = i; return x; }; auto l2 = [=] { &i; constexpr int x = i; return x; }; auto l3 = [&] { &i; constexpr int x = i; return x; }; auto l4 = [&] { static_assert(r.r != nullptr, ""); return 1; };
  printf("%d %d %d %d\n", l1(), l2(), l3(), l4());
}
// The right operand of an assignment comes first; a returned variable is copied even if it is the result at run time.
struct Order { int v; constexpr Order &operator=(int i) { v = v * 10 + i; return *this; } }; constexpr Order &get(Order &o, int &n) { o.v = ++n; return o; }
constexpr int assign() { Order o{0}; int n = 0; get(o, n) = ++n; return o.v; } static_assert(assign() == 21, "");
struct Copied { int v; constexpr Copied(int v) : v(v) {} constexpr Copied(const Copied &o) : v(o.v + 100) {} }; constexpr Copied loop(int k) { for (int i = 0;; ++i) { Copied c(i); if (i == k) return c; } } static_assert(loop(3).v == 103, "");
// a ?: b of two objects names one of them.
constexpr int either() { int h = 0; for (int i = 0; i < 4; ++i) { int k = 9; (i ?: k) += 2; h = h * 10 + k; } return h; } constexpr int none = 0, four = 4; constexpr int first = none ?: four;
constexpr int nested(int n) { int k = n / 2; return (n ?: k) + (n > 0 ? nested(n - 1) : 0); } static_assert(either() == 119, ""); static_assert(nested(4) == 10 && first == 4, "");
// The types of a ?: b are those of a ? a : b, but a small number is promoted before.
struct Left { int l = 1; }; struct Right { int r = 2; int get() const { return r; } }; struct Both : Left, Right {}; struct Small { unsigned u : 3; }; template <class T> T value();
#define TYPE(e, ...) static_assert(__is_same(decltype(e), __VA_ARGS__), #e);
TYPE(value<Right *>() ?: value<Both *>(), Right *) TYPE(value<int Both::*>() ?: value<int Right::*>(), int Both::*) TYPE(value<int Left::*>() ?: nullptr, int Left::*) TYPE(value<short>() ?: throw 1, int)
TYPE(value<char>() ?: value<char>(), int) TYPE(value<short &>() ?: value<short &>(), short &) TYPE(value<Small &>().u ?: 1, int) TYPE(value<unsigned>() ?: 1, unsigned)
template <class T, class U, class = decltype(value<T>() ?: value<U>())> constexpr bool are_either(int) { return true; } template <class T, class U> constexpr bool are_either(...) { return false; }
static_assert(are_either<int, long>(0) && !are_either<int, int *>(0) && !are_either<Left *, Right *>(0) && !are_either<void, int>(0), "");
int num_evaluated; template <class T> T once(T v) { ++num_evaluated; return v; }
void either_type() {
  Both both; Right right; short three = 3; Small small{5}; printf("%ld %g %d\n", three ?: 5L, three ?: 1.5, small.u ?: -1); int (Right::*none)() const = nullptr; int (Both::*get)() const = &Both::get;
  printf("%d %d ", (once((Both *)nullptr) ?: &right)->r, (once(&both) ?: &right)->r); printf("%d %d ", (once((Right *)nullptr) ?: &both)->r, (both.*(once(none) ?: get))()); printf("%d\n", num_evaluated);
}
// The type of a constexpr reference is not const.
namespace references {
template <class T, class U> constexpr bool is_same = false;
template <class T> constexpr bool is_same<T, T> = true;
long g;
constexpr long &a = g;
constexpr const long &b = 1;
constexpr long &&c{};
struct S { static constexpr long &m = g; };
template <class T> constexpr T &v = g;
static_assert(is_same<decltype(a), long &> && is_same<decltype(b), const long &> && is_same<decltype(c), long &&>);
static_assert(is_same<decltype(S::m), long &> && is_same<decltype(v<long>), long &>);
template <class T> int local() { constexpr T &r = g; static_assert(is_same<decltype(r), T &>); return sizeof(r); }
template int local<long>();
} // namespace references

// The result has the lowest bit of the exact one; a conversion to bool would give true.
constexpr int addToBool(unsigned a, unsigned b) {
  bool sum = false;
  const bool overflows = __builtin_add_overflow(a, b, &sum);
  return overflows * 2 + sum;
}
static_assert(addToBool(1, 1) == 2 && addToBool(1, 2) == 3 && addToBool(0, 1) == 1, "");

int main() { values(); objects(); either_type(); }
