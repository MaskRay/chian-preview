// Where the expansion of a parameter pack can be.
// RUN: env CXXFLAGS=-Wno-parentheses %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
#include <initializer_list>

namespace lists {
struct T {
  int i;
  T(int i) : i(i) { printf("+%d ", i); }
  T(const T &o) : i(o.i) { printf("c%d ", i); }
  ~T() { printf("-%d ", i); }
};
struct P {
  int a, b;
};
template <class... A> int sum(A... a) {
  int l[] = {0, a...};
  int s = 0;
  for (int x : l)
    s += x;
  int swallow[] = {(printf("%d ", (int)a), 0)..., 7};
  return s + swallow[sizeof...(a)];
}
template <class... A> int pairs(A... a) {
  P p[] = {{1, 2}, {a, a + 1}..., {3}};
  int s = 0;
  for (P x : p)
    s = s * 3 + x.a * x.b;
  return s * 100 + sizeof(p) / sizeof(P);
}
template <int... I> struct Seq {
  static constexpr int values[] = {I...};
  static constexpr int n = sizeof...(I);
};
template <int... I> constexpr int Seq<I...>::values[];
template <class... A> void objects(const A &...a) {
  T t[] = {T(a)...};
  printf("%d %d\n", t[0].i, (int)(sizeof(t) / sizeof(T)));
}
template <class... A> int in_lists(A... a) {
  auto f = [](std::initializer_list<int> l) {
    int s = 0;
    for (int i : l)
      s = s * 10 + i;
    return s;
  };
  return f({a...}) + f({a * 2 ..., 1});
}
template <class... B> struct Joined : B... {
  Joined(const B &...b) : B(b)... {}
  Joined(int i) : B{i}... {}
  int total() {
    int s = 0;
    int l[] = {(s += static_cast<B &>(*this).value(), 0)...};
    (void)l;
    return s;
  }
};
template <int N> struct Part {
  int v;
  Part(int v) : v(v * N) {}
  int value() { return v; }
};
template <class... A> int capture(A... a) {
  auto f = [a...] { return sum(a...); };
  auto g = [&a...](auto... x) { return sum(a..., x...); };
  auto h = [&] { return sum(a...); };
  return f() + g(1, 2) + h();
}
template <class T, class... A> T *make(A &&...a) { return new T{static_cast<A &&>(a)...}; }
struct S3 {
  int a;
  int b[3];
  int c;
};
template <class... A> S3 flat(A... a) { return {1, {a...}, 9}; }
template <class... A> S3 elided(A... a) {
  S3 s = {a..., 5};
  return s;
}
int run() {
  printf("%d\n", sum(1, 2, 3));
  printf("%d\n", sum());
  printf("%d %d\n", pairs(4, 5), pairs());
  printf("%d %d\n", Seq<4, 5, 6>::values[1], Seq<4, 5, 6>::n);
  objects(1, 2, 3);
  printf("%d\n", in_lists(1, 2, 3));
  Joined<Part<1>, Part<2>> j(3), k(Part<1>(4), Part<2>(5));
  printf("%d %d\n", j.total(), k.total());
  printf("%d\n", capture(5, 6));
  P *p = make<P>(7, 8);
  printf("%d\n", p->a * p->b);
  delete p;
  S3 f = flat(2, 3), e = elided(1, 2, 3, 4);
  printf("%d %d %d %d %d %d\n", f.b[0], f.b[2], f.c, e.a, e.b[2], e.c);
  return 0;
}
} // namespace lists

namespace types {
template <class T> struct decay {
  typedef T type;
};
template <class T> struct Bind;
template <class F, class... A> struct Bind<F(A...)> {
  F *f;
};
template <class F, class... A> struct Helper {
  typedef typename decay<F>::type func;
  typedef Bind<func(typename decay<A>::type...)> type;
};
int f(int);
int run() {
  Helper<int (*)(int), int, char>::type b;
  return sizeof b - 8;
}
} // namespace types

namespace folds {
template <bool... B> struct And {
  static constexpr bool value = (B && ...);
};
template <class... E> struct T {
  template <class... U> static constexpr bool ok() { return And<__is_nothrow_constructible(E, U)...>::value; }
  template <class... U> T(U &&...u) noexcept(ok<U...>()) {}
};
struct S {
  S(const char *);
};
int run() {
  T<int, S, double> t(1, "two", 3.5);
  static_assert(!noexcept(T<int, S>(1, "x")));
  static_assert(noexcept(T<int, long>(1, 2)));
  return 0;
}
} // namespace folds

// Constants whose types are promoted, and an expansion in the parentheses that is no fold.
template <bool... B> constexpr int left() { return (10 - ... - B); }
template <bool... B> constexpr int right() { return (B - ... - 10); }
template <class T> constexpr bool is_small = sizeof(T) == 1;
template <class... T> constexpr int small() { return (left<is_small<T>...>()); }
static_assert(left<true, false, true, true>() == 7 && right<true, false, true, true>() == 11);
static_assert(small<char, int, char &>() == 8);

// The ">>" that closes two lists of template arguments on both sides of "..." makes no fold, and ">" and ">>" that
// are operators do.
template <class> constexpr bool any_type = true;
template <class...> struct List {};
template <class T> struct Identity { using type = T; };
template <class T> using Same = typename Identity<T>::type;
template <class... T> constexpr bool nested() { return (any_type<List<Same<Same<T>>...>> && true); }
template <class... V> int shifted(V... v) { return (v >> ... >> 1) * 100 + (1024 >> ... >> v); }
template <class... V> int greater(V... v) { return (v > ... > 0) * 10 + (5 > ... > v); }
static_assert(nested<int, char>());

// The parentheses of a fold do not make its only element an lvalue for decltype.
template <class... T> decltype(auto) sum(T... t) { return (t + ...); }
template <class... T> decltype(auto) parenthesized(T &...t) { return ((t) + ...); }
int element;
static_assert(__is_same(decltype(sum(1)), int) && __is_same(decltype(parenthesized(element)), int &));

// Before other parameters, a pack has the elements that the call says, or none.
template <unsigned N, class... E> int not_last(E..., unsigned n, const char *s) {
  return N * 100 + sizeof...(E) * 10 + n + s[0];
}

// The ellipsis of the next member is not that of an initializer before the body.
struct Base {
  int v;
  Base(int v) : v(v) {}
};
template <class... T> struct Derived : Base {
  Derived() : Base{1} {}
  template <int... I> int sum() { return (v + ... + I); }
};

// The arguments of a pack that is not the last one are those that are written, also if the pattern has them inside.
namespace written_packs {
template <class T> struct Box { T value; };
template <class... T> int boxes(Box<T>... b, T... x) { return (0 + ... + b.value) * 100 + (0 + ... + x); }
template <class... T> int three(T... x, Box<T>... b, T *...p) { return (0 + ... + x) + (0 + ... + b.value) + (0 + ... + !p); }
template <class... T, class U> int behind(Box<T>..., U u) { return u * 10 + sizeof...(T); }
int run() { return boxes<int, long>({1}, {2}, 3, 4) + three<int, long>(1, 2, {}, {4}, 0, 0) * 1000 + behind<int, char>({}, {}, 7) * 100000; }
} // namespace written_packs

// The first pack takes every written argument, also one that cannot be converted to the next pack.
enum class Kind : unsigned long { A = 1, B = 2 };
template <unsigned long... I> struct Indices {};
template <Kind... K, unsigned long... I> int kinds(Indices<I...>) { return (0 + ... + int(K)) * 10 + sizeof...(I); }
template <Kind... K> int all_kinds() { return kinds<K...>(Indices<0, 1>()); }

// A pack without elements can have the type void, as in hana::tuple_c<void>.
template <class T, T... V> struct Values { static constexpr int num = sizeof...(V); };
template <class T, T... V> constexpr int num_values = sizeof...(V);
template <class T, T... V> int count_values() { return Values<T, V...>::num + num_values<T, V...>; }
// The type of such a pack still selects the function template.
template <bool, class T> struct EnableIf {};
template <class T> struct EnableIf<true, T> { using type = T; };
template <int I, typename EnableIf<I == 0, int>::type...> int selected() { return 1; }
template <int I, typename EnableIf<I != 0, int>::type...> int selected() { return 2; }

// The known pack of the class is empty, so the expansion is, whatever U is deduced as. Only constants call the members,
// as clang has no mangled name for them but _SUBSTPACK_.
template <class T, class U> struct Pair {};
template <class... T> struct Tuple {
  int i;
  template <class... U> constexpr Tuple(const Pair<T, U> &...x) : i(2 + sizeof...(x)) {}
  template <class... U> static constexpr int count(int, Pair<T, U>...) { return sizeof...(U); }
};
static_assert(Tuple<>().i == 2 && Tuple<>(Tuple<>()).i == 2 && Tuple<>::count(1) == 0);

int main() {
  printf("kinds %d %d\n", kinds<Kind::A, Kind::B>(Indices<0, 1, 2>()), all_kinds<Kind::B, Kind::B>());
  printf("values %d %d\n", count_values<void>(), count_values<int, 1, 2>());
  printf("selected %d %d\n", selected<0>(), selected<1>());
  printf("written %d\n", written_packs::run());
  printf("lists %d\n", lists::run());
  printf("types %d\n", types::run());
  printf("folds %d\n", folds::run());
  printf("%d %d\n", shifted(12, 2), greater(3, 0));
  printf("%d %d\n", not_last<2, int, double>(1, 2.5, 4, "a"), not_last<3>(5, "b"));
  printf("%d\n", Derived<int>().sum<1, 2>());
}
