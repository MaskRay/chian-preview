// A call in a template finds functions that are declared later only if the type of an operand depends on the parameters,
// not if just a value does.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
int n(int k) { printf(" %d", k); return k; }
namespace m {
struct B { template <class T> B(T) {} int k = 0; };
enum E { X };
template <class T> struct A { A(T) {} };
B make(const B &b) { return b; }
void f(...) { n(1); }
int operator+(const B &, int) { return n(1); }
int operator*(const B &) { return n(1); }
} // namespace m
template <class T> void known(T x) {
  m::B b(x);
  auto a = m::B(x);
  const auto *p = &a;
  auto &r = a;
  f(m::B(x)), f(m::B{x}), f((m::B)x), f(static_cast<m::B>(x)), f(new m::B(x)), f(m::E(sizeof(x)));
  f(m::make(m::B(x))), f(x ? b : m::B(x)), f(((void)x, b)), f((&b)[sizeof(x) - sizeof(x)]), f(noexcept(x), b);
  f(a), f(p), f(r), m::B(x) + 1, *m::B(x), f(m::A<int>(x));
  printf("\n");
}
template <class T> void open(T x) {
  auto a = x;
  auto b = m::A{x};
  auto l = [&] { return m::B(x); };
  struct L : m::B { T t; } local{1, x};
  m::B list[] = {x, x};
  f(local), f(list), f(list[0]);
  f(m::A(x)), f(m::A<T>(x)), f(a, m::B(1)), f(b), f(l()), f(x, m::B(1));
  printf("\n");
}
template <m::E N, auto M> void values() { f(N), f(M), printf("\n"); }
template <class... T> void packs(T... x) { f(m::B(x)...), f((m::B(x), ...)), printf("\n"); }
template <class T> struct S {
  m::B b, c[sizeof(T)];
  T t;
  static inline m::B s = 1;
  void run() { f(b), f(s), f(c[0]), f(t), printf("\n"); }
};
namespace m {
void f(const B &) { n(2); }
void f(const B *) { n(3); }
void f(E) { n(4); }
void f(const A<int> &) { n(5); }
void f(int, const B &) { n(6); }
int operator+(B &&, int) { return n(2); }
int operator*(B &&) { return n(2); }
} // namespace m
int main() {
  known(1), open(1), values<m::X, m::X>(), packs(1);
  S<m::B>{1, {1, 1, 1, 1}, 1}.run();
}
