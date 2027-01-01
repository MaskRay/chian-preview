// RUN: %S/Inputs/verify.py %s -std=c++20
// Structured bindings and constants.
template <typename, typename> constexpr bool is_same = false;
template <typename T> constexpr bool is_same<T, T> = true;
struct S19 {
  int i;
  int &j;
};
void cat() {
  int a = 42;
  auto [v, r] = S19{1, a};
  static_assert(is_same<decltype(r), int &>);
  auto l1 = [v, r] { static_assert(is_same<decltype(v), int>); };
  auto l2 = [v, r] { static_assert(is_same<decltype(r), int &>); };
  auto l3 = [&v, &r] { static_assert(is_same<decltype(r), int &>); };
  auto l4 = [&v, &r] { static_assert(is_same<decltype((r)), int &>); };
  auto l7 = [v, r] { return v + r; };
  auto l8 = [&] { return v + r + sizeof(v); };
}
int arr[2];
void d2() {
  auto [x, y] = arr;
  auto l1 = [x] { static_assert(is_same<decltype(x), int>); };
  auto &[p, q] = arr;
  auto l2 = [p, &q] {
    static_assert(is_same<decltype(p), int>);
    static_assert(is_same<decltype(q), int>);
    static_assert(is_same<decltype((q)), int &>);
  };
}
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
struct D8 {
  int n;
  bool can_destroy;
  constexpr ~D8() {
    if (!can_destroy)
      throw 1;
  }
};
constexpr D8 good{0, true};
constexpr D8 bad{0, false}; // expected-error {{constexpr variable 'bad' must have constant destruction}}
// The destruction may not access a mutable member, however it gets there.
struct M8 { mutable int n : 3 = 0; mutable int a[2] = {}; };
struct N8 : M8 { int i = 0; constexpr ~N8() { i = 1; } };
constexpr N8 other_member{};
static_assert(*&other_member.i == 0);
// Nor may a later constant expression read one.
constexpr const int *to_mutable = &other_member.a[1];
constexpr int through_pointer = *to_mutable; // expected-error {{constexpr variable 'through_pointer' must be initialized by a constant expression}}
struct O8 : M8 { constexpr ~O8() { n = 1; } };
constexpr O8 by_name{}; // expected-error {{constexpr variable 'by_name' must have constant destruction}}
struct P8 : M8 { constexpr ~P8() { const int *p = &a[1]; if (*p) throw 1; } };
constexpr P8 by_pointer[2]{}; // expected-error {{constexpr variable 'by_pointer' must have constant destruction}}
template <D8 d> void f8() {}
void u() {
  f8<D8{0, true}>();
}
struct ACA {
  ACA &operator=(const ACA &);
  ACA &operator=(volatile ACA &);
};
struct YA {
  mutable ACA a;
};
void ya(YA x, YA y) { x = y; } // expected-error {{object of type 'YA' cannot be assigned because its copy assignment operator is implicitly deleted}}
// A captured binding of a tuple-like class has the type that std::tuple_element gives.
namespace std {
template <class T> struct tuple_size;
template <decltype(sizeof(0)) I, class T> struct tuple_element;
}
struct Pair {
  int value = 1;
  template <int I> int &get() { return value; }
};
template <> struct std::tuple_size<Pair> {
  static constexpr int value = 2;
};
template <> struct std::tuple_element<0, Pair> {
  using type = int;
};
template <> struct std::tuple_element<1, Pair> {
  using type = int &;
};
template <class T> void captured_elements(T pair) {
  auto &[v, r] = pair;
  [&v, &r] { static_assert(is_same<decltype(v), int> && is_same<decltype(r), int &>); }();
  [&v] {
    static_assert(is_same<decltype((v)), int &>);
    return [&v] { static_assert(is_same<decltype(v), int>); };
  }()();
  [v, r] { static_assert(is_same<decltype(v), int> && is_same<decltype(r), int &>); }();
}
template void captured_elements(Pair);
