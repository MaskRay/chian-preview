// RUN: env CXXFLAGS=-std=c++20 LAMVILFLAGS=-fnew-frontend %S/Inputs/compare.sh %s %t output
// Valid code of GCC's tests that the new front end refused.
#include <compare>
#include <initializer_list>
#include <tuple>
#include <typeinfo>
extern "C" int printf(const char *, ...);
int fails;
#define CHECK(x) ((x) ? 0 : (++fails, printf("%d: %s\n", __LINE__, #x)))
template <class A, class B> struct Same {
  static const bool value = false;
};
template <class A> struct Same<A, A> {
  static const bool value = true;
  typedef A type;
};

namespace frames {
// Only the analysis knows the members of A<decltype(v)> where v is a local variable.
int &&f(const int &i) { return (int &&)i; }
template <class T> struct Plain;
template <class T> struct Plain<T &> {
  typedef T type;
};
int t() {
  int i = 4, *p = &i;
  static_assert(Same<decltype(f(i)), int &&>::value);
  typedef Plain<decltype(*p)>::type at;
  at copy = *p;
  return copy + Same<decltype(i), int>::value;
}
} // namespace frames

namespace friends {
template <class T> struct A {
  int f(), g();
  template <class U> int h(U);
};
class C {
  template <class T> friend int A<T>::f();
  template <class T> template <class U> friend int A<T>::h(U);
  static const int m = 7;
};
template <class T> int A<T>::f() { return C::m; }
template <class T> template <class U> int A<T>::h(U) { return C::m + 1; }
template <class T> struct S {
  int foo() { return S<int>::bar(); }

private:
  template <class U> friend int S<U>::foo();
  static int bar() { return 3; }
};
int t() { return A<int>().f() + A<char>().h(1) + S<char>().foo(); }
} // namespace friends

namespace function_types {
typedef int F(int);
template <class T> using Fn = T(T);
F f;
struct S {
  F m;
  static F s;
  virtual F v = 0;
  Fn<int> a;
};
struct D : S {
  int v(int x) { return x + 3; }
};
template <class T> struct A {
  typedef T G(T);
  G m;
};
int S::m(int x) { return x; }
int S::s(int x) { return x + 1; }
int S::a(int x) { return x + 2; }
template <class T> T A<T>::m(T x) { return x + 4; }
int t() {
  D d;
  S &s = d;
  return f(0) + 10 * s.m(1) + 100 * S::s(1) + 1000 * s.a(1) + 10000 * s.v(1) + 100000 * A<int>().m(1);
}
int f(int x) { return x + 6; }
} // namespace function_types

namespace special_members {
int r;
// The template fits better than what copies or moves const objects.
struct A {
  A() {}
  A(const A &) throw() {}
  template <class T> A(T &) { r += 1; }
};
struct B {
  B() {}
  B(B &) throw() {}
};
struct C : A, B {};
template <class T> struct M {
  M() {}
  M(const volatile M &&) = delete;
  M &operator=(const volatile M &&) = delete;
  template <class U> M(M<U> &&) { r += 10; }
  template <class U> M &operator=(M<U> &&) {
    r += 100;
    return *this;
  }
};
struct N {
  M<int> a;
  N() = default;
};
// Returned and thrown as an lvalue.
B b() {
  B b;
  return b;
}
struct Deleted {
  Deleted() = delete;
};
template <class T, class = decltype(T())> char (&g(int))[1];
template <class T> char (&g(...))[2];
static_assert(sizeof(g<Deleted>(0)) == 2);
struct P {
  int i;
  constexpr P(int, int i = num) : i(i) {}

private:
  static const int num = 42;
};
struct Q : P {
  using P::P;
};
constexpr Q q(24);
struct Itself {
  Itself(const Itself & = *(Itself *)&r) { r += 1000; }
  Itself(std::initializer_list<int>) = delete;
};
void take(Itself) {}
int t() {
  C c;
  static_assert(!noexcept(C(c)));
  C d(c);
  N n = N(), o((N &&)n);
  n = N();
  b();
  take({});
  return r + q.i;
}
} // namespace special_members

namespace templates {
struct Number {
  constexpr operator int() { return 24; }
};
template <int I> int f() { return I; }
template <class T> int g(T t) { return f<t>(); }
template <class T, int (*)(T, T)> struct A {};
template <class T> int c1(T, T) { return 0; }
int c2(char, char) { return 0; }
template <class T> int h(A<T, c1> &) { return 1; }
template <class T> int h(A<T, c2> &) { return 2; }
template <class T> struct Base : T {};
template <class T> Base<T> open(T);
decltype(open(42)) *p;
struct Convert {
  template <class T> operator T();
};
template <class T> Convert::operator T() { return 9; }
template Convert::operator int();
struct Late {
  void f(auto) noexcept(B);
  static constexpr bool B = true;
};
static_assert(noexcept(Late().f(0)));
template <class T> struct E {
  enum E1 : int;
  enum class E2 : T;
};
template <class T> enum E<T>::E1 : int { e1 = 5 };
template <class T> enum class E<T>::E2 : T { e2 = 6 };
enum E<int>::E1 x1 = E<int>::e1;
template <class T> struct X {
  static int x;
};
template <class T> int X<T>::x(Same<T, int>::value);
int t() {
  A<char, c1> a;
  A<char, c2> b;
  return g(Number()) + h(a) * 100 + h(b) * 1000 + int(Convert()) * 10000 + x1 + int(E<int>::E2::e2) + X<int>::x;
}
} // namespace templates

namespace syntax {
int ****[[gnu::format(printf, 1, 2)]] foo(const char *, ...);
int i[[ and, bitor, xor_eq, compl]];
struct B {
  int i;
};
typedef struct B B [[gnu::aligned(16)]];
struct B b2;
B b3;
static_assert(alignof(b3) == 16 && alignof(b2) == 4);
typedef double Matrix[2][2] __attribute__((aligned(16)));
static_assert(alignof(Matrix) == 16 && alignof(const Matrix) == 16);
template <unsigned N> using U = char *[[gnu::aligned(N)]] *;
U<8> u;
struct D : B {
  D() : decltype(b2)() { i = 8; }
};
D in_base;
static_assert(__builtin_object_size(&in_base.i, 0) == 4 && __builtin_object_size(&in_base.i, 1) == 4);
int f() { return 1; }
// A null pointer to a member function that is cast twice, of a class that is not complete.
struct Later;
typedef void (Later::*Method)();
typedef void (Later::*ConstMethod)() const;
ConstMethod no_methods[2] = {(ConstMethod)(Method)0};
// Each instance computes the bound in the cast.
int num_bounds;
template <class T> int stride(T) {
  auto p = (int(*)[++num_bounds])&num_bounds;
  return (char *)(p + 1) - (char *)p;
}
int t() {
  auto a = new int[i + 1][[]][42][[]];
  delete[] a;
  auto (*fp)() = f;
  auto(x) = 2;
  __extension__ using T = B;
  __extension__ namespace here = syntax;
  __extension__ static_assert(sizeof(T) == sizeof(here::B));
  long n = 5;
  ++(long &)n;
  return fp() + x + D().i + (n == 6 && stride(1) == 4 && stride('c') == 8 && !no_methods[0] && !no_methods[1]);
}
} // namespace syntax

namespace values_and_members {
template <class T, T v = 0> struct M {
  static const int value = 1;
};
template <class T, T *p = nullptr> struct N {};
template <class U> struct P {
  static const int value = 0;
};
template <class T> struct P<M<T>> {
  static const int value = 2;
};
template <class T> struct P<N<T>> {
  static const int value = 3;
};
template <class T> int deduced(N<T>) { return sizeof(T); }
void operator""
             "" _x(unsigned long long);

// B is abstract: the destructor of its virtual base is for C to call.
class C;
struct A {
  A() {}

private:
  ~A() {}
  friend class C;
};
struct B : virtual A {
  virtual int f() = 0;
};
struct C : B {
  C() {}
  ~C() {}
  int f() { return 4; }
};

struct Bits {
  unsigned char : 1, : 7;
};
struct Named : Bits {
  constexpr Named() : a(1), b(2) {}
  unsigned char : 1, a : 1, b : 2;
};
struct Outer : Named {
  constexpr Outer() {}
  unsigned char : 1, : 7;
};
int t() {
  static constexpr Outer o;
  const auto &[a, b] = o;
  using EE = enum E { y = 5 };
  C c;
  return P<M<char>>::value + P<M<char, 1>>::value + P<N<int>>::value * 10 + deduced(N<short>()) * 100 + c.f() * 1000 +
         (a + b) * 10000 + (EE::y + y) * 100000;
}
} // namespace values_and_members

// The template that a using-declaration names is known in an instance only.
namespace imported_templates {
struct Tokens {
protected:
  template <class T> struct Token {
    static const int size = sizeof(T);
  };
};
template <class A> struct Impl : Tokens {};
template <class A> struct Trailing : private Impl<A> {
  using Parent = Impl<A>;

public:
  using Parent::Token;
};
struct Info final : Trailing<Info> {
  int count(Token<char>) const { return 1; }
  int count(Token<short>) const { return Token<short>::size * 10; }
  int all() const { return count(Token<char>()) + count(Token<short>()); }
};
int t() { return Info().all(); }
} // namespace imported_templates

// What an inline namespace has hides what a using-directive names.
namespace inline_first {
namespace c {
int f() { return 1; }
} // namespace c
namespace b {
using namespace c;
inline namespace b1 {
int f() { return 2; }
} // namespace b1
} // namespace b
namespace a {
using namespace b;
}
int t() { return a::f() + b::f(); }
} // namespace inline_first

namespace later_llvm {
// The parameter of the definition is not const.
int increment(const int i);
int increment(int i) { return ++i; }

// The member hides the enumeration of the same name, but not behind "enum" and in front of "::".
struct Level {
  enum Kind : int { Low = 3, High };
  enum class Stage { First, Last };
  Stage get() const { return Stage; }
  int Kind = 4;
  Stage Stage = Stage::Last;
};
int last(const Level &l, enum Level::Stage s = Level::Stage::Last) { return l.get() == s && l.Kind == l.Kind::High; }

// The friend is the member of Switch.
struct Switch {
  template <class A, class B> class Iterator;
  template <class A> class Handle {
    A value;
    template <class, class> friend class Iterator;

  public:
    Handle(A a) : value(a) {}
  };
  template <class A, class B> class Iterator {
    Handle<A> h;

  public:
    Iterator(A a) : h(a) {}
    int get() { return h.value; }
  };
};

// The copy in the lambda is the first that needs the whole class.
template <class T> struct Record {
  Record() = default;
  Record(int *p) : p(p) {}
  int *p;
};
int capture(const Record<char> &r) {
  auto l = [r] { return 1; };
  return sizeof(l) == sizeof(int *);
}

// A constructor that is defaulted behind the class is one of the user: no zeros come first.
template <class T> struct Late {
  T value;
  Late();
};
template <class T> Late<T>::Late() = default;
int late() {
  alignas(Late<int>) unsigned char memory[sizeof(Late<int>)] = {7};
  return (new (memory) Late<int>())->value;
}
// To compare the friends f asks for Nested while its class is still open.
struct Other {
  friend bool f(Other);
};
template <class T> struct Special;
template <> struct Special<int> {
  struct Nested {
    friend bool f(Nested) { return true; }
  };
};

struct Constant {
  const char a[2];
};
Constant constants[2][2] = {{{"a"}}};
// Nothing but the access needs `Case` to be complete.
template <class H> struct Iter {
  using T = typename H::Type;
  T value;
};
template <class S> class Handle {
protected:
  using Type = S;
};
template <class S> class Case : public Handle<S> {
  friend struct Iter<Case>;
};
Iter<Case<int>> of_friend = {4};
int t() {
  return f(Special<int>::Nested()) * 100000 + constants[1][1].a[0] + increment(1) + last(Level()) * 10 +
         Switch::Iterator<int, int>(3).get() * 100 + capture(nullptr) * 1000 + late() * 10000 +
         of_friend.value * 1000000;
}
} // namespace later_llvm

// Bodies that nothing used were not checked.
namespace unused_bodies {
class Outer;
namespace inner {
// The union of this namespace, not the class around it.
class A {
  static int f() { return 1; }
  friend union Outer;
};
union Outer {
  int g() { return A::f(); }
};
} // namespace inner
class B {
  friend struct C;
  static struct C &object();
  static int f() { return 2; }
};
struct C {
  int g() { return B::f(); }
};
int constants(int i) {
  const int a = 3;
  constexpr int list[3] = {1, 2, 0};
  struct Local {
    int f(int i) { return (a ? (i, a) : a) * 10 + list[a ? list[2] : list[a]]; }
  };
  return Local().f(i);
}
int t() { return inner::Outer().g() * 1000 + C().g() * 100 + constants(5); }
} // namespace unused_bodies

namespace partial_specializations {
template <int X, int Y, int (*P)[Y]> struct A { int n = 1; };
int array[5];
// The bound comes from another argument.
template <int X> struct A<X, 5, &array> { int n = 2; };
struct C {
  void f(bool) {}
  void g(char) {}
};
template <auto... F> struct B { int n = 10; };
template <class... P, void (C::*...F)(P)> struct B<F...> { int n = 20; };
template <class T> struct D {
  template <int N, int M> struct E { int n = 100; };
  // T is a parameter of D, not of the specialization.
  template <int N> struct E<N, T::m> { int n = 200; };
};
struct M { static const int m = 4; };
int t() { return A<6, 5, &array>().n + B<&C::f, &C::g>().n + D<M>::E<1, 4>().n; }
} // namespace partial_specializations

// Of the headers of the library.
namespace library {
// The constraints of the guides are for a specialization, too: tuple<>.
int guides(int x) {
  auto a = std::tuple{1, x};
  std::tuple b("w", x, 'c');
  return sizeof(a) + std::get<1>(b);
}
std::tuple<int, int &, int &&> references(int, int &, int &&);
template <class T> void bind(T &&t) {
  auto &&[v, r, rr] = t;
  static_assert(__is_same(decltype(v), int) && __is_same(decltype(r), int &) && __is_same(decltype(rr), int &&));
}
void (*const binds)(std::tuple<int, int &, int &&> &&) = bind;
struct Base {
  virtual void f() {}
};
struct Derived : Base {};
constexpr Derived derived;
static_assert(&typeid(derived) == &typeid(Derived));
// The implicit == of a friend <=> is a friend.
struct Ordered {
  int i;
  friend auto operator<=>(const Ordered &, const Ordered &) = default;
};
int t() {
  Ordered a{42}, b{24};
  return guides(5) * 10 + (a == a && a != b && b < a && b <= a);
}
} // namespace library

// What libc++ and its tests need.
namespace libcxx {
template <class T> void escape(T &v) { asm volatile("" : "+r,m"(v) : : "memory"); }

// The aligned functions of a program that declares only std::align_val_t.
void *get() { return ::operator new(64, std::align_val_t(64)); }
void release(void *p) {
  ::operator delete(p, std::align_val_t(64));
  operator delete[](get(), 64ul, std::align_val_t(64));
  __builtin_operator_delete(get(), std::align_val_t(64));
}

// Without arguments the constructor of the primary template names members that the specialization does not have.
template <class T, class...> struct First {
  typedef T type;
};
template <bool, class T> struct EnableIf {};
template <class T> struct EnableIf<true, T> {
  typedef T type;
};
template <class... T> struct Tuple {
  template <class... U> struct Accepts {
    static constexpr bool value = sizeof(typename First<U...>::type) > 0;
  };
  Tuple();
  template <class... U, typename EnableIf<Accepts<U...>::value, int>::type = 0> Tuple(U &&...);
};
template <> struct Tuple<> {
  Tuple();
};
static_assert(__is_same(decltype(Tuple{}), Tuple<>));

// The type V<int> is no template, but the name of V inside of it is.
template <template <class...> class C> constexpr int to() { return 2; }
template <class C> constexpr int to() { return 1; }
template <template <class...> class C> constexpr int only() { return 3; }
template <class T> struct V {
  static constexpr int own = only<V>();
};
static_assert(to<V<int>>() == 1 && to<V>() == 2 && V<int>::own == 3);
template <class T, template <class> class U = T::template V> struct OfMember {
  U<char> u;
};
struct D : V<int> {};
static_assert(OfMember<V<int>>().u.own == 3 && OfMember<D>().u.own == 3);

// The other arguments say what the type of a value is.
template <class T, T N, int> struct Log {};
template <unsigned N, int R> struct Log<unsigned, N, R> {
  static constexpr int value = 1;
};
template <int R> struct Log<unsigned, 0, R> {
  static constexpr int value = 2;
};
static_assert(Log<unsigned, 4, 5>::value == 1 && Log<unsigned, 0, 5>::value == 2);

template <class T> T &&declval();
struct Incomplete;
template <class T> constexpr bool takes = requires(T f) { f(declval<Incomplete (&&)[2][2]>()); };
struct Elements {
  template <class T, unsigned long N> int operator()(T (&)[N]) const;
};
static_assert(!takes<Elements>);

// A class is literal by a template of a constructor, too.
struct Literal {
  int i;
  template <int = 0> constexpr Literal() : i(1) {}
  Literal(const Literal &) = default;
};
template <Literal> struct WithLiteral {};
WithLiteral<Literal{}> with_literal;

// Vector<Many> is an error with the allocator of int, but another constructor is chosen.
template <class T> struct Allocator {
  typedef T value_type;
};
template <class A> using ValueOf = typename A::value_type;
template <class T, class A = Allocator<T>> struct Vector {
  static_assert(__is_same(ValueOf<A>, T));
  typedef T Value;
  Vector(unsigned long, const A &);
  Vector(unsigned long, const T &) {}
  template <class U = A, typename EnableIf<sizeof(U) == 2, int>::type = 0> Vector(int, const T &);
};
struct Many {
  typedef int value_type;
};
int deduced() {
  Vector v(1ul, Many());
  return Same<decltype(v)::Value, Many>::value && Same<decltype(v), Vector<Many>>::value;
}

// The constructor would make Item<Many>, but it takes no lvalue.
template <class T> struct Item {
  static_assert(!Same<T, Many>::value);
  T item;
  explicit Item(T &&i) : item(static_cast<T &&>(i)) {}
};
template <class T> Item(T &&) -> Item<T>;
bool by_reference(Many &m) {
  Item i(m);
  return Same<decltype(i), Item<Many &>>::value;
}

// The friends of Any<void> are found, which no object has made complete.
template <class T> struct Pointer {};
template <class T, int = 0> struct Any {
  Any() {}
  template <class U> Any(Pointer<U>) {}
  friend int operator!=(Any, Any) { return 4; }
};
template <class T, class U> struct Node {};
int friends(Pointer<Node<int, Any<void>>> a, Pointer<Node<long, Any<void>>> b) { return a != b; }

// T and a stand for the same number of elements. The name says that the operand is in parentheses.
template <class... T> struct Types {
  typedef int type;
};
template <class... T> using TypeOf = typename Types<T...>::type;
template <class... T> auto count(T &&...a) -> TypeOf<decltype((static_cast<T &&>(a).i))...> { return sizeof...(T); }

// A member can be in the padding of the base, which is no part of the copy.
struct Padded {
  short a;
  char b;
  constexpr Padded(short a, char b) : a(a), b(b) {}
};
struct InPadding : Padded {
  char c;
  constexpr InPadding(short a, char b, char c) : Padded(a, b), c(c) {}
};
constexpr int copied() {
  InPadding from(1, 2, 3), to(4, 5, 6);
  __builtin_memmove(static_cast<Padded *>(&to), static_cast<Padded *>(&from), sizeof(Padded));
  return to.a * 100 + to.b * 10 + to.c;
}
static_assert(copied() == 126);

int first(const int *p) {
  __builtin_assume_dereferenceable(p, sizeof(int));
  return *p;
}
int t() {
  int i = 5;
  Many many;
  escape(i);
  release(get());
  return first(&i) * 1000 + (deduced() + by_reference(many)) * 100 + friends({}, {}) * 10 + count(Literal(), Literal());
}
} // namespace libcxx

namespace arguments {
template <class T> void set(T *) {}
template <class T, class U> void set(T *, U) {}
template <class U> int two(void (*)(int *, U), U) { return sizeof(U); }
template <class T> int may_throw() noexcept(sizeof(T) == 1) { return sizeof(T); }
int (*quiet)() noexcept = may_throw<char>;
struct Pinned {
  Pinned() {}
  Pinned(Pinned &) = delete;
};
Pinned make() { return {}; }
Pinned pinned{make()};
template <class T> struct Tag {};
int num_made;
struct FromTag {
  template <class T> FromTag(Tag<T>, int i = 1) { num_made += i; }
};
constexpr _Atomic(int) atomic = 3;
int t() {
  FromTag(Tag<int>());
  FromTag(Tag<int>(), 2);
  return two(&set<int>, 'c') + quiet() * 10 + num_made * 100 + (atomic == 3) * 1000;
}
} // namespace arguments

namespace constraints {
template <class A, class B>
concept Is = __is_same(A, B);
int add(auto a, Is<decltype(a)> auto b) { return a + b; }
int add(auto a, auto b) { return 9; }
template int add(int, int);
int t() {
  auto times = [](auto a, Is<decltype(a)> auto... b) { return (a * ... * b); };
  return add(1, 2) * 100 + add(1, 'c') * 10 + times(2, 3);
}
} // namespace constraints

// These compiled, with a wrong result.
namespace typedef_attributes {
typedef double Aligned __attribute__((aligned(32)));
typedef float Vec __attribute__((vector_size(16)));
typedef float UnalignedVec __attribute__((vector_size(16), aligned(4)));
template <class T> struct Pair {
  char c;
  T t;
};
template <class... T> constexpr int sum = (alignof(T) + ...);
template <class T> using Alias = T;
int t() {
  static_assert(sizeof(Pair<UnalignedVec>) == 32 && sizeof(Pair<Vec>) == 32 && alignof(UnalignedVec) == 4);
  static_assert(alignof(Alias<double>) == 8 && alignof(Alias<Aligned>) == 32 && alignof(Alias<double>) == 8);
  return sizeof(Pair<Aligned>) * 100 + sum<Aligned, Aligned>;
}
} // namespace typedef_attributes

namespace literals {
struct Slice {
  const int *p;
  int n;
};
Slice changing = {(int[]){1, 2, 3}, 3};
constexpr Slice constant = {(const int[]){4, 5}, 2};
static_assert(constant.p[1] == 5);
const Slice nested[] = {{(const int[]){6}, 1}, {(const int[]){7, 8}, 2}};
const char *const *names = (const char *const[]){"ab", "cd"};
int once = ((int[]){9, 1})[1];
char *text = (char[5]){"abc"};
struct WithDefault {
  const int *p = (const int[]){1, 6};
  WithDefault() {}
  WithDefault(int) {}
};
WithDefault *made = new WithDefault(1);
int argument(const int *p = (const int[]){5, 7}) { return p[1]; }
int t() {
  const bool is_named = names[1][0] == 'c';
  const WithDefault local, other(1);
  CHECK(++text[1] == 'c' && text[4] == 0);
  CHECK(made->p[1] + local.p[1] + other.p[1] == 18 && argument() == 7);
  return changing.p[2] + constant.p[1] * 10 + nested[1].p[1] * 100 + is_named * 1000 + once * 10000;
}
} // namespace literals

namespace inline_namespaces {
constexpr int value = 0;
inline namespace v1 {
constexpr int value = 1;
struct S;
template <class T> struct V {
  int get();
};
int f();
} // namespace v1
} // namespace inline_namespaces
struct inline_namespaces::S {
  int i = value;
};
template <class T> int inline_namespaces::V<T>::get() { return value; }
int inline_namespaces::f() { return S().i + V<int>().get() * 10 + value * 100; }

// [temp.deduct.call]: a constructor that cannot take nullptr does not look at the result of the deleter.
namespace plain_parameters {
template <class D, class P> concept Calls = requires(D d, P p) { d(p); };
template <class T, bool> struct If {};
template <class T> struct If<T, true> { typedef T type; };
struct Shared {
  int which;
  template <class D> Shared(decltype(nullptr), D, typename If<int, Calls<D, decltype(nullptr)>>::type = 0) : which(1) {}
  template <class T, class D> Shared(T *, D) : which(2) {}
};
union Incomplete;
struct S {};
int t() {
  int i;
  auto deleter = [](auto p) { return *p; };
  return __builtin_is_virtual_base_of(S, Incomplete) * 100 + 10 + Shared(&i, deleter).which;
}
} // namespace plain_parameters

// The value of a member can need the type of a later one, which needs that value.
namespace members_first {
template <int I> struct Id {
  static constexpr int value = I;
};
template <class T> struct Sum {
  static constexpr int one = T::value;
  typedef Id<one> A;
  typedef Id<A::value + one> B;
  static_assert(B::value == 6);
};
typedef Sum<Id<3>>::B B;
template <class T> struct Digits {
  static constexpr int width(int n) { return n > 1 ? 1 + width(n / 10) : 0; }
  static constexpr int digits = width(sizeof(T));
  typedef Id<digits> type;
  type f();
};
template <class T> struct Sized {
  static char s[];
  int i;
};
template <class T> char Sized<T>::s[sizeof(Sized<T>)];
Sized<int> sized;
int t() { return B::value * 10 + Digits<char[100]>::type::value + sizeof(Sized<int>::s) * 100; }
} // namespace members_first

namespace value_arguments {
struct Abi {
  template <class T> static constexpr int size = sizeof(T);
};
template <class A> struct Size : members_first::Id<A::template size<int>> {};
static_assert(Size<Abi>::value == 4);
} // namespace value_arguments

namespace better_templates {
template <class T> struct Box {};
template <class F, class T> int apply(F &&, T &&) { return 1; }
template <class F, class T, class... R> int apply(F &&, Box<T> &, Box<R> &...) { return 2; }
template <class T> int first(T) { return 1; }
template <class T, class... R> int first(T, R...) { return 2; }
template <class T> int reference(T &&) { return 1; }
template <class T, class... R> int reference(T &, R...) { return 2; }
struct S {
  int f() noexcept { return 0; }
  int g() { return 0; }
};
int method(int (S::*)()) { return 1; }
int method(int (S::*)() noexcept) { return 2; }
int t() {
  Box<int> box;
  int i = 0;
  return apply(0, box) + first(0) * 10 + reference(i) * 100 + method(&S::f) * 1000 + method(&S::g) * 10000;
}
} // namespace better_templates

// In an explicit specialization nothing is dependent: its names are in the bases, too.
namespace specialized_members {
int e = 100;
struct Base {
  typedef int Int;
  enum { e = 5 };
  static int f(int i) { return i; }
  int m = 7;
};
template <class T> struct Middle : Base {};
template <class T> struct A : Middle<T> {
  int g();
  int outer() { return e; }
  template <class U> int h(U);
  struct Inner {
    int i();
  };
  static int s;
};
template <> int A<int>::g() {
  Int i = m;
  return e + f(i) * 10;
}
template <> template <class U> int A<int>::h(U u) { return e + u; }
template <> int A<char>::Inner::i() { return e; }
template <> int A<char>::s = e;
int t() {
  return A<int>().g() + A<int>().outer() + A<int>().h(1) * 1000 + A<char>::Inner().i() * 10000 + A<char>::s * 100000;
}
} // namespace specialized_members

// The arguments in parentheses are for the elements themselves; an element without one is initialized from {}.
namespace aggregates {
struct Pair {
  int a, b;
};
struct Derived : Pair {};
struct Array {
  int a[2];
  int b;
};
struct Explicit {
  explicit Explicit() {}
  int i = 3;
};
struct Holder {
  int i;
  Explicit e;
};
template <class T, class... A> constexpr bool parens = requires(A... a) { T(a...); };
template <class T, class... A> constexpr bool braces = requires(A... a) { T{a...}; };
static_assert(!parens<Derived, int> && parens<Derived, Pair> && braces<Derived, int, int>);
static_assert(!parens<Array, int, int> && braces<Array, int, int, int>);
int second(Array a) { return a.a[1]; }
static_assert(parens<Holder, int> && !braces<Holder, int> && !braces<Holder>);
int t() {
  Array a({1, 2}, 3);
  return a.a[1] + a.b * 10 + Holder(1).e.i * 100 + second({1, 4}) * 1000;
}
} // namespace aggregates

namespace const_rvalues {
struct Proxy {
  Proxy &operator=(int);
};
template <class T> constexpr bool assignable = requires(T (*f)()) { const_cast<const T &&>(f()) = 1; };
static_assert(!assignable<Proxy>);
} // namespace const_rvalues

struct DeletedVolatile {
  DeletedVolatile(const volatile DeletedVolatile &) = delete;
};
static_assert(__is_trivially_copyable(DeletedVolatile));

// A parameter with the name of a class template takes each class of it.
namespace deduced_values {
template <class T, int N> struct Array {
  T v[N];
};
template <class T, class... U> Array(T, U...) -> Array<T, 1 + sizeof...(U)>;
template <Array A> struct Store {
  Store() = default;
  template <Array B> Store(const Store<B> &) : n(B.v[0]) {}
  int n = 0;
};
template <Array A> int size(Store<A>) { return sizeof(A); }
int t() {
  Store<Array{1, 2}> a;
  Store<Array{3}> b(a);
  return b.n + size(a) * 10;
}
} // namespace deduced_values

// The default argument fails before the parameters name a member of Traits<int>.
namespace guides {
template <class A, class = typename A::Value> struct Traits {
  typedef unsigned Size;
};
template <class T> struct Allocator {
  typedef T Value;
};
template <class A, class = typename A::Value> using Require = A;
template <class C, class A = Allocator<C>> struct String {
  typedef Traits<A> Inner;
  typedef typename Inner::Size Size;
  String() {}
  String(const String &, Size, Size) : n(1) {}
  template <class = Require<A>> String(Size, C, const A & = A()) : n(2) {}
  int n = 0;
};
int t() {
  String<char> s;
  String a(s, 0, 0);
  String b(3, 'a');
  return a.n + b.n * 10;
}
} // namespace guides

// Constants need the body of a lambda that was emitted for a call at run time; its operator is constexpr or consteval.
namespace generic_lambdas {
consteval int twice(int i) { return i * 2; }
auto add = [](auto i) { return i + 1; };
auto immediate = [](auto i) { return twice(i); };
template <int N> int value() { return N; }
template <class T> int first() { return value<add(T(2))>() + immediate(T(3)) * 10; }
template <class T> int last() { return add(T(4)); }
int t() { return first<int>() + last<int>() * 100; }
} // namespace generic_lambdas

int main() {
  CHECK(partial_specializations::t() == 222);
  CHECK(unused_bodies::t() == 1231);
  CHECK(inline_first::t() == 4);
  CHECK(later_llvm::t() == 4171312);
  CHECK(imported_templates::t() == 21);
  CHECK(values_and_members::t() == 1034232);
  CHECK(frames::t() == 5);
  CHECK(friends::t() == 18);
  CHECK(function_types::t() == 543216);
  CHECK(special_members::t() == 1153);
  CHECK(templates::t() == 92136);
  CHECK(syntax::t() == 12);
  CHECK(library::t() == 131);
  CHECK(libcxx::t() == 5242);
  CHECK(arguments::t() == 1311);
  CHECK(constraints::t() == 396);
  CHECK(typedef_attributes::t() == 1616);
  CHECK(literals::t() == 11853);
  CHECK(inline_namespaces::f() == 111);
  CHECK(plain_parameters::t() == 12);
  CHECK(members_first::t() == 462);
  CHECK(better_templates::t() == 12212);
  CHECK(specialized_members::t() == 556175);
  CHECK(aggregates::t() == 4332);
  CHECK(deduced_values::t() == 81);
  CHECK(guides::t() == 21);
  CHECK(generic_lambdas::t() == 563);
  return fails;
}
