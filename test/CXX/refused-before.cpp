// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t output
// Valid code of the tests of clang and GCC that was refused.
#include <compare>
#include <initializer_list>
#include <new>
extern "C" int printf(const char *, ...);
int fails;
#define CHECK(x) ((x) ? 0 : (++fails, printf("%d: %s\n", __LINE__, #x)))
namespace atomics {
struct X {
  X(int i) : n(i), c(1) {}
  short n;
  char c;
};
_Atomic(X) a = X(1);
_Atomic(X) b(X(2));
_Atomic(int) i(3);
_Atomic(int) j = 4;
// The byte behind it is compared, too.
struct Bytes {
  char c[3];
  explicit Bytes(char v) : c{v, v, v} {}
};
struct Cell {
  _Atomic(Bytes) v;
  Cell(Bytes b) : v(b) {}
};
bool t() {
  alignas(Cell) char memory[sizeof(Cell)];
  __builtin_memset(memory, 9, sizeof(memory));
  Cell &cell = *new (memory) Cell(Bytes(1));
  Bytes seen(2);
  return !__c11_atomic_compare_exchange_strong(&cell.v, &seen, Bytes(3), 5, 5) && seen.c[2] == 1 &&
         __c11_atomic_compare_exchange_strong(&cell.v, &seen, Bytes(3), 5, 5) && __c11_atomic_load(&cell.v, 5).c[1] == 3;
}
} // namespace atomics
namespace abstract_destructor {
template <typename T> struct Never {
  ~Never() { int arr[-(int)sizeof(T)]; }
};
struct X {
  ~X() {}
};
struct A : virtual Never<int>, X {
  virtual ~A() = 0;
};
A::~A() {}
} // namespace abstract_destructor
namespace deduced_member {
struct X {
  template <typename T> struct C {
    C(T);
  };
};
template <typename U, typename T> auto i(T x, decltype(typename U::C(x)), typename U::template C<T>) { return x; }
template <typename T> X::C<T>::C(T) {}
int t() { return i<X>(1, 2, X::C(3)); }
} // namespace deduced_member
namespace overloads {
struct S {
  static int f(S) { return 1; }
  int f() { return 2; }
};
static int fn() { return 5; }
template <typename T, T v> int test() { return v(); }
int t() { return test<int(), &fn>() + test<int (&)(), fn>() + test<int (*)(), &fn>(); }
struct M {
  void f() {}
  int d;
};
bool has_f = &M::f;
bool has_d = &M::d;
bool has_g = &fn;
} // namespace overloads
namespace aliases {
template <typename T> struct alloc {};
template <typename T> using Alloc = alloc<T>;
template <typename T, typename A = Alloc<T>> struct vector {};
template <typename T> using Vec = vector<T>;
template <template <typename> class F> int h(F<int>) { return 1; }
int t() {
  vector<int> v;
  Alloc<int> a;
  return h<Vec>(v) + h(a) + h<Alloc>(a);
}
} // namespace aliases
namespace consteval_member {
struct S {
  consteval void operator()() {}
};
template <class Fn> constexpr void dispatch(Fn fn) { fn(); }
template <class V> struct value_visitor {
  constexpr void operator()() { visitor(); }
  V &&visitor;
};
template <class V> constexpr auto make_dispatch() { return dispatch<value_visitor<S>>; }
template <class V> constexpr void visit(V &&) { make_dispatch<V>(); }
} // namespace consteval_member
namespace concepts {
template <class T, class U = int>
concept D = true;
template <class T>
concept C = true;
template <D<int>> int g() { return 7; }
template <C> int f() { return 8; }
template <D<int>...> int p() { return 9; }
template <D<int> = char> int q() { return 10; }
int t() { return g<int>() + f<char>() + p<int, char>() + q(); }
} // namespace concepts
namespace no_capture {
struct A {
  int x, y[2];
  int arr[3];
};
int f(int i) {
  constexpr A a = {1, 2, 3, 4, 5, 6};
  return [](int n, int A::*p) { return n >= 0 ? a.arr[n] : n == -1 ? a.*p : a.y[2 - n]; }(i, &A::x);
}
} // namespace no_capture
namespace friends {
template <class T> struct A {
  static int foo();
  int bar();
};
class B {
  template <class T> friend int A<T>::foo();
  template <class T> friend int A<T>::bar();
  B() {}
  int v = 6;
};
template <class T> int A<T>::foo() {
  B b;
  return b.v;
}
template <class T> int A<T>::bar() {
  B b;
  return b.v + 1;
}
int t() { return A<int>::foo() + A<char>().bar(); }
} // namespace friends
namespace values {
struct A {
  int n;
};
struct B {
  int n;
};
struct C : A, B {};
struct D {
  double d;
  C c;
};
extern const int &&u = (123, static_cast<B &&>(0, ((D &&)D{1.0, {{2}, {3}}}).*&D::c).n);
} // namespace values
namespace throws {
int val = 42;
int &ref() { return val ? val : throw 1; }
int t1() { return 1 ? throw val : val; }
int t2(bool x, bool y, int z) { return (x ? throw 1 : y) ? z : throw 2; }
int t3() { return val ? val : throw 1; }
} // namespace throws
namespace specialized {
template <class T> class B {
public:
  static void func();
  class Inner {};
  template <class U> class InnerT {};
};
template <> struct B<int>::Inner {
  static int foo() { return 11; }
};
template <> template <class U> struct B<int>::InnerT {
  static int foo() { return 12; }
};
int t() { return B<int>::Inner::foo() + B<int>::InnerT<int>::foo(); }
} // namespace specialized
namespace numbers {
int t() { return 46; }
typedef __attribute__((vector_size(16))) float V;
union Q {
  V q;
  float s[4];
};
const V a = {1, 2, 3, 4};
Q q = {{(a)}};
} // namespace numbers
namespace nullability {
struct S1 {
  void q() {}
  int d;
};
using MemberPtr = void (S1::*)(void);
MemberPtr _Nonnull qptr = &S1::q;
int S1::*_Nullable dptr = &S1::d;
} // namespace nullability
namespace qualifiers {
struct S {
  int q() { return 5; }
};
using MP = int (S::*)();
typedef int *IP;
int f(int *p) {
  MP _Nonnull a = &S::q;
  IP _Nullable b = p;
  IP __restrict c = p;
  IP const _Nonnull d = p;
  S s;
  return (s.*a)() + *b + *c + *d + *(IP _Nonnull)p + (sizeof(IP _Nullable) == 8);
}
template <class T> int g(T p) {
  T _Nonnull a = p;
  T const _Nullable b = p;
  return *a + *b;
}
int t() {
  int i = 7;
  return f(&i) + g(&i);
}
} // namespace qualifiers

namespace member_functions {
struct S {
  int f() { return 1; }
  int g() { return 2; }
};
using MP = int (S::*)();
MP choose(int i) { return i == 2 ? throw 3 : i ? &S::f : &S::g; }
MP never() { return true ? throw 4 : &S::f; }
typedef int Four __attribute__((vector_size(16)));
int vectors(Four v) { const Four &r = true ? throw 5 : v + v; return r[0]; }
int t() {
  S s;
  int n = (s.*choose(0))() * 10 + (s.*choose(1))();
  try {
    choose(2);
  } catch (int i) {
    n = n * 10 + i;
  }
  try {
    never();
  } catch (int i) {
    n = n * 10 + i;
  }
  try {
    vectors({});
  } catch (int i) {
    n = n * 10 + i;
  }
  return n;
}
} // namespace member_functions

namespace nested_members {
template <class T> struct A {
  struct B {
    T x = 1, y = 2;
  };
};
template <class T> T A<T>::B::*pick(T);
class X {
  template <class T> friend T A<T>::B::*pick(T);
  static const int n = 7;
};
template <class T> T A<T>::B::*pick(T i) { return i == X::n ? &A<T>::B::x : &A<T>::B::y; }
template <class T> T t() {
  typename A<T>::B b;
  T A<T>::B::*p = &A<T>::B::y;
  return b.*p * 100 + b.*pick(T(7)) * 10 + b.*pick(T());
}
} // namespace nested_members

namespace uninstantiated {
// Nothing uses these: what they say about T is not known.
template <class T> int f(int = 0) noexcept(noexcept(T(3))) { return 1; }
template <class T> auto g() {
  auto l = [](int x) -> T { return x; };
  return l;
}
template <class T> void m() {
  const auto l = [](int x) mutable -> typename T::type { return x; };
}
struct X {
  using type = int;
  static constexpr int value = 4;
  template <class T> int h(T::type);
};
template <class T> int X::h(T::type i) { return i; }
template <class T> int k(typename T::type, int = T::value);
template <class T> int k(typename T::type i, int j) { return i + j; }
int t() { return f<int>() + g<int>()(2) + X().h<X>(3) + k<X>(5); }
static_assert(noexcept(f<int>()));
} // namespace uninstantiated
// The parts of a template that name the class itself, and the type of a bound, which yields to that of the elements.
namespace itself {
template <class T> struct A {};
template <class T> struct A<T *> {
  using type = int;
  static const A<T *>::type value = 3;
  static int f();
};
template <class T> int A<T *>::f() {
  A<T *>::type i = value;
  return i;
}
template <int> struct B {
  int f();
};
struct C {
  static constexpr int value = 4;
  template <int N> friend int B<N>::B::f();
};
template <int N> int B<N>::f() { return C::value + N; }
template <class T, T N> int bound(T (&)[N]) { return N * sizeof(T); }
template <class T, T N> int bound(int (*)[N]) { return sizeof(T); }
int t() {
  int i[2];
  unsigned char c[3];
  return A<int *>::f() + B<1>().f() + bound(i) + bound(c) + bound(&i);
}
} // namespace itself

namespace constructors_and_lists {
struct T { int i; T(int i) : i(i) { printf("T%d ", i); } T(const T &o) : i(o.i) { printf("copy%d ", i); } ~T() { printf("~T%d ", i); } };
struct V { int v; V(T t, int i) : v(t.i + i) { printf("V "); } V(int i) : v(i) { printf("V(int) "); } virtual ~V() {} };
struct W : virtual V { using V::V; int w = 7; }; struct X : virtual W, virtual V { using W::W; int x = 8; };
class Private { protected: int i; Private(int i) : i(i) {} friend struct User; }; struct Opened : Private { using Private::Private; int get() { return i; } };
struct User { static int f() { Opened o(42); return o.get(); } };
struct Abstract : virtual V { int a; Abstract() : a(v) {} Abstract(const Abstract &) = default; virtual int f() = 0; }; struct Implicit : virtual V { virtual int f() = 0; int b = 4; }; struct Concrete : Implicit { Concrete() : V(5) {} int f() override { return v + b; } };
struct Counted { int n; Counted(std::initializer_list<int> l) : n(l.size() + 1) {} };
struct Value { int value; }; int pick(Value v) { return v.value; } const char *pick(std::initializer_list<int>) { return ""; }
template <class U> int unnamed(decltype([] {}) (*)[sizeof(U)]) { return sizeof(U); }
struct Empty { struct In {} in; } empty; constexpr int take(Empty) { return 42; } constexpr int taken = take(empty);
struct Bits { long i : 8; unsigned long u : 40; auto operator<=>(const Bits &) const = default; };
// The closure type in the signature of a lambda is no member of its closure type.
inline int in_signature = [](decltype([](int k) { return k + 1; }) x) { return x(0); }({});
void t() {
  printf("%d\n", in_signature);
  { X x(T(3), 1); printf("%d %d %d\n", x.v, x.w, x.x); }
  printf("%d %d\n", User::f(), Concrete().f());
  Counted a[3] = {{1, 2}}; Counted *p = new Counted[2]{}; printf("%d %d %d %d\n", a[0].n, a[2].n, p[1].n, pick({.value = 6}));
  Bits b{3, 5}, c{3, 6}; printf("%d %d %d %d\n", unnamed<long>(nullptr), taken, int{b.i}, b < c && (b.i <=> c.i) == 0);
}
} // namespace constructors_and_lists

// The result of an overrider is converted to the type of the function that is called.
namespace covariant {
struct X1 { constexpr virtual const X1 *f() const { return this; } constexpr virtual const X1 &g() const { return *this; } }; struct Y { int m = 0; };
struct X2 : Y, X1 { constexpr const X2 *f() const override { return this; } constexpr const X2 &g() const override { return *this; } };
constexpr X1 x1; constexpr X2 x2; constexpr const X1 &r2 = x2; static_assert(x1.f() == &x1 && r2.f() == &r2 && &r2.g() == &r2 && x2.f() == &x2);
} // namespace covariant

// Deduced from a base; an array that a cast makes in C++20.
namespace casts {
template <class T> struct A { int i; };
struct B : A<int> {} b;
A a(b), a2{b};
static_assert(__is_same(decltype(a), A<int>) && __is_same(decltype(a2), A<int>));
#if __cplusplus >= 202002L
int (&&r)[3] = static_cast<int[3]>(42);
int (&&r1)[1] = static_cast<int[]>(1.3);
struct S { int i, j; };
struct M { int i; constexpr M(S s) : i(s.j) {} };
M m[1]({{1, 2}});
int narrowed[2](1.5, 2), *const allocated = new int[2](1.5, 2);
#endif
} // namespace casts

// {} leaves the bound to the default argument.
namespace bounds {
template <int M, int N = 5> constexpr int f(int (&&)[N]) { return N; }
static_assert(f<5>({}) == 5 && f<5>({1, 2}) == 2);
} // namespace bounds

// A type that depends on parameters and says nothing about them can be const itself.
namespace own_qualifiers {
template <class T> struct Const { typedef const T type; };
template <class T> struct Box {};
template <class T> void explicitly(typename Const<T>::type *) {}
template <> void explicitly<int>(const int *) {}
template <class T, class U> struct Matches { static const bool value = false; };
template <class T> struct Matches<T, Box<typename Const<T>::type>> { static const bool value = true; };
static_assert(Matches<int, Box<const int>>::value && !Matches<int, Box<int>>::value, "");
} // namespace own_qualifiers

// Overloads: a reference to an array goes before a pointer that adds const.
namespace array_or_pointer {
int numbers[4];
const int constants[4] = {};
int f(const int *);
char f(const int (&)[4]);
int g(const int *);
template <class T> char g(const T &);
static_assert(sizeof(f(numbers)) == 1 && sizeof(g(numbers)) == 1 && sizeof(g(constants)) == sizeof(int));
} // namespace array_or_pointer

// const U &... is more specialized than U &...
namespace constant_packs {
template <class T, class... U> int f(U &...);
template <class T, class... U> char f(const U &...);
const int constant = 0;
static_assert(sizeof(f<int>(constant)) == 1);
} // namespace constant_packs

// The operators and functions of an enumeration make it a range.
namespace enum_range {
enum Digit { First, Last = 3 };
constexpr Digit operator*(Digit d) { return d; }
constexpr Digit operator++(Digit &d) { return d = Digit(d + 1); }
constexpr Digit begin(Digit d) { return d; }
constexpr Digit end(Digit) { return Last; }
constexpr int sum() {
  int result = 0;
  for (Digit d : First)
    result += d + 1;
  return result;
}
static_assert(sum() == 6);
} // namespace enum_range

// The body of a lambda reads constants that it captures as an object.
namespace captured_constants {
struct A {
  int i, a[3];
  constexpr int get(const int &) const { return i; }
};
constexpr int sum(const A &a) { return a.a[0] + a.a[1] + a.a[2]; }
void function() {
  constexpr A a = {42, {1, 2, 3}};
  static constexpr A s = {7, {4, 5, 6}};
  constexpr const A &r = s;
  [&](auto x) {
    constexpr int y = a.get(x);
    static_assert(y == 42 && sum(a) == 6);
  }(24);
  [=] {
    constexpr A copy = a;
    static_assert(sum(copy) == 6);
  }();
  [a] { static_assert(sum(a) == 6); }();
  [&] { [&] { static_assert(r.get(1) == 7 && sum(a) == 6); }(); }();
}
} // namespace captured_constants

// Structured bindings of objects that constant expressions know.
namespace constant_bindings {
struct Pair { int first, second; };
struct Bits { unsigned low : 3, high : 5; };
int array[2];
Pair pair;
void function() {
  auto &[x, y] = array;
  static_assert(&x == &array[0] && &y == array + 1);
  auto &[first, second] = pair;
  static_assert(&first == &pair.first && &second != &pair.first);
  static constexpr Bits bits{1, 2};
  const auto &[low, high] = bits;
  static_assert(low == 1 && high == 2);
}
} // namespace constant_bindings

int main() {
  CHECK(itself::t() == 27);
  CHECK(atomics::i == 3 && atomics::j == 4 && atomics::t());
  CHECK(deduced_member::t() == 1);
  CHECK(overloads::t() == 15);
  CHECK(overloads::has_f && overloads::has_d && overloads::has_g);
  CHECK(aliases::t() == 3);
  CHECK(concepts::t() == 34);
  CHECK(no_capture::f(1) == 5 && no_capture::f(-1) == 1);
  CHECK(friends::t() == 13);
  CHECK(values::u == 3);
  CHECK(&throws::ref() == &throws::val && throws::t3() == 42 && throws::t2(false, true, 3) == 3);
  int caught = 0;
  try {
    throws::t1();
  } catch (int i) {
    caught = i;
  }
  CHECK(caught == 42);
  CHECK(specialized::t() == 23);
  CHECK(numbers::t() == 46 && numbers::q.s[2] == 3);
  CHECK(qualifiers::t() == 48);
  CHECK(member_functions::t() == 21345);
  CHECK(nested_members::t<int>() == 212 && nested_members::t<long>() == 212);
  CHECK(uninstantiated::t() == 15);
  constructors_and_lists::t();
  return fails;
}
