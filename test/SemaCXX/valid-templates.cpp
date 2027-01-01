// RUN: %S/Inputs/verify.py %s -std=c++20
// Templates, constraints and what they are instantiated with. expected-no-diagnostics

namespace constrained_overload_set {
template <int N>
concept C0 = (N == 0);
template <int N, int M>
concept C0x = C0<N>;
template <int N, int M>
concept C00 = C0x<N, M> && C0<M>;
template <class A, class B> struct same {
  static const bool value = false;
};
template <class A> struct same<A, A> {
  static const bool value = true;
};
template <int N, int M> struct A {
  static short g()
    requires C00<N, M>;
  static int g()
    requires C0x<N, M>;
};
static_assert(same<decltype(&A<0, 0>::g), short (*)()>::value);
} // namespace constrained_overload_set

namespace order_of_specializations {
template <typename T, typename U = void, typename V = void> struct X {
  static const unsigned value = 1;
};

template <typename T, typename U> struct X<T, U, typename T::is_b> {
  static const unsigned value = 2;
};

template <typename T> struct X<T, typename T::is_a, typename T::is_b> {
  static const unsigned value = 3;
};

struct X1 {};

struct X2 {
  typedef void is_b;
};

struct X3 {
  typedef void is_a;
  typedef void is_b;
};

int check_X1[X<X1, void, void>::value == 1 ? 1 : -1];
int check_X2[X<X2, void, void>::value == 2 ? 1 : -1];
int check_X3[X<X3, void, void>::value == 3 ? 1 : -1];
} // namespace order_of_specializations

namespace default_argument_in_guide {
template <class C> struct S {
  struct rep {
    rep(int);
  };
  S(C, rep = 1) {}
};
void f() {
  S x('a');
  S<char> *p = &x;
  S y('a', 5);
}
} // namespace default_argument_in_guide

namespace alignas_of_pack {
template <typename... T> struct my_union {
  alignas(T...) char buffer[16];
};
struct alignas(8) A {
  char c;
};
struct B {
  short s;
};
static_assert(alignof(my_union<A, B>) == 8, "");
} // namespace alignas_of_pack

namespace explicit_instantiation {
template <class T> struct C1 {
  static char v;
  template <class U> static char tv;
  template <class U> static void tf();
  template <class U> struct C2 {
    static char v;
    static void f();
    template <class V> static char tv;
  };
};
extern template char C1<int>::v;
extern template char C1<int>::tv<char>;
extern template void C1<int>::tf<char>();
extern template char C1<int>::C2<long>::v;
extern template void C1<int>::C2<long>::f();
extern template char C1<int>::C2<long>::tv<char>;
} // namespace explicit_instantiation

namespace constraint_and_later_member {
template <class T>
concept member_begin = requires(T t) { t.begin(); };
struct {
  template <class T>
    requires member_begin<T>
  auto operator()(T &&) {}
} inline begin;
template <class>
concept range = requires { begin; };
template <class T>
concept can = requires(T t) { begin(t); };
struct {
  template <can T> void operator()(T &&);
} empty;
template <range R> struct owning {
  R r_;

public:
  void empty() const
    requires requires { empty(r_); };
};
template <class T>
concept HasEmpty = requires(T t) { t.empty(); };
struct CI {
  void begin();
};
static_assert(HasEmpty<owning<CI &>>);
static_assert(!HasEmpty<owning<const CI &>>);
} // namespace constraint_and_later_member

namespace declared_union {
template <class... T> union U;
template <class T, class... Ts> union U<T, Ts...> {
  T val;
  double d;
};
static_assert(sizeof(U<char>) == 8);
static_assert(__is_union(U<char>));
template <class T> union W;
template <class T> union W {
  T val;
  double d;
};
static_assert(__is_union(W<char>));
struct Q {
  W<int> w;
  U<char> u;
};
static_assert(sizeof(Q) == 16);
} // namespace declared_union

namespace variadic_union {
template <unsigned N> struct select {};
template <typename... T> union U;
template <> union U<> {
  void get(...);
};
template <typename T, typename... Ts> union U<T, Ts...> {
  T val;
  U<Ts...> rest;
  constexpr U(select<0>, T &&t) : val(static_cast<T &&>(t)) {}
  template <unsigned N, typename V> constexpr U(select<N>, V &&u) : rest(select<N - 1>(), static_cast<V &&>(u)) {}
  void destroy(unsigned e) {
    if (e)
      rest.destroy(e - 1);
    else
      val.~T();
  }
};
constexpr U<int, char, double> u(select<2>(), 6.5);
constexpr U<int, char, double> v(select<1>(), 'c');
constexpr U<int, char, double> w(select<0>(), 1);
} // namespace variadic_union

namespace member_specialization {

// expected-no-diagnostics

template <typename T> struct A {
  template <typename U> struct B {
    static constexpr int y = 0;
  };

  template <typename U> struct B<U *> {
    static constexpr int y = 1;
  };

  template <typename U> static constexpr int x = 0;

  template <typename U> static constexpr int x<U *> = 1;
};

template <typename T> template <typename U> struct A<T>::B<U[]> {
  static constexpr int y = 2;
};

template <typename T> template <typename U> constexpr int A<T>::x<U[]> = 2;

static_assert(A<short>::B<int>::y == 0);
static_assert(A<short>::B<int *>::y == 1);
static_assert(A<short>::B<int[]>::y == 2);
static_assert(A<short>::x<int> == 0);
static_assert(A<short>::x<int *> == 1);
static_assert(A<short>::x<int[]> == 2);

template <> template <typename U> struct A<int>::B {
  static constexpr int y = 3;
};

template <> template <typename U> struct A<int>::B<U &> {
  static constexpr int y = 4;
};

template <> template <typename U> struct A<long>::B<U &> {
  static constexpr int y = 5;
};

template <> template <typename U> constexpr int A<int>::x = 3;

template <> template <typename U> constexpr int A<int>::x<U &> = 4;

template <> template <typename U> constexpr int A<long>::x<U &> = 5;

static_assert(A<int>::B<int>::y == 3);
static_assert(A<int>::B<int *>::y == 3);
static_assert(A<int>::B<int[]>::y == 3);

static_assert(A<int>::B<int &>::y == 4);
} // namespace member_specialization

namespace comma_in_constraint {
template <typename T>
concept C = (f(T()), true);
template <typename T> constexpr bool foo() { return false; }
template <typename T>
  requires(f(T()), true)
constexpr bool foo()
  requires(f(T()), true)
{
  return true;
}
namespace a {
struct A {};
constexpr void f(a::A) {}
} // namespace a
static_assert(C<a::A>);
static_assert(foo<a::A>());
} // namespace comma_in_constraint

namespace excluded_from_instantiation {
#define EX __attribute__((exclude_from_explicit_instantiation))
template <class T> struct Foo {
  EX inline void a();
  EX void b();
  EX static int v;
  void c() {}
  struct EX I {
    static void n() { using Fail = typename T::fail; }
  };
};
template <class T> inline void Foo<T>::a() { using Fail = typename T::fail; }
template <class T> void Foo<T>::b() { using Fail = typename T::fail; }
template <class T> int Foo<T>::v = T::fail;
template struct Foo<int>;
} // namespace excluded_from_instantiation

namespace labels_as_values {
template <class T> int f(T n) {
  static void *table[2] = {&&begin, &&end};
  void *p = n ? &&begin : &&end;
  int k = n && k;
  goto *table[k];
  goto *(p);
begin:
  k = 1;
end:
  return k;
}
template <class... T> bool all(T... t) { return (... && t); }
} // namespace labels_as_values

namespace types_of_functions_as_arguments {
namespace std {
template <class T> struct function {
  template <class F> function(F);
};
} // namespace std
template <typename O, typename I> std::function<bool(O &Op)> f(I *i) {
  std::function<bool(O & Op)> uses([i](O &Op) { return Op == i; });
  std::function<void(O * q, int r, O)> other = nullptr;
  I x = std::function<int(O & z)>(1);
  return uses;
}
} // namespace types_of_functions_as_arguments

namespace names_of_known_bases {
void empty(int);
struct TI {
  int a;
};
int size;
struct Impl {
  bool empty() const;
  int *size;
  struct TI {
    int b;
  };
};
template <class T> struct Map : Impl {
  void f() {
    if (empty())
      return;
    *size = 1;
    TI t;
    t.b = 1;
    T u = t.b;
  }
};
template <class T> struct Out {
  struct TI {
    int c;
  };
  void f() {
    TI x;
    x.c = 1;
    TI *p = &x;
    p->c = 2;
    for (TI *q = p; q;)
      q->c = 1;
  }
};
} // namespace names_of_known_bases

namespace aligned_variables {
template <class T> void f1() {
  alignas(T) char Tmp[sizeof(T)];
  T *t = reinterpret_cast<T *>(Tmp);
}
template <class T> void f2() {
  alignas(8) char Tmp[sizeof(T)];
  T *t = reinterpret_cast<T *>(Tmp);
}
template <class T> void f3() {
  char Tmp[sizeof(T)];
  T *t = reinterpret_cast<T *>(Tmp);
}
template <class T> void f4() {
  static constexpr unsigned long x = sizeof(T), y = x;
  unsigned const z = y;
  auto w = z;
}
} // namespace aligned_variables
namespace not_labels {
int n;
struct B {
  int f();
};
template <class T> struct D : B {
  int f() { return !n++ && B::f(); }
};
} // namespace not_labels
namespace dependent_declarators {
template <class T> struct A {
  int i : 2;
  int j : (sizeof(T) > 1 ? 3 : 4) = 1;
  int k : (sizeof(T) > 1 ? 3 : 4) { 1 };
  operator T();
  A() { T (A::*p)() = &A::operator T; }
  void f() {
    decltype(i) x;
    decltype(T::E) y;
    typename decltype(T::E)::Z z;
  }
};
} // namespace dependent_declarators
namespace unknown_friends {
template <class T> struct A {
  void f();
};
template <class T> class C {
  static void g() {}
  friend struct A<int>;
};
template <class T> void A<T>::f() { C<void>::g(); }
struct S {
  int b;
  friend void f(int) noexcept(noexcept(b));
};
struct Base {
  operator const int &() const;
};
template <class T> struct D : Base {
  int f() const { return Base::operator const T &(); }
};
int x = D<int>().f();
} // namespace unknown_friends

// A default argument does not make the condition after noexcept one outside a template.
namespace noexcept_and_default {
template <int... I> struct Seq {};
int g(int);
template <class T, int... I> T make(Seq<I...>, T * = nullptr) noexcept(noexcept(T(g(I)...))) { return T(g(I)...); }
struct A {
  template <class T> void m(T x, int = 1) noexcept(noexcept(T(x))) {}
};
} // namespace noexcept_and_default

// Bodies are read after the using-directive, which they do not see.
namespace later_directive {
namespace inner {
enum class K { A };
}
enum class K { B };
template <class T> struct S { K k = K::B; };
template <class T> K f(T) { return K::B; }
struct M {
  K m() { return K::B; }
};
using namespace inner;
S<int> s;
later_directive::M m;
auto x = f(1);
} // namespace later_directive

// Partial ordering of value parameters whose types contain auto or depend on earlier parameters.
namespace order_of_auto_specializations {
template <class T> struct A {
  template <auto X> struct B;
  template <auto *P> struct B<P>;
  template <auto **P> struct B<P> { using pointee = decltype(+**P); };
  template <auto (*P)(T)> struct B<P> { using param = T; };
  template <class U, auto (*P)(T, U)> struct B<P> { using param2 = U; };
};
int *n;
void f(int);
void g(int, int);
using Int = int;
using Int = A<int>::B<&n>::pointee;
using Int = A<int>::B<&f>::param;
using Int = A<int>::B<&g>::param2;

double h(int, bool);
template <int, auto &F> struct RefOrder;
template <auto &F> struct RefOrder<0, F>;
template <class R, class... Args, R (&F)(Args...)> struct RefOrder<0, F> { using type = R; };
using Double = double;
using Double = RefOrder<0, h>::type;

template <auto X> struct PtrOrder;
template <class T, T *P> struct PtrOrder<P> { static constexpr int v = 1; };
template <auto **P> struct PtrOrder<P> { static constexpr int v = 2; };
template <int *P> struct PtrOrder<P> { static constexpr int v = 3; };
int x;
static_assert(PtrOrder<&n>::v == 2);
static_assert(PtrOrder<&x>::v == 3);

template <int> struct Tag {};
template <class T, class U, Tag V> struct DeducedOrder;
template <class T, Tag V> struct DeducedOrder<T, T, V> { static constexpr int v = 1; };
template <class T, Tag<0> V> struct DeducedOrder<T, T, V> { static constexpr int v = 2; };
Tag<0> tag;
static_assert(DeducedOrder<float, float, tag>::v == 2);
} // namespace order_of_auto_specializations

// The type of the value in C<T, 1> is that of the parameter of C, but the deduced type has the value as it is written.
namespace values_for_template_template_parameters {
template <class T, unsigned long N> struct Array {};
template <class T, auto N> struct Any {};
template <class T> constexpr int v = 0;
template <template <class, unsigned long> class C, class T> constexpr int v<C<T, 1>> = 1;
static_assert(v<Array<int, 1>> == 1 && v<Array<int, 2>> == 0);
static_assert(v<Any<int, 1>> == 1 && v<Any<int, 1ul>> == 0);
template <class T> constexpr int w = 0;
template <template <class, int> class C, class T> constexpr int w<C<T, 1l>> = 1;
static_assert(w<Any<int, 1l>> == 1 && w<Any<int, 1>> == 0);
int object;
template <const int *> struct Pointer {};
template <template <const int *> class C> constexpr int pointer(C<&object>) { return 1; }
static_assert(pointer(Pointer<&object>()) == 1);
} // namespace values_for_template_template_parameters

// The type of the parameter of Z is a parameter of the template around it, not one of the argument for C.
namespace types_of_nested_parameters {
template <class B, template <template <B> class Z> class C> struct X {};
template <template <int> class> struct A {};
X<int, A> x;
template <class B> struct Partial;
template <class B, template <template <B> class> class C> struct Partial<X<B, C>> {};
Partial<X<int, A>> partial;
template <class B> struct Outer {
  template <class D> struct Inner {
    template <template <template <B, D> class> class C> struct Y {};
    template <template <int, long> class> struct M {};
    Y<M> y;
  };
};
Outer<int>::Inner<long> inner;
template <class B, template <template <B> class> class C, template <B> class D> constexpr int f(C<D>, B) { return 1; }
template <int> struct T {};
static_assert(f(A<T>(), 1) == 1);
} // namespace types_of_nested_parameters
