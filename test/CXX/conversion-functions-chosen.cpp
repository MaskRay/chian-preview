// Explicit conversion functions compete when a reference is initialized directly; constraints remove others.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
#include <cstdio>
int g = 5;
struct S {
  operator int() { return 1; }
  explicit operator int &() { return g; }
};
struct Q {
  explicit operator int &&() const { return static_cast<int &&>(g); }
  operator long() const { return 7; }
};
struct W {
  explicit operator const int &() const { return g; }
  operator int() const { return 8; }
};
template <class T> struct Limited {
  operator int()
    requires(sizeof(T) == 4)
  {
    return 1;
  }
  operator int() const { return 2; }
  template <class U>
  operator U *() const
    requires(sizeof(U) == sizeof(T))
  {
    return nullptr;
  }
  using Function = int (*)(int);
  operator Function() const
    requires(sizeof(T) == 1)
  {
    return [](int x) { return x + 1; };
  }
};
template <class From, class To> constexpr bool converts = requires(From f, void (*take)(To)) { take(f); };
static_assert(converts<Limited<int>, int *> && !converts<Limited<int>, char *> && converts<Limited<char>, char *>);
template <class T> constexpr bool calls = requires(T t) { t(1); };
static_assert(calls<Limited<char>> && !calls<Limited<int>>);
// Constructors go before conversion functions if both are as good.
struct Source;
struct Any {
  int from;
  Any(int from) : from(from) {}
  template <class T> Any(const T &) : from(1) {}
};
struct Exact {
  int from;
  Exact(int from) : from(from) {}
  template <class T> Exact(T &&) : from(1) {}
};
struct Source {
  operator Any() { return 2; }
  explicit operator Exact() { return 3; }
};
// What a template of conversion functions deduces.
template <class T> struct Deduced { static const char *name() { return __PRETTY_FUNCTION__; } };
struct Values { template <class T> operator T() { std::puts(Deduced<T>::name()); return T(); } };
struct Moved { template <class T> operator T &&() { std::puts(Deduced<T>::name()); static T t{}; return static_cast<T &&>(t); } };
struct Lvalues { template <class T> operator T &() { std::puts(Deduced<T>::name()); static T t{}; return t; } };
void byConst(const S &) {}
void byMove(S &&) {}
void byConstMove(const S &&) {}
void byLvalue(S &) {}
void byValue(S) {}
void deduced() {
  byConst(Values()), byMove(Values()), byConstMove(Values()), byValue(Values());
  byConst(Moved()), byMove(Moved()), byConstMove(Moved()), byValue(Moved());
  byConst(Lvalues()), byLvalue(Lvalues());
}
struct Base {
  int n = 7;
  operator int() && { return n; }
  ~Base() { std::printf("~Base\n"); }
};
struct Derived : Base {};
int main() {
  Derived derived;
  std::printf("%d\n", Derived().Base::operator int());
  std::printf("%d\n", static_cast<Derived &&>(derived).Base::operator int());
  deduced();
  Source source;
  Any copied = Source(), any(source);
  Exact exact(source), listed{Source()};
  std::printf("%d %d %d %d %d\n", copied.from, any.from, Any(Source()).from, exact.from, listed.from);
  const int &a(S{});
  const int &b = S{};
  const int &c = Q{};
  const int &d(W{});
  const int &e = W{};
  int &f(*new S);
  long h(Q{});
  g = 6;
  std::printf("%d %d %d %d %d %d %ld\n", a, b, c, d, e, f, h);
  Limited<int> i;
  Limited<short> s;
  std::printf("%d %d %d\n", int(i), int(s), Limited<char>()(4));
}
