// Types from initializers and returns, range-based for, structured bindings.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
#define SAME(e, ...) static_assert(__is_same(decltype(e), __VA_ARGS__))
struct T {
  int i;
  T(int i) : i(i) { printf("T%d ", i); }
  T(const T &o) : i(o.i) { printf("copy%d ", i); }
  T(T &&o) : i(o.i) { o.i = -1; printf("move%d ", i); }
  ~T() { printf("~T%d ", i); }
  auto get() const { return i; }
  auto &self() { return *this; }
  auto before() { return 2.5f; }
  auto later() { return before(); }
  static auto make(int i) { T t(i); return t; }
};
int array[3] = {1, 2, 3}; int twice(int i) { return 2 * i; }
auto global = 5u; auto *pointer = &array[1]; static auto internal = 'c'; const auto &reference = global; auto (*function)(int) = twice; const auto fixed = 1.5;
auto trailing(int i) -> long { return i; }
inline auto deduced(int i) { if (i) return 1.5; return 2.5; }
decltype(auto) same() { return (array[0]); }
decltype(auto) value() { return array[0]; }
auto nothing() { printf("nothing\n"); }
auto recursive(int n) { if (n < 2) return n; return recursive(n - 1) + 1; }
auto declared(int); auto declared(int i) { return i + 0.5; }
void types() {
  const int c = 1; const int &r = c; int n = 2; volatile int v = 3; T t(1);
  auto a = c; SAME(a, int); auto &b = c; SAME(b, const int &); auto &&x = n; SAME(x, int &); auto &&y = 2; SAME(y, int &&); const auto z = n; SAME(z, const int);
  auto p = &c; SAME(p, const int *); auto *q = &c; SAME(q, const int *); auto w = r; SAME(w, int); auto d = array; SAME(d, int *); auto &e = array; SAME(e, int(&)[3]); auto f = twice; SAME(f, int (*)(int)); auto &g = twice; SAME(g, int (&)(int));
  auto h = &T::get; SAME(h, int (T::*)() const); auto i = &T::i; SAME(i, int T::*); decltype(auto) j = r; SAME(j, const int &); decltype(auto) k = (n); SAME(k, int &); auto l(1L); SAME(l, long); auto m{2.f}; SAME(m, float); auto o = v; SAME(o, int); auto *const s = &n; SAME(s, int *const);
  auto copy = t; auto &&moved = static_cast<T &&>(t); SAME(moved, T &&); auto one = 1, *two = &n; auto u = nullptr; static auto still = 3 * c; static auto object = T(7); SAME(deduced(1), double); SAME(same(), int &); SAME(value(), int &);
  printf("\n%d %d %d %d %d %g %d %d %d %d\n", a, x, y, *p, d[1], l + m, (t.*h)(), copy.*i, moved.i, one + *two + still + object.i + *s + o + k + (u == nullptr));
  if (auto it = twice(2); it > 3) printf("%d\n", it); while (auto left = n) printf("left %d\n", left), --n;
}
struct Iterator { T *t; T &operator*() const { return *t; } Iterator &operator++() { ++t; return *this; } bool operator!=(const Iterator &o) const { return t != o.t; } ~Iterator() { printf("~it "); } };
struct List { T a, b; List(int i) : a(i), b(i + 1) {} ~List() { printf("~List "); } Iterator begin() { return {&a}; } Iterator end() { return {&a + 2}; } };
namespace n { struct Numbers { int n; }; struct Number { int i; int operator*() const { return i; } void operator++() { ++i; } friend bool operator!=(Number a, int end) { return a.i != end; } }; Number begin(const Numbers &) { return {0}; } int end(const Numbers &a) { return a.n; } }
void loops() {
  for (int i : array) printf("%d ", i); for (auto &i : array) i *= 2; for (const auto &i : array) printf("%d ", i); int grid[2][2] = {{1, 2}, {3, 4}}; for (auto &row : grid) for (int i : row) printf("%d ", i); printf("\n");
  for (T &t : List(3)) { if (t.i == 3) continue; printf("in%d ", t.i); } printf("\n"); for (T t : List(5)) { printf("in%d ", t.i); break; } printf("\n"); List list(7); for (auto &&t : list) { SAME(t, T &); t.i += 10; } printf("%d\n", list.b.i);
  for (int i : n::Numbers{4}) printf("%d ", i); for (int sum = 0; auto i : "ab") printf("%d ", sum += i); T ts[2] = {1, 2}; for (auto t : ts) printf("[%d] ", t.get()); printf("\n");
  int i = 1; for (i ? i : 2; i < 3; ++i) printf("%d ", i); for (int k = i ? 0 : 1; k < 2; ++k) printf("%d ", k); try { for (T t : List(8)) { if (t.i == 9) throw 1; } } catch (int) { printf("caught\n"); }
}
struct Pair { int first; T second; }; struct Bits { unsigned a : 3, : 2, b : 7; const char *text; int &r; mutable int m; }; struct Derived : Bits {}; Pair pair(int i) { return {i, T(i + 1)}; }
auto [global_a, global_b] = pair(20); namespace n { static auto [hidden] = Numbers{6}; static auto [shared] = Numbers{7}; } auto &[x0, x1, x2] = array;
void bindings() {
  auto [a, b] = pair(1); SAME(a, int); SAME(b, T); printf("%d %d %d %d\n", a, b.i, global_a, global_b.i); auto &[c, d] = global_b.i ? *new Pair{3, T(4)} : *new Pair{4, T(5)}; c += 1, d.i += 1; printf("%d %d\n", c, d.i);
  int n = 5; const Derived bits = {{5, 100, "text", n, 1}}; const auto &[e, f, g, h, m] = bits; SAME(h, int &); SAME(g, const char *const); h = 7, m = 2; printf("%u %u %s %d %d %d\n", e, f, g, n, h, bits.m);
  auto [x, y, z] = array; x = 9; x0 += 1; printf("%d %d %d %d %d\n", x, y, z, array[0], x0); T ts[2] = {1, 2}; auto [t, u] = ts; printf("%d ", u.i); auto &&[v, w] = pair(6); static auto [s, k] = pair(30); s += 1; printf("%d %d %d\n", v, w.i, s + k.i); Pair pairs[2] = {{1, 2}, {3, 4}}; for (auto &[p, q] : pairs) printf("%d %d ", p++, q.i); for (auto [p, q] : pairs) printf("%d ", p); printf("%d\n", n::hidden + n::shared);
  if (auto [p, q] = pair(8); p == 8) printf("%d\n", q.i); if (T o = T(3); auto r = o.i) printf("%d\n", r);
}
int main() {
  types(); T t(3); printf("%d %g %d\n", t.get(), t.later(), t.self().i); T made = T::make(4); printf("%d %d %u %d %c %g %ld %g %g %d %g\n", &fixed != nullptr, made.i, global, *pointer + reference, internal, fixed, trailing(4), deduced(0), function(2) + 0.0, recursive(4), declared(2)); same() = 8; nothing(); printf("%d\n", value()); loops(); bindings();
}
