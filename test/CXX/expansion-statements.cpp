// "template for": a copy of the body for each element. OURS is for what clang does not do right yet: ranges
// with begin and end, functions of local classes, and expansions in an expansion in a generic lambda.
// RUN: env CXXFLAGS=-std=c++26 LAMVILFLAGS=-DCHECKS_ALL %S/Inputs/compare.sh %s %t output
#include <stddef.h>
#include <span>
#include <stdio.h>
#include <tuple>
#ifdef CHECKS_ALL
#define OURS(value, wanted) value
#else
#define OURS(value, wanted) wanted
#endif

struct Logged {
  int i;
  Logged(int i) : i(i) { printf("+%d", i); }
  Logged(const Logged &o) : i(o.i + 100) { printf("c%d", i); }
  ~Logged() { printf("-%d", i); }
};
struct Three {
  int a;
  long b;
  char c;
};
struct Bits {
  int a : 3 = 1, b : 5 = 7;
  long c = 9;
};

// Lists: packs, braces, types that differ, and no elements.
template <class... Ts> int packs(Ts... ts) {
  int r = 0;
  template for (auto x : {1, ts..., (ts + 1)...}) r = r * 10 + int(x) + sizeof(x);
  ([&] { template for (auto x : {ts, ts}) r += int(x); }(), ...);
  return r;
}
template <int... Is> int constants() {
  int r = 0;
  template for (constexpr int i : {Is..., (Is * 10)...}) {
    char a[i + 1];
    template for (constexpr int j : {i, int(sizeof a)}) r += j;
  }
  return r;
}
int none() {
  template for (auto x : {}) return x.nothing;
  return 5;
}
void lists() {
  template for (Three t : {{1, 2, 3}, {4}}) printf("%d%d ", t.a, int(t.b));
  template for (auto [a, b, c] : {Three{1, 2, 3}, Three{4, 5, 6}}) printf("%d ", a + int(b) + c);
  printf("%d %d %d\n", packs(2, 3L), constants<1, 2>(), none());
}

// What a body declares is another entity in each copy.
inline int entities() {
  int r = 0;
  template for (constexpr int n : {1, 2, 3}) {
    static int k = n * 100;
    struct Local {
      char a[n];
      int f() { return n * n; }
    };
    enum E { e = n };
    using T = char[n + 1];
    r += ++k + sizeof(Local) + OURS(Local().f(), n * n) * 1000 + e + sizeof(T);
    r += [](int y) { return y + n; }(10) + [&](auto y) { return y + r % 2 + n; }(20);
  }
  return r;
}
template <class T> int nested(T t) {
  auto f = [&](auto k) {
    int r = 0;
    template for (auto x : {t, k}) {
      if constexpr (sizeof(x) == 1)
        continue;
      template for (auto y : {x, t}) r += int(y) * k;
    }
    return r;
  };
  return f(2) + f('a');
}

// break, continue, goto and switch.
int jumps(int v) {
  int r = 0;
  template for (int i : {1, 2, 3, 4, 5}) {
    Logged l(i);
    if (i == v)
      continue;
    switch (i) {
    case 2:
      break;
    default:
      r += i;
    }
    while (true)
      break;
    if (i == v + 2)
      break;
    if (v == 9 && i == 4)
      goto out;
    template for (int j : {1, 2}) {
      __label__ end;
      if (j == 2)
        break;
      if (i == 1)
        goto end;
      r += 100;
    end:;
    }
  }
  return r;
out:
  return -r;
}

// Elements of tuples, classes and arrays. The temporaries live as long as the loop.
struct Two {
  Logged a, b;
};
const Two &pass(const Two &t) { return t; }
template <class T> int parts(T t) {
  int r = 0;
  template for (auto &x : t) x += 1;
  template for (auto x : t) r = r * 10 + int(x) + sizeof(x);
  template for (auto &&x : static_cast<T &&>(t)) r += __is_same(decltype(x), int &&);
  return r;
}
void members() {
  int a[2] = {3, 4}, n = 5;
  printf("%d %d %d\n", parts(Three{1, 2, 3}), parts(std::tuple<int, int &, long>(1, n, 2)), n);
  template for (int x : a) printf("%d ", x);
  template for (auto x : Bits()) printf("%d ", int(x));
  Bits b;
  template for (auto x : b) printf("%d ", int(x));
  template for (int k = 2; auto &r : a) printf("%d ", r *= k);
  template for (auto &x : pass(Two{1, 2})) printf("(%d)", x.i);
  template for (auto &&x : Two{5, 6}) printf("[%d]", x.i);
  static constexpr Three c{1, 2, 3};
  template for (constexpr auto x : c) printf("%zu ", sizeof(char[x]));
  printf("\n");
}
constexpr int constant() {
  int r = 0;
  template for (constexpr int i : {1, 2, 3, 4}) {
    if constexpr (i == 2)
      continue;
    if (i == 4)
      break;
    r += i;
  }
  return r;
}
static_assert(constant() == 4);

struct Iterator {
  int i;
  constexpr int operator*() const { return i * i; }
  constexpr Iterator &operator++() { return i += 2, *this; }
  constexpr bool operator!=(Iterator o) const { return i != o.i; }
  constexpr Iterator operator+(ptrdiff_t n) const { return {i + int(n) * 2}; }
  constexpr ptrdiff_t operator-(Iterator o) const { return (i - o.i) / 2; }
};
struct Range {
  int first, last;
  constexpr Iterator begin() const { return {first}; }
};
constexpr Iterator end(const Range &r) { return {r.last}; }
struct Members : Range {
  constexpr Iterator end() const { return {last}; }
};
namespace other {
struct Range {};
constexpr Iterator begin(const Range &) { return {1}; }
constexpr Iterator end(const Range &) { return {5}; }
} // namespace other
int ranges() {
  int r = 0;
#ifdef CHECKS_ALL
  static constexpr Members m{{1, 7}};
  template for (constexpr int i : m) {
    static int k = i;
    r = r * 10 + sizeof(char[i]) + ++k;
  }
  template for (auto i : m) r += i;
  template for (int i : other::Range()) r += i;
  template for (constexpr int i : Members{{3, 3}}) return 0;
  static constexpr Three t[] = {{1, 2, 3}, {4, 5, 6}};
  template for (constexpr auto [a, b, c] : std::span(t)) r += b;
  // CWG3123: there is no pair of begin and end.
  template for (int i : Range{1000, 2000}) r += i;
#endif
  return r;
}

int main() {
  lists();
  printf("%d %d %d\n", entities(), entities(), OURS(nested(3), 604));
  printf(" %d", jumps(3)), printf(" %d", jumps(9)), printf(" %d\n", jumps(2));
  members();
  printf("%d\n", OURS(ranges(), 541 + 35 + 10 + 7 + 3000));
}
