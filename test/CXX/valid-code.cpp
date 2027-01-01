// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t output
// Valid code of GCC's tests and of libraries.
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

// The definition spells the dependent expression with a leading "::". That finds another namespace for "twin", so there
// are two templates.
namespace twin {
template <class T> struct Wide {
  static const bool value = sizeof(T) > 100;
};
} // namespace twin
namespace global_scope_in_signatures {
namespace twin {
template <class T> struct Wide {
  static const bool value = true;
};
} // namespace twin
namespace d {
template <class T> struct Wide {
  static const bool value = sizeof(T) > 1;
};
} // namespace d
template <bool> struct When {
  typedef int type;
};
template <class T> typename When<d::Wide<T>::value>::type size(T);
template <bool> struct Flag {};
template <class T> int pick(Flag<twin::Wide<T>::value> *) { return 1; }
template <class T> int pick(Flag< ::twin::Wide<T>::value> *) { return 2; }
int t() { return size(2) + 10 * pick<int>((Flag<true> *)0) + 100 * pick<int>((Flag<false> *)0); }
template <class T> typename When< ::global_scope_in_signatures::d::Wide<T>::value>::type size(T) { return sizeof(T); }
} // namespace global_scope_in_signatures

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

// A::operator= and A::operator== are the implicit ones of A, not those of its base or its template.
namespace implicit_operators {
struct B {
  int b = 1;
  B &operator=(const B &o) { return b = o.b, *this; }
  bool operator==(const B &) const { return true; }
};
struct A : B { int x = 1; };
struct Any : B {
  int x = 1;
  template <class T> Any &operator=(const T &) { return x = -1, *this; }
};
struct Ordered : B {
  int x = 1;
  auto operator<=>(const Ordered &) const = default;
};
struct G : Ordered {
  bool isEqual(const G &o) const { return Ordered::operator==(o); }
};
template <class T> struct D : T {
  D &operator=(const D &o) { return T::operator=(o), *this; }
};
struct E : A {
  E &operator=(const E &o) { return A::operator=(o), *this; }
};
struct F : Any {
  F &operator=(const F &o) { return Any::operator=(static_cast<const Any &>(o)), *this; }
  void set() { Any::operator=<int>(3); }
};
struct Friend { friend A &A::operator=(const A &); };
template <class T> int copied() {
  T a, b;
  b.x = 5;
  a = b;
  return a.x;
}
int t() {
  F f;
  f.set();
  A &(A::*assign)(const A &) = &A::operator=;
  A a, b;
  b.x = 7;
  (a.*assign)(b);
  G g, h;
  h.x = 2;
  return copied<E>() * 10000 + copied<D<A>>() * 1000 + copied<F>() * 100 + a.x * 10 + (f.x == -1) + g.isEqual(h);
}
} // namespace implicit_operators

// For the ordering, sizeof... is known where the number of elements of its pack is, whatever they are.
namespace pack_length {
template <bool> struct Only {};
template <> struct Only<true> { using type = void; };
template <class...> struct Get {};
template <class...> struct Exclude {};
template <class, class, class = void> struct View { static const int n = 0; };
template <class... G, class... E>
struct View<Get<G...>, Exclude<E...>, typename Only<(sizeof...(G) != 0)>::type> { static const int n = 1; };
template <class G> struct View<Get<G>, Exclude<>> { static const int n = 2; };
}

// The member's copy assignment operator takes no lvalue: its template is what the class is assigned with.
namespace template_assigns_member {
struct Member {
  int n = 0;
  template <class U> Member &operator=(U &&) { n = 7; return *this; }
  Member &operator=(const Member &) && = delete;
};
struct Holder {
  Member m;
};
int t() {
  Holder a, b;
  a = static_cast<const Holder &>(b);
  return a.m.n;
}
}

// The member's template takes a const source as it is, and so beats the copy constructor that also takes volatile.
namespace template_beats_volatile_copy {
int made;
struct Member {
  Member() = default;
  Member(const volatile Member &) = delete;
  template <class U> Member(const U &) { ++made; }
};
struct Holder {
  Member m;
};
int t() {
  Holder a;
  Holder b(a);
  return made;
}
}

namespace decltype_qualified_members {
struct A {
  int m = 2;
  int f() { return 1; }
};
struct B : A {
  int m = 20;
  int f() { return 10; }
};
template <class T> int get(T x, T *p) { return x.decltype(x)::f() + p->decltype(T())::m; }
int t() {
  B b, *p = &b;
  A a;
  b.decltype(A())::m = 5;
  return b.decltype(A())::f() * 10000 + p->decltype(A())::m * 100 + get(a, &a) * 10 + b.m;
}
}

// A C-style cast initializes an array, as static_cast does.
namespace casts_to_arrays {
int t() {
  int (&&r)[1] = (int[])(42);
  int (&&s)[2] = (int[2])(7);
  return r[0] * 100 + s[0] + s[1];
}
}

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

// The constraints of a partial specialization have the access of the class, which is a friend here.
namespace private_constraints {
template <class T> struct Traits {
  static constexpr int value = 1;
};
class Iterator {
  template <class> friend struct Traits;
  typedef int Parent;
  static constexpr bool is_iterator = true;
};
template <class T>
  requires(T::is_iterator && sizeof(typename T::Parent) == 4)
struct Traits<T> {
  static constexpr int value = 2;
};
int t() { return Traits<Iterator>::value * 10 + Traits<int>::value; }
} // namespace private_constraints

// A constraint is not satisfied if the operator with its operands turned around fits one of them better.
namespace turned_operators {
struct Pair {};
bool operator==(const Pair &, Pair &) { return true; }
struct Plain {
  bool operator==(const Plain &) { return true; }
};
template <class T, class U> constexpr bool equal = requires(T &t, U &u) { t == u; };
static_assert(equal<const Pair, Pair> && equal<Pair, const Pair> && !equal<Pair, Pair>);
static_assert(!equal<Plain, Plain> && equal<Plain, const Plain>);
struct Number {};
int operator==(Plain, Number) { return 1; }
static_assert(equal<const Plain, const Number> && !equal<const Number, const Plain>);
int t() { return Plain() == Plain(); }
} // namespace turned_operators

// Functions are no objects: void * is no common type.
template <class T, class U> constexpr bool have_common = requires(bool b, T t, U u) { b ? t : u; };
static_assert(have_common<void *, int *> && !have_common<void *, void (*)()>);
static_assert(have_common<decltype(nullptr), void (*)()>);

// Initializers that are read meanwhile are no part of the operand of noexcept or a trait.
namespace operands {
constexpr int f() { return 3; }
template <class T> struct A {
  static constexpr int v = f() + sizeof(T);
  A(int = v) noexcept;
};
template <class T> constexpr bool is_quiet = noexcept(A<T>::v);
template <class T> constexpr bool is_nothrow = __is_nothrow_constructible(A<T>);
static_assert(is_quiet<char> && is_nothrow<short>);
struct Member {
  int i;
  bool b = noexcept(A<long>::v + this->i);
} member{1};
int t() { return member.b; }
} // namespace operands

// The constraints of a conversion function whose type does not fit do not count, and begin() has no type yet.
namespace early_constraints {
template <class T> concept has_begin = requires(T &t) { t.begin(); };
template <class T> struct Base {
  explicit operator bool() requires has_begin<T> { return true; }
};
template <class T> struct View : Base<View<T>> {
  struct Iterator {
    T i;
    explicit Iterator(View &) : i(3) {}
  };
  auto begin() { return Iterator(*this); }
};
View<int> view;
using Iterator = decltype(view.begin());
static_assert(has_begin<View<int>>);
int t() { return view.begin().i + bool(view); }
} // namespace early_constraints

// One trivial constructor and a trivial destructor suffice, and a deleted destructor is not provided by the user.
namespace implicit_lifetime {
struct Moves {
  Moves();
  Moves(const Moves &);
  Moves(Moves &&) = default;
};
struct Assigns {
  Assigns();
  Assigns &operator=(const Assigns &);
};
struct Copies {
  Copies();
  Copies(const Copies &);
};
struct Fixed {
  Fixed();
  Fixed(const Fixed &) = delete;
};
struct Undestroyed {
  ~Undestroyed() = delete;
};
#define YES(T) static_assert(__builtin_is_implicit_lifetime(T));
#define NO(T) static_assert(!__builtin_is_implicit_lifetime(T));
YES(Moves) YES(Assigns) YES(Undestroyed) NO(Copies) NO(Fixed)
typedef int Vector __attribute__((vector_size(16)));
YES(Vector) YES(_Complex float) YES(int Fixed::*) YES(Fixed[2]) NO(int &) NO(void()) NO(const void)
} // namespace implicit_lifetime

// Moves of parts that have a copy but no move.
namespace parts_without_moves {
struct Trivial {
  ~Trivial() = default;
  int i;
};
struct Destroyed {
  ~Destroyed() {}
  int i;
};
template <class T> struct Both : T {
  T part;
};
template <class T> union Either {
  T part;
};
static_assert(__is_trivially_constructible(Both<Trivial>, Both<Trivial>) &&
              __is_trivially_assignable(Both<Trivial> &, Both<Trivial>) &&
              __is_trivially_constructible(Either<Trivial>, Either<Trivial>));
static_assert(__is_nothrow_constructible(Both<Destroyed>, Both<Destroyed>) &&
              !__is_trivially_constructible(Both<Destroyed>, Both<Destroyed>));
int t() {
  Both<Destroyed> a{{1}, {2}}, b = static_cast<Both<Destroyed> &&>(a), c{};
  c = static_cast<Both<Destroyed> &&>(b);
  return c.i * 10 + c.part.i;
}
} // namespace parts_without_moves
// A constant part is moved as a constant object is.
namespace constant_parts {
struct Mutable {
  Mutable();
  Mutable(Mutable &&);
};
struct Constant {
  Constant();
  Constant(const Constant &&);
};
struct Copied {
  Copied(const Copied &);
  Copied(Copied &&) noexcept;
};
template <class T> struct Of {
  const T part;
};
static_assert(!__is_constructible(Of<Mutable>, Of<Mutable>) && __is_constructible(Of<Constant>, Of<Constant>) &&
              !__is_constructible(Of<Mutable[2]>, Of<Mutable[2]>) && __is_constructible(Of<Copied>, Of<Copied>) &&
              !__is_nothrow_constructible(Of<Copied>, Of<Copied>));
} // namespace constant_parts

// An object that converts to several pointers to functions
namespace surrogates {
template <int I> struct Index {
  static constexpr int value = I;
};
template <class... T> struct All {};
template <class T, class... U> struct All<T, U...> : All<U...> {
  using Pointer = Index<sizeof...(U)> (*)(T);
  operator Pointer();
};
struct A {};
struct B {};
template <class T> constexpr int found = decltype(All<A, B, long>()(T()))::value;
static_assert(found<A> == 2 && found<B> == 1 && found<long> == 0);
int twice(int x) { return 2 * x; }
int sum(int x, int y) { return x + y; }
struct Both {
  using One = int (*)(int);
  using Two = int (*)(int, int);
  operator One() const { return twice; }
  operator Two() const { return sum; }
  int operator()(const char *) const { return 7; }
};
template <class F, class... T> concept Callable = requires(F f, T... x) { f(x...); };
static_assert(Callable<Both, int> && Callable<Both, int, int> && !Callable<Both> && !Callable<Both, int *>);
// Its operator() is not const, but its conversion is
const auto closure = [](int x) mutable { return x; };
int t() { return Both()(3) * 100 + Both()(3, 1) * 10 + Both()("x") + closure(0); }
} // namespace surrogates

// The associated namespaces of a set of overloads include those of the parameters of its templates
namespace associated {
namespace inner {
struct A {};
void f(float) {}
int g(void (*)(float)) { return 1; }
} // namespace inner
using inner::f;
template <class T> void f(inner::A, T) {}
int g(void (*)(int)) { return 2; }
int t() { return g(f); }
// That of a closure is the one that it is written in
constexpr char h(...) = delete;
constexpr char call_h(auto x) { return h(x); }
namespace closures {
constexpr char h(auto) { return 'A'; }
template <char> struct X {};
X<call_h([] {})> x;
template <char P = call_h([] {})> struct S {
  static constexpr char value = P;
};
} // namespace closures
static_assert(closures::S<>::value == 'A');
} // namespace associated

// CWG2369: constraints come before conversions that need an instantiation
namespace constraints_first {
template <class T> struct Hard {
  using X = typename T::x;
};
template <class T> concept HasA = requires { typename T::A; };
template <HasA T> typename Hard<T>::X f(void *, T);
template <class T> int f(int, T) { return 1; }
struct Converts {
  template <class T, class = typename Hard<T>::X> operator T *();
  operator int() { return 1; }
};
// But those that no constructor or conversion function can do come first
struct Incomplete;
template <class T> struct Holds {
  T t;
};
template <class T> concept Complete = sizeof(Holds<T>) > 0;
struct Tag {
  explicit Tag() = default;
};
template <Complete T> void g(Tag, T *);
int g(int, void *) { return 2; }
int t() { return f(Converts(), 42) + g(0, static_cast<Incomplete *>(nullptr)); }
} // namespace constraints_first

// Structured bindings of vectors and complex numbers
namespace bound_parts {
typedef int Vector __attribute__((vector_size(8)));
template <class T> int first(T t) {
  auto &[a, b] = t;
  a = 4;
  return t[0] * 10 + b;
}
int t() {
  _Complex double z = 3.0 + 5.0i;
  auto &[re, im] = z;
  im = 6;
  const auto [x, y] = z;
  static_assert(__is_same(decltype(x), const double));
  return first(Vector{1, 2}) * 100 + x * 10 + y;
}
} // namespace bound_parts

// A static variable has the length that its list gives to a flexible array
namespace flexible_arrays {
struct S {
  char n;
  short a[];
};
struct Rows {
  char n;
  char a[][4];
};
S elided = {3, 1, 2, 3}, braced{2, {4, 5}}, designated = {.a = {[2] = 6}}, none = {1, {}};
Rows rows = {2, {"abc", "de"}}, more = {2, "fgh", "ij"};
template <class T> S of = {1, {2, T(7)}};
static_assert(sizeof(elided) == 2 && __builtin_object_size(&elided, 0) == 8 &&
              __builtin_object_size(&rows, 0) == 9);
int t() {
  static S local = {1, {2, 8}};
  return elided.a[2] + braced.a[1] + designated.a[2] + of<int>.a[1] + local.a[1] + (rows.a[1][1] - 'a') +
         (more.a[1][1] - 'a');
}
} // namespace flexible_arrays

namespace brace_elision_of_vectors {
typedef int V __attribute__((vector_size(16)));
V one = {9, 9};
V a[] = {1, 2, 3, 4, one, 5};
struct S { V v; int after; } s = {1, 2, 3, 4, 5};
int t() { return sizeof a / sizeof *a * 100 + a[0][3] * 10 + a[1][1] + a[2][0] + a[2][1] + s.after; }
}
namespace conditions_as_results {
int count = 0, zero = 0, two = 2;
struct X { X() { ++count; } operator int() { return 7; } };
int from_class = X() ?: 1;
int &reference = zero ?: two;
int t() { return from_class * 100 + (&reference == &two) * 10 + count; }
}
namespace words_before_template {
static template <class T> T f(T x) { return x; }
inline template <class T> struct A { T v; };
static template struct A<int>;
template __attribute__((packed)) struct A<long>;
inline template int f(int);
int t() { return f(1) + A<int>{2}.v; }
}
namespace attributes_of_using { int x = 1, y = 2; }
using attributes_of_using::x [[deprecated]], attributes_of_using::y __attribute__((unused));
[[__clang__::__noinline__]] inline int scope_of_clang() { return 3; }
namespace parts_of_constants {
constexpr _Complex double c = 1.0;
constexpr double *r = &__real__ c;
int t() { return *r + x + y + scope_of_clang(); }
}
// The parser asks for the type of P before it knows whose function it is in.
namespace local_alias_of_private_type {
template <class T> struct Info { static int size() { return sizeof(T); } };
class A {
  using Private = short;
  struct Inner { char c[3]; };
public:
  static int t() { using P = Private; typedef Inner Q; return Info<P>::size() * 10 + Info<Q>::size(); }
};
}
// In the body of a function the classes around it are complete.
namespace local_class_from_class_around {
struct Base {
  virtual int f(int) = 0;
  template <class C> static Base *from(C c) {
    struct Local : Base { C c; Local(C c) : c(c) {} int f(int i) override { return c(i); } };
    return new Local(c);
  }
};
template <class T> struct A {
  T v = 4;
  int f() { struct B : A { T w = 3; }; struct C : A<T> {}; return B().w * 10 + C().v; }
};
int t() { return Base::from([](int i) { return i * 2; })->f(3) * 100 + A<int>().f(); }
}
// Arguments in constants end with the call; an inherited constructor and the function of a lambda only pass them on.
namespace arguments_in_constants {
struct A {
  int *p;
  A *self = this;
  constexpr A(int *p) : p(p) {}
  constexpr A(const A &o) : p(o.p) { ++*p; }
  constexpr ~A() { *p += self == this ? 10 : 1000; }
};
struct B {
  int v;
  constexpr B(A a, int) : v(*a.p) {}
};
struct C : B {
  using B::B;
};
constexpr int one(A a) { return *a.p; }
constexpr int ignore(int i, ...) { return i; }
constexpr int t() {
  int n = 0;
  C c{A(&n), 1};
  int (*f)(A) = [](A a) { return *a.p; };
  const int r = c.v + f(&n) * 2 + one(&n) * 3 + one(&n) * 4;
  return r + n * 1000 + ignore(5, 2.0, &n);
}
static_assert(t() == 40205);
} // namespace arguments_in_constants

// A class with a conversion to an integer has no built-in subscript for another integer.
namespace subscripts_by_conversion {
struct Bits {
  unsigned long bits;
  operator unsigned long() const { return bits; }
  bool operator[](unsigned i) const { return bits >> i & 1; }
};
int t() {
  const Bits b{4};
  unsigned long at = 2;
  int numbers[] = {0, 0, 0, 0, 7};
  return b[at] && !b[1l] && numbers[b] == 7 && b[numbers] == 7;
}
} // namespace subscripts_by_conversion

// The address of what a lambda captures by reference is known, also where the closure is not.
namespace captured_references {
constexpr int size(const int (&)[10]) { return 10; }
template <class T> int run() {
  int numbers[10] = {};
  auto f = [&](auto n) {
    static_assert(size(numbers) == 10);
    constexpr int count = size(numbers) + 1;
    int own[size(numbers) * 2];
    static_assert(sizeof(own) == 20 * sizeof(int) && count == 11);
    return int(sizeof(own) / sizeof(int)) + n;
  };
  return f(10);
}
int t() {
  int numbers[10] = {};
  return run<int>() + [&numbers] { return sizeof(char[size(numbers) * 100]); }();
}
} // namespace captured_references

// The using-directives of unnamed and inline namespaces count around them.
namespace directives_of_inner_namespaces {
namespace a {
struct A {
  int i = 1;
};
} // namespace a
namespace b {
struct B {
  int i = 2;
};
} // namespace b
namespace c {
namespace {
using namespace a;
inline namespace d {
using namespace b;
}
} // namespace
} // namespace c
namespace {
using namespace a;
}
A x;
using namespace c;
B y;
int t() { return x.i + y.i + c::A().i + c::B().i; }
} // namespace directives_of_inner_namespaces

// Without "typename" bool(T::value) is a cast in a template argument, also in a class.
namespace casts_as_template_arguments {
template <int i> struct Int {
  static const int value = i;
};
template <class F> struct Is {
  static const int value = 20;
};
template <class T> struct S : Int<bool(T::value)> {
  Int<bool(T::value)> a;
  Int<int(T::value) * 2> b;
  Is<bool(typename T::type)> c;
  int sum() { return a.value + b.value + c.value + S::Int::value - 1; }
};
struct Five {
  static const int value = 5;
  using type = int;
};
int t() { return S<Five>().sum(); }
} // namespace casts_as_template_arguments

namespace empty_outer_packs {
template <class, class> struct Both {};
template <class... T> struct Outer {
  template <class> struct Inner {
    static const int value = 1;
  };
  template <class R, class... S> struct Inner<R(Both<T, S>...)> {
    static const int value = 2 + sizeof...(S);
  };
};
int t() { return Outer<>::Inner<int()>::value * 10 + Outer<>::Inner<int(int)>::value; }
}
namespace wide_bit_fields {
struct S {
  char c : 70000;
  int i;
};
int t() { return sizeof(S); }
}
namespace arrays_without_elements {
class Part {
  ~Part();

public:
  Part(int);
};
struct S {
  int n;
  Part parts[0];
  S() : n(3) {}
  ~S() {}
};
struct Incomplete;
void clear(Incomplete (*all)[2], int size) { __builtin_memset(*all, 0, size); }
int t() {
  S s;
  clear(reinterpret_cast<Incomplete(*)[2]>(&s), 0);
  return s.n;
}
}
namespace storage_in_front_of_types {
int t() {
  auto int i = 2;
  auto unsigned char c = 258;
  return i + c;
}
}
namespace inherited_variadic {
// A call of the inherited constructor gets the arguments of its "..." through all the classes.
int digits(int n, __builtin_va_list l) {
  int r = 0;
  for (int i = 0; i != n; ++i)
    r = r * 10 + __builtin_va_arg(l, int);
  return r;
}
struct A {
  int sum;
  A(int n, ...) {
    __builtin_va_list l;
    __builtin_va_start(l, n);
    sum = digits(n, l);
    __builtin_va_end(l);
  }
};
struct B : A {
  using A::A;
  int i = 7;
};
struct C : B {
  using B::B;
};
struct V : virtual A {
  using A::A;
};
template <class T> struct W : T {
  using T::T;
};
struct X {
  int x;
  constexpr X(int a, ...) : x(a) {}
};
struct Y : X {
  using X::X;
};
static_assert(Y(3, 4, 5.5).x == 3);
int t() {
  B b(7, 0, 0, 0, 0, 0, 3, 4);
  C c(3, 1, 2, 3), *p = new C(1, 5);
  V v(7, 0, 0, 0, 0, 0, 5, 6);
  W<A> w(1, 8);
  const int r = b.sum * 1000000 + c.sum * 1000 + p->sum * 100 + v.sum + w.sum + b.i + c.i;
  delete p;
  return r;
}
} // namespace inherited_variadic
// Whether a header declares the function or not.
static_assert(noexcept(__builtin_strcmp("", "")) && noexcept(__builtin_printf("")) && noexcept(__builtin_sin(1)));
namespace addresses_in_names {
// Addresses as template arguments, also of parts of a variable.
int ga[8], gm[3][4];
struct Base { int q; };
struct Derived : Base {
  int b, arr[3];
  union { float f; int u; };
} d;
template <const int *p> void address() { printf("%s\n", __PRETTY_FUNCTION__); }
template <const int (&r)> void reference() { printf("%s\n", __PRETTY_FUNCTION__); }
template <const int (*p)[4]> void rows() { printf("%s\n", __PRETTY_FUNCTION__); }
struct BitFields { int : 8; char c; } bits;
struct Grandchild : Derived {} grandchild;
struct Rows { Base rows[3]; } table;
struct Pair { Base a, b; } pairs[2][2];
template <const Base &r> void base_of() { printf("%s\n", __PRETTY_FUNCTION__); }
template <const void *p> void start() { printf("%s\n", __PRETTY_FUNCTION__); }
constexpr const Base *converted = &grandchild;
constexpr const void *untyped = &d;
template <const char *p> void byte() { printf("%s\n", __PRETTY_FUNCTION__); }
template <const Base *p> void base() { printf("%s\n", __PRETTY_FUNCTION__); }
void addresses() {
  byte<&bits.c>(), address<&grandchild.q>(), base<table.rows + 3>();
  base_of<pairs[1][0].b>(), base<converted>(), start<untyped>();
  address<ga>(), address<&ga[0]>(), address<ga + 4>(), address<ga + 8>(), address<d.arr>();
  address<&d.q>(), address<&gm[1][2]>(), address<gm[0]>(), reference<ga[2]>(), rows<gm>(), rows<gm + 1>();
}
} // namespace addresses_in_names
// The operands of a hint are constants, not only literals.
namespace prefetch_operands {
struct Opts {
  int write, locality;
};
constexpr Opts near{0, 3};
constexpr int level() { return 2; }
template <const Opts &K> void line(const void *p) { __builtin_prefetch(p, K.write, K.locality); }
int t() {
  int x = 5;
  line<near>(&x);
  __builtin_prefetch(&x, near.write, level());
  __builtin_prefetch(&x, 1.0, 2.9f); // Converted to int, then in range.
  return x;
}
} // namespace prefetch_operands
// The constraint is only written in the name of the lambda: the value has an error.
namespace unused_constraint {
template <class T> struct Value {
  friend int find(Value) { return 0; }
  static const bool value = T::value;
};
template <class T> int f() {
  return []() requires(T::value && Value<T>::value) || true { return 10; }();
}
} // namespace unused_constraint
// A constructor is declared through a typedef of its class, as CGAL does.
namespace constructors_through_typedefs {
namespace n {
struct S {
  int v;
  S(int);
};
using Alias = S;
} // namespace n
n::Alias::S(int x) : v(x) {}
template <class T> struct R {
  T v;
  R(const T &);
};
typedef R<long> RealLong;
template <> inline RealLong::R(const long &x) : v(x + 1) {}
int t() { return n::S(3).v * 100 + int(RealLong(4L).v); }
} // namespace constructors_through_typedefs
// A call operator hides the one with the same parameters that a using-declaration names, as in CGAL's criteria.
namespace hidden_call_operators {
struct B {
  int operator()(int) const { return 1; }
  int operator()(int, int) const { return 2; }
};
struct D : B {
  using B::operator();
  int operator()(int) const { return 3; }
};
int t() { return D()(0) * 10 + D()(0, 0); }
} // namespace hidden_call_operators

// An anonymous union with a member that has a destructor does not delete the constructors of its class, although its
// own destructor, which nothing calls, is deleted.
namespace anonymous_unions_with_destructors {
struct M {
  int v;
  ~M() {}
};
struct Made {
  M m;
};
struct Plain {
  union { M m; int i; };
  int k = 1;
  ~Plain() {}
};
struct Initialized {
  union { M m{7}; int i; };
  ~Initialized() {}
};
struct Nested {
  union { Made s; int i = 2; };
  ~Nested() {}
};
union InUnion {
  union { M m{7}; int i; };
  ~InUnion() {}
};
int t() {
  Plain a;
  a.i = 30;
  Plain b = a, c = static_cast<Plain &&>(a);
  Initialized d, e = d;
  Nested n;
  InUnion u;
  return b.i + c.i + b.k + e.m.v + n.i + u.m.v;
}
}

// In a member initializer or default argument, which is read at the end of the class, the template arguments of a
// qualified name have commas that end nothing, although the last name is also that of a member that is no template.
namespace late_qualified_names {
namespace d {
template <class T, int B> const int empty = B;
template <int A, int B> int sum() { return A + B; }
} // namespace d
template <class T> struct S {
  template <int A, int B> static int two() { return A * B; }
  static const int value = 1;
};
struct V {
  bool empty() const;
  int sum, two;
  int x = d::empty<int, 1>, y = ::late_qualified_names::d::empty<int, 2>;
  int z = d::sum<1, 2>() + S<int>::two<3, 4>(), less = S<int>::value < 3, more = S<int>::value > 2;
  int add(int a = d::empty<int, 5>, int b = 6) { return a + b; }
};
int t() {
  V v{};
  return v.x * 100000 + v.y * 10000 + v.z * 100 + v.less * 20 + v.more + v.add();
}
}

// A statement that may be a declaration needs the size of a member whose class is not complete until then, and has an
// array bound that is a static member of the class around.
namespace bound_of_outer_member {
template <int N> struct Take { static int value() { return N; } };
class C {
  static const int K = 8, L = 5;
  struct State { int h[K]; };
  State s;
  struct Outer {
    struct Inner { char c[L]; };
    Inner i;
  };
  Outer o;

public:
  int f() { return Take<(sizeof(s) / sizeof(int))>::value(); }
  int g() { return Take<(sizeof(Outer::Inner))>::value(); }
};
}

// Whether Seed converts to Engine depends on the constructors, which depend on that. While Converts<Seed, Engine> is
// being completed, neither template is a candidate, but after it the second one is.
namespace constructors_that_ask_for_conversions {
template <bool B> struct Constant { static const bool value = B; };
template <class From, class To> struct Converts : Constant<__is_convertible(From, To)> {};
template <bool B, class T> struct If {};
template <class T> struct If<true, T> { typedef T type; };
struct Seed {};
template <bool B> struct Engine {
  int which;
  Engine(long) : which(0) {}
  template <class S> Engine(S &&, typename If<!B && !Converts<S, Engine>::value, int>::type = 0) : which(1) {}
  template <class S> Engine(S &&, typename If<B && !Converts<S, Engine>::value, int>::type = 0) : which(2) {}
};
int t() { return Engine<false>(Seed()).which * 10 + Engine<true>(Seed()).which; }
}

// Parentheses around an abstract declarator, which can begin with an attribute, parentheses or a bracket.
namespace abstract_declarators {
typedef int T;
template <class A, class B> struct same { static const bool value = false; };
template <class A> struct same<A, A> { static const bool value = true; };
int with_attribute(int(__attribute__((unused))(int)));
int type_with_attribute(int(__attribute__((unused))(T)));
int nested(int((int))), nested_empty(int(())), nested_type(int((T)));
int array(int([3])), nested_array(int(([3])));
static_assert(same<decltype(with_attribute), int(int (*)(int))>::value, "");
static_assert(same<decltype(type_with_attribute), decltype(with_attribute)>::value, "");
static_assert(same<decltype(nested), decltype(with_attribute)>::value, "");
static_assert(same<decltype(nested_type), decltype(with_attribute)>::value, "");
static_assert(same<decltype(nested_empty), int(int (*)())>::value, "");
static_assert(same<decltype(array), int(int *)>::value && same<decltype(nested_array), decltype(array)>::value, "");
static_assert(sizeof(int([3])) == 3 * sizeof(int), "");
int value = 3, from_cast((value)), cast = int((value));
}

namespace compound_literals {
template <class T, class U> constexpr bool same = false;
template <class T> constexpr bool same<T, T> = true;
struct P { int a; };
static_assert(same<decltype((P){1}), P> && same<decltype(((int){1})), int>);
int t() { return (P){3}.a + (int){4}; }
}

namespace lambdas_without_this {
struct S {
  static void f(auto) requires(false) {}
  int f(int) { return 1; }
  static constexpr bool in_static = [](auto v) { return requires { f(v); }; }(0);
  int in_member = [this](auto v) { return requires { f(v); } + f(v); }(0);
};
static_assert(!S::in_static);
}

namespace defaults_of_member_templates {
template <class T> struct S {
  template <class U> S(U, int = sizeof(T));
  template <class U> static int f(U, int = sizeof(T), int = sizeof(U));
  int v;
};
template <> template <class U> S<int>::S(U, int a) : v(a) {}
template <> template <class U> int S<int>::f(U, int a, int b) { return a * 10 + b; }
int t() { return S<int>('a').v * 1000 + S<int>::f('a') * 10 + S<int>::f('a', 0); }
}

namespace packs_from_earlier_arguments {
template <class... T> struct Tag {};
template <class... T> int f(Tag<T...>, T... a, int b, T...) { return b + (0 + ... + a); }
template <class... T> int g(Tag<T...>, T..., T...) { return sizeof...(T); }
int t() { return f(Tag<int, int>(), 1, 2, 30, 4, 5) + f(Tag<>(), 100) + g(Tag<int, int>(), 1, 2, 3, 4) * 1000; }
}

namespace increments_in_parentheses {
struct X {
  int v = 0;
  X &operator++() { v += 1; return *this; }
  X operator++(int) { v += 10; return *this; }
};
int t() { return ((X())++ ++).v; }
}

namespace templates_found_by_arguments {
namespace N {
struct Q {};
template <class T> int f(Q) { return sizeof(T); }
}
N::Q q;
int i(f<int>(q));
}

namespace conditions_of_noexcept_functions {
int f() { return 1; }
int g() noexcept { return 2; }
int t(bool b) {
  int (&r)() = b ? f : g, (&s)() = b ? g : f;
  return r() * 10 + s();
}
}

namespace constructors_inherited_twice {
struct A {
  int v;
  A(int, int = 0) : v(1) {}
  template <class T> A(T *, int = 0) : v(2) {}
};
struct B : A {
  using A::A;
  B(int, long = 0) : A(0) { v = 3; }
  template <class T> B(T *) : A(0) { v = 4; }
};
struct C : B { using B::B; };
int t() { return C(0).v * 10 + C("").v; }
}

// What moves a part whose own move operations are deleted, missing or hidden.
namespace moved_by_templates {
struct Reference { int &r; };
int n;
struct Deleted : Reference {
  int by = 0;
  Deleted() : Reference{n} {}
  Deleted(const Deleted &) = default;
  Deleted &operator=(Deleted &&) = default;
  template <class T> Deleted &operator=(T &&) { by = 1; return *this; }
};
struct Mutable {
  int by = 0;
  Mutable() {}
  Mutable(Mutable &) {}
  template <class T> Mutable(T &&) : by(2) {}
};
struct Base {
  int by = 0;
  Base &operator=(const Base &) = delete;
  template <class T> Base &operator=(T &&) { by = 4; return *this; }
};
struct Imported : Base {
  Imported &operator=(const Imported &) = delete;
  using Base::operator=;
};
template <class T> struct Derived : T {};
template <class T> struct Member { T t; };
template <class T> int assign() {
  T a, b;
  a = static_cast<T &&>(b);
  return a.by;
}
int t() {
  Derived<Mutable> a, b = static_cast<Derived<Mutable> &&>(a);
  Member<Mutable> c, d = static_cast<Member<Mutable> &&>(c), e = c;
  return assign<Derived<Deleted>>() + assign<Derived<Imported>>() + b.by * 10 + d.t.by * 100 + e.t.by * 1000;
}
}

namespace pure_functions_with_bodies {
template <class T> struct S {
  virtual int f() = 0;
  int g() { return f(); }
};
template <class T> int S<T>::f() { return T::nothing(); }
struct D : S<int> {
  int f() override { return 2; }
};
int t() {
  D d;
  S<int> &s = d;
  return s.f() * 100 + (s.*&S<int>::f)() * 10 + s.g();
}
}

namespace declarators_in_conditions {
struct S {
  int v;
  S(int i) : v(i) {}
  operator bool() const { return v; }
};
int t() {
  if (S(s){3})
    return [&](int i) { return i; }(s.v);
  return 0;
}
}

// The arguments of constraints are the same if they are after the conversion to the type of the parameter.
namespace arguments_of_constraints {
template <class T, int N>
concept Sized = sizeof(T) == N;
template <class T> struct A {
  template <Sized<sizeof(T)> U> int f(U) { return 1; }
};
constexpr int n = 4;
template <> template <Sized<n> U> int A<int>::f(U) { return 2; }
template <Sized<n> U> int g(U);
template <Sized<4> U> int g(U) { return 3; }
template <Sized<sizeof(int)> U> struct S;
template <Sized<4> U> struct S {
  int i = 4;
};
int t() { return A<int>().f(1) * 1000 + A<long>().f(1l) * 100 + g(1) * 10 + S<int>().i; }
}

// A qualified name in parentheses is a value behind the name of a variable, also of a template.
namespace values_in_parentheses {
struct Three {
  typedef int type;
  static const int value = 3;
};
namespace inner {
template <class T> extern typename T::type v;
}
struct S {
  template <class T> static typename T::type v;
};
template <class T> typename T::type inner::v(T::value);
template <class T> typename T::type S::v(T::value);
int t() { return inner::v<Three> * 10 + S::v<Three>; }
}

// [over.match.class.deduct]: bases of a pack without a value, whose types other values have.
namespace deduced_bases {
template <class... T> struct Types {};
template <class... T> struct S : Types<T...>, T... {};
struct X { int x = 1; };
struct Y { int y = 2; };
struct Z { int z = 3; };
int t() {
  S a = {Types<X, Y, Z>{}, {}, {}}, b = {Types<X, Y, Z>{}, X{4}}, c = {Types<X, Y, Z>{}, X{5}, Y{6}};
  return a.z * 1000 + b.x * 100 + b.z * 10 + c.y;
}
}

namespace assumptions {
int n;
int next() { return ++n; }
struct Flag {
  int v;
  explicit operator bool() const { return v; }
};
// By [dcl.attr.assume]/2 the operand is potentially evaluated: it captures i.
int captured(int i) {
  auto f = [=] { [[assume(i == 0)]]; };
  return sizeof(f) / sizeof(int);
}
template <class... T> int pack(T... i) {
  auto f = [=] { [[assume((... && (i > 0))), assume(sizeof...(i) == 3)]]; };
  return sizeof(f) / sizeof(int);
}
template <class T> int converted(T x) {
  [[assume(x)]];
  [[assume(next() == 7)]];
  [[assume(x)]] asm("");
  return x.v + n;
}
int t() { return captured(0) * 100 + pack(1, 2, 3) * 10 + converted(Flag{4}); }
} // namespace assumptions
namespace deduced_surrogates {
struct S {
  operator auto() const { return +[](int i) { return i + 1; }; }
};
int t() { return S()(4); }
} // namespace deduced_surrogates
namespace names_of_later_parameters {
typedef int I;
int x = 1;
struct S {
  int f(int a = I(2), float I = 0) { return a; }
  int g(int a = x, int x = 5) { return a * 10 + x; }
  template <class T> int h(int a = x + sizeof(T), int x = 5) { return a; }
};
template <class T> struct U {
  int g(int a = x, int x = 6) { return a * 10 + x; }
};
int t() { return S().f() * 100000 + S().g() * 1000 + S().h<short>() * 100 + U<int>().g(); }
} // namespace names_of_later_parameters
namespace conversion_templates_to_derived_classes {
struct B {};
struct D : B {};
struct S {
  template <class T = void> operator D &();
  operator long() { return 3; }
};
int f(long) { return 1; }
int f(B &) { return 2; }
int t() { return f(S()); }
} // namespace conversion_templates_to_derived_classes
namespace unqualified_addresses_of_members {
template <class F> int f(F) { return 1; }
template <class F, class T> int f(F (*)(T)) { return 2; }
template <class F, class T> int f(F (T::*)()) { return 3; }
struct S {
  void m() {}
  static void m(int) {}
  int t() { return f(&m); }
};
int t() { return S().t(); }
} // namespace unqualified_addresses_of_members
namespace ambiguous_moves {
struct A {};
struct B {};
struct C : A, B {};
struct D {
  int v;
  D(A &&) : v(1) {}
  D(B &&) : v(2) {}
  D(C &) : v(3) {}
};
D f() {
  C c;
  return c;
}
int t() { return f().v; }
} // namespace ambiguous_moves
namespace offsets_of_references {
struct S {
  char c;
  int &r;
};
const int offset = __builtin_offsetof(S, r);
int t() { return __builtin_offsetof(S, r) + offset; }
} // namespace offsets_of_references
namespace unused_immediate_invocations {
consteval int f(int i) { return i / (i - 1); }
struct S {
  int a = f(1);
};
template <class T> struct U {
  T a = f(1);
};
int t() { return S{2}.a * 10 + U<int>{3}.a; }
} // namespace unused_immediate_invocations
namespace placeholders_in_anonymous_unions {
struct S {
  union {
    int _ = 2;
  };
  int _ = 1;
  struct {
    int _, x = 7;
  };
};
struct U : S {
  int _ = 3;
};
int t() { return S().x * 10 + U()._; }
} // namespace placeholders_in_anonymous_unions
namespace lists_of_new_in_parentheses {
struct S {
  int v;
  S(int v) : v(v) {}
};
int t() {
  S *const p = new S[](1, 2, {3}), *const q = new S[2](4, 5);
  const int r = p[2].v * 10 + q[1].v;
  delete[] p;
  delete[] q;
#ifdef __lamvil__
  // clang does not accept it. [expr.new]/7: no elements.
  delete[] new int[]();
#endif
  return r;
}
} // namespace lists_of_new_in_parentheses
#ifdef __lamvil__
// clang needs -std=c++23 for functions that ask for the size of what a parameter points to.
namespace object_sizes_in_constants {
struct S {
  char a;
  int b;
  char c[32];
} s[10];
constexpr long most(const void *p) { return __builtin_object_size(p, 0); }
constexpr long least(const void *p) { return __builtin_dynamic_object_size(p, 2); }
static_assert(most(&s[2].c[5]) == 307 && least(&s[2].b) == 316 && most(s + 10) == 0 && most("abc") == 4);
constexpr long allocated(int n) {
  char *p = new char[n];
  const long r = most(p + 1);
  delete[] p;
  return r;
}
static_assert(allocated(42) == 41);
extern char unknown[];
static_assert(most(unknown) == -1 && least(unknown) == 0 && most(nullptr) == -1);
constexpr char *p = &s[9].a;
static_assert(__builtin_object_size(p, 0) == 40);
} // namespace object_sizes_in_constants
#endif
// The arms behind __builtin_constant_p are folded, so that they can have a reinterpret_cast.
namespace folded_arms {
#define FOLD(x) (__builtin_constant_p(x) ? (x) : (x))
struct S { int a, b; };
constexpr S s{};
static_assert(FOLD((char *)&s.b - (char *)&s) == 4, "");
struct F { constexpr int operator()(int i) const { return i + 1; } };
constexpr int k = 0;
template <class T> constexpr const T &from() { return FOLD(reinterpret_cast<const T &>(k)); }
constexpr const F &f = from<F>();
int t() { return f(3); }
// Only the arm is: what follows it still has to be a constant expression.
template <class T, int = (FOLD((int)(long)(char *)7), (int)(long)(char *)sizeof(T))> constexpr int g(int) { return 1; }
template <class T> constexpr int g(long) { return 2; }
static_assert(g<int>(0) == 2, "");
}

// Bit-fields that share bytes with a mutable one are constants.
namespace beside_mutable_bit_fields {
struct S { int a : 3 = 2; mutable int m : 4 = 1; int b : 5 = 7; };
struct T : S {};
constexpr T t[2];
static_assert(t[1].a == 2 && t[1].b == 7, "");
}

int main() {
  CHECK(declarators_in_conditions::t() == 3);
  CHECK(pure_functions_with_bodies::t() == 222);
  CHECK(moved_by_templates::t() == 225);
  CHECK(constructors_inherited_twice::t() == 34);
  CHECK(conditions_of_noexcept_functions::t(true) == 12 && conditions_of_noexcept_functions::t(false) == 21);
  CHECK(templates_found_by_arguments::i == 4);
  CHECK(increments_in_parentheses::t() == 20);
  CHECK(packs_from_earlier_arguments::t() == 2133);
  CHECK(defaults_of_member_templates::t() == 4411);
  CHECK(lambdas_without_this::S().in_member == 2);
  CHECK(compound_literals::t() == 7);
  CHECK(abstract_declarators::from_cast == 3 && abstract_declarators::cast == 3);
  CHECK(constructors_that_ask_for_conversions::t() == 12);
  CHECK(bound_of_outer_member::C().f() == 8 && bound_of_outer_member::C().g() == 5);
  CHECK(late_qualified_names::t() == 121531);
  CHECK((pack_length::View<pack_length::Get<int>, pack_length::Exclude<>>::n == 2));
  CHECK((pack_length::View<pack_length::Get<int, int>, pack_length::Exclude<>>::n == 1));
  CHECK(implicit_operators::t() == 55571);
  CHECK(template_assigns_member::t() == 7);
  CHECK(template_beats_volatile_copy::t() == 1);
  CHECK(decltype_qualified_members::t() == 10550);
  CHECK(casts_to_arrays::t() == 4207);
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
  CHECK(private_constraints::t() == 21);
  CHECK(turned_operators::t() == 1);
  CHECK(operands::t() == 1);
  CHECK(early_constraints::t() == 4);
  CHECK(parts_without_moves::t() == 12);
  CHECK(surrogates::t() == 647);
  CHECK(associated::t() == 1);
  CHECK(constraints_first::t() == 3);
  CHECK(bound_parts::t() == 4236);
  CHECK(flexible_arrays::t() == 42);
  CHECK(brace_elision_of_vectors::t() == 359);
  CHECK(conditions_as_results::t() == 711);
  CHECK(words_before_template::t() == 3);
  CHECK(parts_of_constants::t() == 7);
  CHECK(local_alias_of_private_type::A::t() == 23);
  CHECK(local_class_from_class_around::t() == 634);
  CHECK(arguments_in_constants::t() > 0);
  CHECK(subscripts_by_conversion::t() == 1);
  CHECK(captured_references::t() == 1030);
  CHECK(directives_of_inner_namespaces::t() == 6);
  CHECK(casts_as_template_arguments::t() == 31);
  CHECK(empty_outer_packs::t() == 21);
  CHECK(wide_bit_fields::t() == 8760);
  CHECK(arrays_without_elements::t() == 3);
  CHECK(storage_in_front_of_types::t() == 4);
  CHECK(inherited_variadic::t() == 34123578);
  CHECK(prefetch_operands::t() == 5);
  addresses_in_names::addresses();
  CHECK(unused_constraint::f<int>() == 10);
  CHECK(global_scope_in_signatures::t() == 214);
  CHECK(constructors_through_typedefs::t() == 305);
  CHECK(hidden_call_operators::t() == 32);
  CHECK(anonymous_unions_with_destructors::t() == 77);
  CHECK(arguments_of_constraints::t() == 2134);
  CHECK(values_in_parentheses::t() == 33);
  CHECK(deduced_bases::t() == 3436);
  CHECK(assumptions::t() == 134);
  CHECK(deduced_surrogates::t() == 5);
  CHECK(names_of_later_parameters::t() == 215316);
  CHECK(conversion_templates_to_derived_classes::t() == 1);
  CHECK(unqualified_addresses_of_members::t() == 2);
  CHECK(ambiguous_moves::t() == 3);
  CHECK(offsets_of_references::t() == 16);
  CHECK(unused_immediate_invocations::t() == 23);
  CHECK(placeholders_in_anonymous_unions::t() == 73);
  CHECK(lists_of_new_in_parentheses::t() == 35);
  CHECK(folded_arms::t() == 4);
  return fails;
}
