// Lambdas with parameters of the type auto, and what they capture.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);

namespace kinds {
template <class T> struct Holder {
  using type = T;
};
template <class F, class... A> auto apply(F f, A... a) { return f(a...); }
struct M {
  int m = 5;
  int get(int x) { return m + x; }
  auto make() {
    return [=](auto x) { return get(x) + m; };
  }
  auto self() {
    return [this](auto x, int y) { return this->m * x + y; };
  }
};
template <class T> int in_template(T t) {
  T u = t + 1;
  auto f = [&](auto x) {
    u += x;
    T v = u;
    return v;
  };
  f(1);
  f(2.5);
  return u * 10;
}
template <class... A> int capture(A... a) {
  auto g = [&a...](auto... x) { return (0 + ... + a) * 100 + (0 + ... + x); };
  auto h = [=](auto f) { return f(a...); };
  return g(1, 2) + h([](auto... y) { return (int)sizeof...(y); });
}
auto global = [](auto x) { return x + x; };
inline auto inl() {
  return [](auto x) { return x * 3; };
}
int run() {
  auto id = [](auto x) { return x; };
  printf("%d %g %s\n", id(1), id(2.5), id("abc"));
  int a = 3;
  const int k = 7;
  auto add = [a](auto x, int y = 2) { return a + x + y; };
  printf("%d %g\n", add(1), add(1.5, 4));
  auto ref = [&](auto &x) {
    x += a;
    ++a;
  };
  int b = 10;
  double d = 1.5;
  ref(b);
  ref(d);
  printf("%d %g %d\n", b, d, a);
  auto cst = [](auto x) { return x + k; };
  printf("%d\n", cst(1));
  auto fwd = [](auto &&x) { return sizeof(x) + (__is_same(decltype(x), int &) ? 100 : 0); };
  printf("%d %d\n", (int)fwd(a), (int)fwd(1));
  auto mut = [n = 0](auto s) mutable {
    n += s;
    return n;
  };
  mut(2);
  printf("%d\n", mut(3));
  printf("%d\n", apply([](auto x, auto y) { return x * y; }, 6, 7));
  M m;
  printf("%d %d\n", m.make()(1), m.self()(2, 3));
  printf("%d\n", in_template(3));
  printf("%d\n", capture(1, 2, 3));
  printf("%d %g %d\n", global(4), global(1.5), inl()(5));
  auto rec = [](auto self, int n) -> int { return n ? n * self(self, n - 1) : 1; };
  printf("%d\n", rec(rec, 5));
  auto nest = [&](auto x) {
    return [=, &a](auto y) {
      a += y;
      return x + y + a;
    };
  };
  printf("%d %d\n", nest(1)(2), a);
  struct L {
    int v;
  };
  typedef L LL;
  auto loc = [](auto x) {
    LL l{x};
    return l.v + 1;
  };
  printf("%d\n", loc(3));
  auto shadow = [=](auto a) {
    int b = a * 2;
    for (int k = 0; k < 2; ++k)
      b += k;
    return b;
  };
  printf("%d %d\n", shadow(4), (int)sizeof(shadow));
  auto noex = [](auto x) noexcept -> decltype(x + 1) { return x; };
  printf("%d\n", noex(2));
  int arr[2] = {1, 2};
  auto ar = [arr](auto i) { return arr[i]; };
  printf("%d\n", ar(1));
  [](auto... x) { printf("%d\n", (int)sizeof...(x)); }(1, 2, 3);
  return 0;
}
} // namespace kinds

namespace bodies {
template <class T>
auto first = [](auto &&arg) -> T * {
  if constexpr (sizeof(arg) == 1) {
    return nullptr;
  } else {
    return static_cast<T *>(&arg);
  }
};
struct Unit {
  int i;
  constexpr operator int() const { return i; }
};
struct A {
  int f(int) const { return g; }
  int g = 2;
  template <class T> int h(T x) { return g * x; }
  static int s(int x) { return x; }
  int operator()() { return 9; }
  int run() {
    auto a = [&](auto x) { return f(x) + g; };
    auto b = [=](auto x) { return h(x); };
    auto c = [&](auto x) { return h<int>(x); };
    auto d = [&](auto x) { return s(x); };
    auto e = [&](auto x) { return A::f(x); };
    auto k = [this](auto) { return operator()(); };
    printf("%d %d %d %d %d\n", (int)sizeof a, (int)sizeof b, (int)sizeof c, (int)sizeof d, (int)sizeof e);
    return a(1) + b(2) + c(3) + d(4) + e(5) + k(6);
  }
};
template <class... F> auto typed(F &&...f) {
  using R = int;
  return [](auto) -> R { return sizeof...(F); };
}
int g;
int run() {
  constexpr Unit u{1};
  constexpr int &r = g;
  auto by_value = [](auto b) { return b - u.i; };
  [] { r = 5; }();
  auto nested = [](auto a) {
    const int c = a;
    auto in = [&](auto b) {
      double v;
      v = b * a;
      v = b * c + v;
      return v;
    };
    return in(2);
  };
  auto compose = [](auto... fs) {
    if constexpr (sizeof...(fs) == 0) {
      return [](auto x) { return x; };
    } else {
      auto fn = [](auto self, auto f, auto... fs) {
        if constexpr (sizeof...(fs) == 0)
          return f;
        else
          return [=](auto x) { return f(self(self, fs...)(x)); };
      };
      return fn(fn, fs...);
    }
  };
  extern int g;
  printf("%d %d %g %d %d\n", by_value(3), g, nested(4), *first<int>(g),
         compose([](auto x) { return x * 3; }, [](auto x) { return x + 1; }, [](auto x) { return x / 2; })(6));
  return A().run() + typed(1, 2)(0) + [](auto x) { return x + g; }(1);
}
template <class T> using same = T;
template <class T> int qualified() {
  return []<typename S>() { return ::bodies::same<S>::run() + kinds::Holder<S>::type::run(); }.template operator()<T>();
}
struct One {
  static int run() { return 1; }
};
} // namespace bodies

// Without captures they convert to pointers to functions, which are the same for the same type.
namespace pointers {
struct T {
  int i;
  T(int i) : i(i) {}
  T(const T &o) : i(o.i) { printf("copy "); }
};
int apply(int (*f)(int), int i) { return f(i); }
double apply(double (*f)(double, int), int i) { return f(i, i); }
int (*global)(int) = [](auto a) { return a * 2; };
void run() {
  long (*f)(long, char) = [](auto a, auto b) -> long { return a * b; };
  void (*g)(T, const T &) = [](auto t, const auto &u) { printf("%d\n", t.i + u.i); };
  g(T(1), T(2));
  printf("%ld %d %d\n", f(2, 3), global(4), apply([](auto a) { return a * 3; }, 5));
  printf("%g\n", apply([](auto a, auto b) { return a / 2 + b; }, 5));
  auto l = [](auto a) { static decltype(a) n; return n += a; };
  int (*p)(int) = l, (*q)(int) = l;
  long (*r)(long) = l;
  p(1), q(2), r(4);
  printf("%d %ld %d\n", p(0), r(0), p == q);
  constexpr int (*c)(int) = [](auto a) { return a * 7; };
  static_assert(c(6) == 42);
}
} // namespace pointers

// Names that the lambda declares, or only uses in sizeof, capture nothing.
namespace own_names {
void run() {
  int a = 1, b = 2;
  long k = 5;
  auto shadow = [=](auto a) { int b = a; for (int k = 0; k < 2; ++k) b += k; return b; };
  auto behind = [=](auto x) { { int a = x; x += a; } auto f = [](int k) { return k; }; return x + a + f(1) + k; };
  auto unevaluated = [=](auto x) { return sizeof(k) + x; };
  auto both = [=](auto x) { return sizeof(k) + k + x; };
  printf("%zu %zu %zu %zu\n", sizeof shadow, sizeof behind, sizeof unevaluated, sizeof both);
  printf("%d %ld %zu %zu\n", shadow(4), behind(1), unevaluated(1), both(1));
}
} // namespace own_names

// Members of a base that a using-declaration names.
namespace using_declarations {
struct B {
  int n = 5;
  int member(int x) { return x + n; }
  template <class T> int of_template(T x) { return x * n; }
  static int none(int x) { return -x; }
  void mixed(int);
  static int mixed(char) { return 7; }
};
template <class T> struct D : B {
  using B::n, B::member, B::of_template, B::none, B::mixed;
  void run(int a) {
    auto with_this = [&](auto x) { return member(x) + of_template(x) + a; };
    auto field = [=](auto x) { return n + x; };
    auto without = [&](auto x) { return none(x) + mixed('a'); };
    printf("%d %d %d %zu\n", with_this(2), field(2), without(2), sizeof without);
  }
};
} // namespace using_declarations

int main() {
  printf("kinds %d\n", kinds::run());
  printf("bodies %d %d\n", bodies::run(), bodies::qualified<bodies::One>());
  pointers::run();
  own_names::run();
  using_declarations::D<int>().run(3);
}
