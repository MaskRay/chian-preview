// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
// Valid code that was translated wrongly.

extern "C" int printf(const char *, ...);
extern "C" int strcmp(const char *, const char *);
int fails;
#define CHECK(x) ((x) ? 0 : (++fails, printf("%d: %s\n", __LINE__, #x)))

// The class of an ordering can have a wider number than a byte.
namespace std {
struct strong_ordering {
  long n;
  static const strong_ordering less, equal, greater;
};
constexpr strong_ordering strong_ordering::less{-1}, strong_ordering::equal{0}, strong_ordering::greater{1};
struct partial_ordering {
  int n;
  static const partial_ordering less, equivalent, greater, unordered;
};
constexpr partial_ordering partial_ordering::less{-1}, partial_ordering::equivalent{0}, partial_ordering::greater{1},
    partial_ordering::unordered{-127};
} // namespace std
template <typename T> auto compare(T a, T b) {
  unsigned char dirt[64];
  for (auto &c : dirt)
    const_cast<volatile unsigned char &>(c) = 0xa5;
  return (a <=> b).n;
}

// The suffix of any part of a literal is that of the whole one.
using size_t = decltype(sizeof(0));
struct Text {
  const char *text;
  size_t size;
};
Text operator""_t(const char *p, size_t n) { return {p, n}; }

// The operator that the enumeration has itself, and the builtin one before a template.
enum Small : unsigned char { small = 200 };
template <typename T> int operator+(T, Small) { return 1; }
enum class Flag { a = 1, b = 2 };
int operator|(Flag a, Flag b) { return 100 + int(a) + int(b); }

// Conversion functions of a base are hidden by those to the same type.
struct Base {
  int n = 7, m = 8;
  operator int *() { return &n; }
};
struct Derived : Base {
  using Base::operator int *;
  operator int *() { return &m; }
};

// A member that is specialized for one instance.
template <int I> struct Counts {
  static int f() { return 0; }
  static int f()
    requires(I > 3)
  {
    return 1;
  }
  template <typename U> static int g(U) { return 2; }
};
template <> int Counts<2>::f() { return 3; }
template <> int Counts<5>::f() { return 4; }
template <> template <typename U> int Counts<5>::g(U u) { return 5 + sizeof(u); }

// Members of the class hide the parameters of a definition outside of it, and those of bases the ones of the class.
struct Part {
  struct T {
    char c[7];
  };
};
template <typename T> struct Hidden : Part {
  static int inside() { return sizeof(T); }
  static int outside();
};
template <typename T> int Hidden<T>::outside() { return sizeof(T); }
struct Names {
  struct U {
    char c[13];
  };
  template <typename U> static int f(U);
};
template <typename U> int Names::f(U) { return sizeof(U); }

// Each instance of the variable has its own lambda.
template <int N> constexpr auto equals = [](int m) { return m == N; };
template <class T> constexpr auto rank = [](int n) { return n; };
template <class T> constexpr auto rank<T *> = [](int n) { return rank<T>(n + 1); };
struct Variables {
  template <int N> static inline auto times = [](int m) { return m * N; };
};

// Constant objects behind _Atomic.
namespace constant_atomics {
struct Value {
  int i;
  short s[2];
  constexpr explicit Value(int i) : i(i), s{1, 2} {}
};
struct Member {
  void f() {}
  int before, i;
};
struct Atomics {
  _Atomic(Value) a[2];
  _Atomic(void (Member::*)()) f;
  _Atomic(int Member::*) m, null;
};
constexpr Atomics all{{Value(5), Value(6)}, &Member::f, &Member::i, nullptr}, zero{{Value(0), Value(0)}};
constinit _Atomic(Value) alone = Value(7);
template <class T, class U> const T &plain(const U &x) { return reinterpret_cast<const T &>(x); }
bool t() {
  const Value *a = &plain<Value>(all.a);
  return a[0].i == 5 && a[1].i == 6 && a[1].s[1] == 2 && plain<Value>(alone).i == 7 &&
         plain<void (Member::*)()>(all.f) == &Member::f && plain<int Member::*>(all.m) == &Member::i &&
         !plain<int Member::*>(all.null) && !plain<int Member::*>(zero.m);
}
} // namespace constant_atomics

// Nothing needs the class or its alignment.
template <class T> struct Undefined { int a; };
void clear(Undefined<int> (*p)[2]) { __builtin_memset(*p, 0, 2); }

int main() {
  volatile int one = 1, two = 2;
  volatile double x = 1, nan = 0 / (x - 1);
  CHECK(compare<int>(one, two) == -1 && compare<int>(two, one) == 1 && compare<int>(one, one) == 0);
  CHECK(compare<double>(x, 2) == -1 && compare<double>(2, x) == 1 && compare<double>(x, x) == 0);
  CHECK(compare<double>(x, nan) == -127);
  static_assert((1 <=> 2).n == -1 && (2.0 <=> 1.0).n == 1 && (1.0 <=> __builtin_nan("")).n == -127);
  Text a = "ab"_t
           "cd",
       b = "ab"
           "cd"_t
           "ef",
       c = "x"_t
           "y"_t;
  CHECK(a.size == 4 && !strcmp(a.text, "abcd"));
  CHECK(b.size == 6 && !strcmp(b.text, "abcdef"));
  CHECK(c.size == 2 && !strcmp(c.text, "xy"));
  CHECK((small + small) == 1 && (one + small) == 1);
  CHECK((Flag::a | Flag::b) == 103);
  Derived d;
  CHECK(*d == 8 && d[0] == 8);
  CHECK(Counts<1>::f() == 0 && Counts<4>::f() == 1 && Counts<2>::f() == 3 && Counts<5>::f() == 4);
  CHECK(Counts<4>::g(1) == 2 && Counts<5>::g('a') == 6);
  CHECK(Hidden<int>::inside() == 7 && Hidden<int>::outside() == 7);
  CHECK(Names::f(Names::U()) == 13);
  // Statements in what is discarded.
  int n = 5;
  auto l = [&] {
    if constexpr (sizeof(n) == 3)
      return n + small;
    else
      switch (n) {
      case 5:
        [[fallthrough]];
      case 6:
        return 8;
      }
    return 0;
  };
  CHECK(l() == 8);
  CHECK(!equals<0>(one) && equals<1>(one));
  CHECK(rank<int **>(one) == 3);
  CHECK(Variables::times<2>(one) + Variables::times<3>(one) == 5);
  // Its value is null, whatever the memory has.
  decltype(nullptr) null;
  __builtin_memset(&null, 1, sizeof(null));
  const void *p = null;
  CHECK(!p);
  CHECK(constant_atomics::t());
  return fails;
}
