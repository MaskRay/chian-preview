// __PRETTY_FUNCTION__ has the types of the signature as they are written, with the parameters of the templates around.
// RUN: env CXXFLAGS="-std=c++20 -w" %S/Inputs/compare.sh %s %t output
#include <concepts>
#include <cstdio>
#include <string>
#define SHOW puts(__PRETTY_FUNCTION__)
using std::string;
typedef int Array[3];
typedef int Function(int);
typedef int *Pointer;
template <class T> struct Id { using type = T; };
// Takes the place of C in templates() first, without a name.
template <template <class> class> constexpr bool is_tagged = false;
template <class> struct Tagged {};
template <> constexpr bool is_tagged<Tagged> = true;

namespace plain {
struct S {
  struct Inner {};
  S(size_t, const S * = nullptr) { SHOW; }
  operator Pointer() const { SHOW; return nullptr; }
  virtual size_t result(Inner, S *) const { SHOW; return 0; }
  static Pointer fixed(struct S &, std::size_t) { SHOW; return nullptr; }
  void quals(Pointer) const volatile && noexcept { SHOW; }
  template <class T> void later(T, Inner, Id<T> *);
};
template <class U> void S::later(U, Inner, Id<U> *) { SHOW; }
void declared(std::string, int[], Array);
void declared(string, int *, Array) { SHOW; }
void decayed(const Array, Array *, Array &, int[4], Function, Function *, int(int), int (*)(Pointer, size_t)) { SHOW; }
void qualified(const Pointer, const Pointer *const *, unsigned const, S const &, volatile int *const volatile *) { SHOW; }
void of_types(decltype(S::fixed) *, __underlying_type(std::byte) *, enum std::byte, string::size_type) { SHOW; }
int (*array_result(Pointer))[3] { SHOW; return nullptr; }
Function *function_result() { SHOW; return nullptr; }
auto trailing() -> Pointer { SHOW; return nullptr; }
decltype(auto) deduced(int &x) { SHOW; return (x); }
std::same_as<int> decltype(auto) placeholder(int x, std::integral auto) { SHOW; return x; }
const auto &reference(const int &x) { SHOW; return x; }
} // namespace plain

namespace of_templates {
template <class T, int N = 3> struct A {
  using Own = T;
  using Size = size_t;
  struct Inner {
    template <class U> void both(U, T, Inner) { SHOW; }
  };
  A() {}
  A(T, const A &) { SHOW; }
  void named(Own, typename Id<T>::type, Inner, A, A<T *, N + 1> *);
  Size sized(Size, const Size *) { SHOW; return 0; }
  T bounds(T (&)[N], T[N], int (&)[N + 1], decltype(T()) = {}) const & { SHOW; return T(); }
  void alignment(int (*)[alignof(T)], int (*)[__alignof__(T)]) { SHOW; }
  static A *members(T A::*, void (A::*)(T)) { SHOW; return nullptr; }
  template <class U, int M> auto deduced(U, T (&)[M]) { SHOW; return U(); }
  auto trailing(T t) -> decltype(t) { SHOW; return t; }
  operator T *() { SHOW; return nullptr; }
  friend void friendly(A, T) { SHOW; }
};
template <class X, int M> void A<X, M>::named(Own, typename Id<X>::type, Inner, A, A<X *, M + 1> *) { SHOW; }
template <class T> struct A<T *, 7> {
  T *partial(A, T) { SHOW; return nullptr; }
};
template <> struct A<char, 1> {
  void full(A, string) { SHOW; }
};
template <class... T> struct Pack {
  template <class... U> void f(U &&..., T..., Id<T> *...) { SHOW; }
};
template <template <class> class C, class T> C<T> templates(C<T>, C<int>) { SHOW; return {}; }
template <std::integral T> void constrained(T, std::integral auto, const std::integral auto &, auto...) { SHOW; }
template <class T> void specialized(T, string) { SHOW; }
template <> void specialized(size_t, string) { SHOW; }
// Whether an argument is the default one is found without the defaults behind it, which follow from the argument and
// would be errors with the default in its place.
struct First { template <class T> auto operator()(T t) const { return t.id; } };
struct Second { int operator()(int x) const { return x; } };
template <class F, class T> using Key = decltype(F{}(T()));
template <class T, class F = First, class H = Key<F, T> *> struct B { void f() { SHOW; } };
} // namespace of_templates

// The values of template arguments of class types are spelled out, which reflection libraries read.
namespace values {
enum E { Zero, One };
struct P { int a; bool b; char c; E e; };
struct Q { P p; int n; };
struct Arrays { int v[3]; char s[4]; };
struct Base { int b; };
struct D : Base { int d; };
union U { int i; float f; };
struct F { double d; float f; long l; unsigned u; };
struct Holds { int a, b; void member() {} };
int global;
constexpr int table[4]{};
void function() {}
struct Pointers { const int *p; int *q; int Holds::*m; void (Holds::*g)(); void (*f)(); decltype(nullptr) z; };
struct References { int &a; const int &b; };
struct Empty {};
struct Overlaps { int i; [[no_unique_address]] Empty e; };
template <class T> extern const T external;
struct Named { int member; };
template <class T> union Storage { char none; T value; constexpr Storage() : value() {} };
template <class T> inline constexpr Storage<T> storage{};
template <auto V> void show() { SHOW; }
void run() {
  show<values::P{1, true, 'x', One}>(), show<values::Q{{2, false, 0, Zero}, -3}>(), show<values::Arrays{{1, 2, 0}, "ab"}>(), show<values::D{{1}, 2}>();
  show<values::U{.f = 1.5f}>(), show<values::U{}>(), show<values::F{1.5, 2.25f, -4, 5u}>(), show<values::Q{}>(), show<values::Pointers{}>();
  show<values::Pointers{&table[2], &global, &Holds::b, &Holds::member, function, nullptr}>();
  show<values::References{global, table[1]}>(), show<values::References{global, external<Named>.member}>();
  // The first member at the offset is not what is pointed to: "e" overlaps "i".
  show<&external<Overlaps>.e>(), show<&external<Overlaps>.i>();
  // The first member of the union is not what is pointed to.
  show<values::Pointers{&storage<Holds>.value.b}>(), show<values::Pointers{&storage<Holds>.value.a}>();
}
} // namespace values
int main() {
  values::run();
  using namespace plain;
  using namespace of_templates;
  int array[3] = {}, four[4] = {}, x = 1;
  S s(1);
  s.operator Pointer(), s.result({}, &s), S::fixed(s, 1), static_cast<S &&>(s).quals(&x), s.later<int>(1, {}, nullptr);
  declared("", array, array), decayed(array, &array, array, four, 0, 0, 0, 0), qualified(&x, 0, 1, s, 0);
  of_types(0, 0, {}, 1), array_result(0), function_result(), trailing(), deduced(x), placeholder(x, 1), reference(x);
  A<int> a, b(1, a);
  a.named(1, 1, {}, a, nullptr), a.bounds(array, array, four), a.alignment(0, 0), a.members(0, 0), a.sized(1, nullptr), a.deduced(1L, array), a.trailing(1);
  a.operator int *(), friendly(a, 1), A<int>::Inner().both(1L, 1, {});
  A<int *, 7>().partial({}, 1), A<char, 1>().full({}, "");
  Pack<int, char>().f<long>(1L, 1, 'c', nullptr, nullptr), templates(Id<char>(), Id<int>()), B<int, Second>().f();
  constrained(1, 1, 1, 'c', 1), specialized(1, ""), specialized(size_t(1), "");
  [](Pointer, size_t) { SHOW; }(&x, 1), [](auto, Pointer) -> size_t { SHOW; return 1; }(1, &x);
}
