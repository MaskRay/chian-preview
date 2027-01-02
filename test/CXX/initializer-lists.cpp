// Objects of std::initializer_list: constructors, overloads, lifetimes.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
#include <initializer_list>

namespace kinds {
struct T {
  int i;
  T(int i) : i(i) { printf("+%d ", i); }
  T(const T &o) : i(o.i) { printf("c%d ", i); }
  ~T() { printf("-%d ", i); }
};
template <class E> struct Vec {
  E a[8];
  unsigned n = 0;
  Vec() { printf("default "); }
  Vec(int count, E v) {
    printf("fill ");
    for (; n < (unsigned)count; ++n)
      a[n] = v;
  }
  Vec(std::initializer_list<E> l, int extra = 0) {
    printf("list%d ", (int)l.size());
    for (auto &x : l)
      a[n++] = x;
  }
  template <class I> Vec(I b, I e) {
    printf("range ");
    for (; b != e; ++b)
      a[n++] = *b;
  }
  int sum() const {
    int s = 0;
    for (unsigned i = 0; i < n; ++i)
      s += a[i];
    return s;
  }
};
struct Pair {
  const char *k;
  int v;
};
struct Map {
  int t = 0;
  Map(std::initializer_list<Pair> l) {
    for (const Pair &p : l)
      t += p.v + p.k[0];
  }
};
int total(std::initializer_list<int> l) {
  int s = 0;
  for (int i : l)
    s += i;
  return s;
}
int which(std::initializer_list<int>) { return 1; }
int which(Vec<int>) { return 2; }
int prefer(std::initializer_list<double>) { return 1; }
int prefer(int) { return 2; }
template <class X> int deduce(std::initializer_list<X> l) { return sizeof(X) * l.size(); }
template <class X> X largest(std::initializer_list<X> l) {
  X m = *l.begin();
  for (X x : l)
    if (m < x)
      m = x;
  return m;
}
struct Holder {
  Vec<int> v{4, 5, 6};
  Vec<int> w;
  Holder() : w{1, 2} {}
};
Vec<int> make() { return {7, 8, 9}; }
Vec<int> global = {1, 2, 3, 4};
static std::initializer_list<int> kept = {5, 6, 7};
struct Agg {
  int a;
  Vec<int> v;
};
int count(const Vec<Vec<int>> &) = delete;
int run() {
  Vec<int> a{3, 4}, b(3, 4), c = {1}, d{}, e({5, 6}), f({1, 2}, 3);
  printf("%d %d %d %d %d %d\n", a.sum(), b.sum(), c.sum(), d.sum(), e.sum(), f.sum());
  int raw[] = {1, 2, 3};
  Vec<int> r(raw, raw + 3);
  printf("%d %d %d\n", r.sum(), total({}), total({1, 2, 3}));
  auto l = {1, 2, 3};
  for (int i : l)
    printf("%d ", i);
  for (auto x : {10, 20})
    printf("%d ", x);
  printf("%d %d %d\n", which({1, 2}), prefer({1}), (int)l.size());
  printf("%d %d %g\n", deduce({'a', 'b'}), largest({4, 9, 2}), largest({1.5, 0.5}));
  Holder h;
  printf("%d %d %d %d %d\n", h.v.sum(), h.w.sum(), make().sum(), global.sum(), total(kept));
  {
    std::initializer_list<T> t = {1, 2};
    printf("in %d ", (int)t.size());
  }
  printf("\n");
  for (const T &t : {T(3), T(4)})
    printf("[%d] ", t.i);
  printf("\n");
  {
    std::initializer_list<T> t;
    t = {8};
    printf("after ");
  }
  printf("\n");
  Map m{{"a", 1}, {"b", 2}};
  Map n = {{"c", 3}};
  Vec<int> *p = new Vec<int>{1, 2};
  Agg g = {1, {2, 3}};
  printf("%d %d %d %d\n", m.t, n.t, p->sum(), g.v.sum());
  delete p;
  Vec<short> s{1, 2, 3};
  s = {9, 9};
  printf("%d\n", s.sum());
  auto lam = [z = {1, 2, 3}] { return total(z); };
  (void)lam;
  constexpr std::initializer_list<int> *none = nullptr;
  (void)none;
  static constexpr int arr[] = {3, 4};
  Vec<int> q{arr[0], arr[1], int(sizeof arr)};
  printf("%d\n", q.sum());
  return 0;
}
} // namespace kinds

namespace nested {
typedef std::initializer_list<int> L1;
typedef std::initializer_list<L1> L2;
static L2 lists = {{42, 2}, {3, 4, 5}};
bool is_done;
struct A {
  A(int) {}
  ~A() {
    if (!is_done)
      printf("early\n");
  }
};
typedef std::initializer_list<A> AL;
struct B {
  AL a;
  const AL &b;
};
struct Str {
  int n;
  Str(const char *) : n(1) {}
  template <class I> Str(I, I) : n(2) {}
};
struct Two {
  Str a, b;
};
int insert(const Two &) { return 1; }
int insert(std::initializer_list<Two>) { return 2; }
struct Empty {};
struct Derived : Empty {};
Empty e1, e2{e1}, e3{Derived()};
struct Has {
  int i;
};
struct More : Has {};
std::initializer_list deduced{1, 2, 3};
struct Cell {
  int v[2];
};
struct List {
  int n = 0;
  List &operator=(std::initializer_list<Cell> l) {
    n = l.size();
    return *this;
  }
};
template <class T> T &&make();
template <class T, class... A> decltype(T{make<A>()...}, char()) fits(int);
template <class, class...> char (&fits(...))[2];
int run() {
  static_assert(sizeof(fits<int[1], int, int>(0)) == 2 && sizeof(fits<int[2], int, int>(0)) == 1);
  AL ar[] = {{1, 2}, {3, 4}};
  B b = {{5, 6}, {7, 8}};
  std::initializer_list<AL> l = {{1}, {2}, {3}};
  int s = 0;
  for (const L1 &x : lists)
    for (int i : x)
      s = s * 3 + i;
  More m;
  m.i = 5;
  Has h{m};
  List c;
  c = {{1}, {2, 3}};
  printf("%d %d %d %d %d %d\n", s, insert({{"t", "u"}, {"x", "y"}}), h.i, c.n, (int)deduced.size(),
         (int)(ar[1].size() + b.b.size() + l.size()));
  is_done = true;
  return 0;
}
} // namespace nested

// A list converts as its worst element does.
namespace ranks {
int f(std::initializer_list<double>) { return 1; }
int f(std::initializer_list<int>) { return 2; }
int f(std::initializer_list<const char *>) { return 3; }
int g(const double (&)[2]) { return 1; }
int g(const int (&)[2]) { return 2; }
int g(const int (&)[4]) { return 3; }
struct S {
  int v;
  S(std::initializer_list<double>) : v(1) {}
  S(std::initializer_list<int>) : v(2) {}
};
int run() {
  printf("%d %d %d %d %d %d ", f({1.0, 2.0}), f({1, 2}), f({'a', 'b'}), f({"a", "b"}), g({1.0, 2.0}), g({1, 2}) * 10 + g({1, 2, 3}));
  return S{1.0, 2.0}.v * 10 + S{1, 2}.v;
}
} // namespace ranks

int main() {
  printf("ranks %d\n", ranks::run());
  printf("kinds %d\n", kinds::run());
  printf("nested %d\n", nested::run());
  // An item that is a list does not take part in the deduction.
  struct Item { int i; };
  auto items = {Item{1}, {2}};
  for (const Item &x : items) printf("%d ", x.i);
  for (Item x : {{3}, Item{4}, {}}) printf("%d ", x.i);
}
