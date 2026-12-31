// RUN: %S/Inputs/verify.py %s -std=c++20
// Lambdas, casts, delete and variables. expected-no-diagnostics

namespace nested_lambdas {
template <class A, class B> struct same {
  static const bool value = false;
};
template <class A> struct same<A, A> {
  static const bool value = true;
};
void f() {
  float x;
  [=] {
    [=]() mutable {
      static_assert(same<decltype(x), float>::value);
      static_assert(same<decltype((x)), float &>::value);
      x = 2;
    }();
  }();
}
} // namespace nested_lambdas

namespace cleanup {
namespace N {
void c1(int *a) {}
} // namespace N
template <class T> void c3(T *a) { *a = 0; }
void t3() {
  int v1 __attribute__((cleanup(N::c1)));
  int v3 __attribute__((cleanup(c3<int>)));
}
} // namespace cleanup

namespace cast_to_rvalue_reference {
struct S {};
int x;
S &&y1 = (S &&)x;
S &&y2 = reinterpret_cast<S &&>(x);
S &z1 = (S &)x;
} // namespace cast_to_rvalue_reference

namespace requires_of_lambda {
template <class T, class U> constexpr bool is_same = false;
template <class T> constexpr bool is_same<T, T> = true;
void f() {
  int y = 0;
  auto ref = [&x = y](decltype([&](decltype(x)) { return 0; }) y) { return x; };
}
template <typename T> void test_requires() {
  int x;
  [x = 1]()
    requires is_same<const int &, decltype((x))>
  {}();
  [x = 1]() mutable
    requires is_same<int &, decltype((x))>
  {}();
  [x]()
    requires is_same<const int &, decltype((x))>
  {}();
}
void use() { test_requires<int>(); }
} // namespace requires_of_lambda

namespace noexcept_of_lambda {
template <class T, class U> constexpr bool is_same = false;
template <class T> constexpr bool is_same<T, T> = true;
void f() {
  int y;
  static_assert(noexcept([x = 1] noexcept(is_same<const int &, decltype((x))>) {}()));
  static_assert(noexcept([x = 1] mutable noexcept(is_same<int &, decltype((x))>) {}()));
  static_assert(noexcept([y] noexcept(is_same<const int &, decltype((y))>) {}()));
  static_assert(noexcept([=] mutable noexcept(is_same<int &, decltype((y))>) {}()));
  static_assert(!noexcept([&] noexcept(!is_same<int &, decltype((y))>) {}()));
}
} // namespace noexcept_of_lambda

namespace std {
struct destroying_delete_t {
  explicit destroying_delete_t() = default;
};
inline constexpr destroying_delete_t destroying_delete{};
} // namespace std
struct E {
  ~E() noexcept(false) {}
  void operator delete(E *, std::destroying_delete_t) noexcept {}
};
E *qn = nullptr;
static_assert(noexcept(delete (qn)));
struct F {
  ~F() noexcept(false) {}
  void operator delete(F *, std::destroying_delete_t) noexcept(false) {}
};
F *pn = nullptr;
static_assert(!noexcept(delete (pn)));

namespace std {
template <class T> class initializer_list {
  const T *p;
  unsigned long n;

public:
  const T *begin() const;
  const T *end() const;
};
} // namespace std
struct S {
  int a, b;
  ~S() {}
};
int t(S s) {
  auto &[_, _] = s;
  auto &[a1, _] = s;
  S _{1, 2};
  S _{3, 4};
  int _ = 5;
  for (auto [_, _] : {s, s}) {
  }
  return a1;
}
int one() {
  int _ = 3;
  return _;
}
void par(int _) {
  int x = _;
  {
    int _ = x;
    int _ = x;
  }
}

// An ellipsis without a comma behind a default argument that waits for the end of the class.
namespace default_and_ellipsis {
struct S {
  void braces(int = {}...);
  template <class... T> int size(int = sizeof...(T)...);
};
void S::braces(int, ...) {}
void use(S s) { s.braces(), s.braces(1, 2.0), s.size<int>(1, 2); }
} // namespace default_and_ellipsis
