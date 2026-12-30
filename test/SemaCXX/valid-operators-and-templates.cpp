// RUN: %S/Inputs/verify.py %s -std=c++23
// Valid code that was refused: operators, conversions, deduction and constraints.
template <typename T, bool B> using Fn = T() noexcept(B);
struct CB {
  template <typename T> operator Fn<T, true> *();
};
void (*p2)() = CB();
void (*p4)() noexcept = CB();
using size_t = decltype(sizeof(0));
constexpr const char *operator""_trim(const char *p, size_t n) {
  return *p == ' ' ? operator""_trim(p + 1, n - 1) : p;
}
constexpr const char *t = "   "
                          " "_trim
                          "  foo";
static_assert(t[0] == 'f' && t[3] == 0);
struct NTM {
  NTM(const NTM &) noexcept(false);
  NTM(NTM &&) noexcept;
  NTM &operator=(const NTM &) const noexcept(false);
  NTM &operator=(NTM &&) noexcept;
};
struct X14 {
  const NTM a;
  static X14 val();
  static X14 &ref();
};
static_assert(!noexcept(X14::ref() = X14::val()));
struct D8 {
  int n;
  bool can_destroy;
  constexpr ~D8() {
    if (!can_destroy)
      throw 1;
  }
};
template <D8 d> void f8() {}
template <typename T> auto h8(T t) -> decltype(f8<T{1, false}>());
template <typename T> auto h8(T t) -> decltype(f8<T{1, true}>());
void i8() {
  h8(D8());
  f8<D8{0, true}>();
}
template <template <typename> class D> using CT = D<int>;
template <class T> void tp(T **, T **) {}
template <class T> void tp(T *const *, T **) {}
template <class T> void tp(T **, const T **) {}
template <class T> void tp(T *const *, const T **) {}
void c0() {
  void (**p1)();
  void (**p2)();
  tp(p1, p2);
}
template <typename, typename> constexpr bool is_same = false;
template <typename T> constexpr bool is_same<T, T> = true;
struct S19 {
  int i;
  int &j;
};
void cat() {
  int a = 42;
  {
    auto [v, r] = S19{1, a};
    (void)[ v, r ] {
      static_assert(is_same<decltype(v), int>);
      static_assert(is_same<decltype(r), int &>);
    };
  }
  {
    auto [v, r] = S19{1, a};
    (void)[&v, &r ] {
      static_assert(is_same<decltype(v), int>);
      static_assert(is_same<decltype(r), int &>);
      static_assert(is_same<decltype((r)), int &>);
    };
  }
}
namespace n {
template <class T> constexpr bool v = true;
template <bool> struct S {};
} // namespace n
namespace m {
using n::v;
}
template <class T> void fv(n::S<m::v<T>>);
template <class T> void fv(n::S<n::v<T>>) {}
template <class T>
concept IsEmpty = sizeof(T) == 1;
template <int N> struct Opaque {};
struct Empty {};
template <int N> void expect(Opaque<N>);
struct base2 {
  template <IsEmpty T> Opaque<0> foo() { return Opaque<0>(); }
};
struct derived2 : base2 {
  using base2::foo;
  template <class T> Opaque<1> foo() { return Opaque<1>(); }
};
void func() {
  expect<0>(derived2{}.foo<Empty>());
  expect<1>(derived2{}.foo<int>());
}
struct A26 {};
struct E26 {};
struct R26 {
  operator A26 *();
  operator E26 *();
};
struct B26 : R26 {
  operator A26 *();
};
void foo26(B26 c, int A26::*pmf) { int i = c->*pmf; }
enum E1 { one };
struct AO {
  int x;
};
template <typename T> AO operator<=(E1, T);
extern bool test2;
extern decltype(one <= one) test2;
struct ACA {
  ACA &operator=(const ACA &);
  ACA &operator=(volatile ACA &);
};
struct YA {
  mutable ACA a;
};
template <class T>
concept HasA = requires(T t) { t.a(); };
template <class T>
concept HasB = HasA<T> && requires(T t) { t.b(); };
template <class T>
concept HasC = HasB<T> && requires(T t) { t.c(); };
template <typename T> struct CC {
  CC()
    requires HasA<T>
  = default;
  CC()
    requires HasB<T>
  = delete;
  CC()
    requires HasC<T>
  = default;
  CC();
};
struct TA {
  void a();
};
struct TAB {
  void a();
  void b();
};
struct TABC {
  void a();
  void b();
  void c();
};
struct TN {};
static_assert(__is_trivial(CC<TABC>));
static_assert(!__is_trivial(CC<TAB>)); // expected-error {{static assertion failed}}
static_assert(__is_trivial(CC<TA>));
static_assert(!__is_trivial(CC<TN>));
struct Text;
struct TextView {
  const char *p;
};
struct Text {
  operator TextView(this const Text &self);
  operator int(this Text s) { return 1; }
};
int ti = Text();
TextView tv = Text();
template <class... Args> struct SG {};
struct T1 {};
struct U1 {};
template <class... Args> struct BG : SG<Args...>, Args... {};
