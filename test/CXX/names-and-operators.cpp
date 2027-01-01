// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t output
// Names, operators and conversions. Each t() returns 0.
#include <typeinfo>
extern "C" int printf(const char *, ...);
namespace operators_in_partial_specializations {
namespace A {
struct foo {};
} // namespace A
namespace B {
struct bar {};
} // namespace B
A::foo &operator<<(A::foo &f, const B::bar &);
namespace C {
template <class T> T val();
A::foo &operator<<(A::foo &f, int in);
template <class T, class = void> struct H {
  static constexpr bool value = false;
};
template <class T> struct H<T, decltype(val<A::foo &>() << val<T>(), void())> {
  static constexpr bool value = true;
};
} // namespace C
static_assert(!C::H<B::bar>::value, "");
int t() { return 0; }
} // namespace operators_in_partial_specializations
namespace fixed_parameters_first {
template <class T> struct M {
  typedef typename T::type type;
};
struct S {};
template <class T> typename M<T>::type foo(T, S);
int foo(int, int) { return 0; }
int t() { return foo(0, 0); }
} // namespace fixed_parameters_first
namespace pseudo_destructors {
template <class T> T &&declval();
template <class T, class = decltype(declval<T>().~T())> void f(int) = delete;
template <class T> void f(...) {}
int t() {
  f<int &>(0);
  return 0;
}
} // namespace pseudo_destructors
namespace ambiguous_bases_in_sfinae {
struct A {};
struct B : A {};
struct C : A {};
struct D : B, C {};
template <class To> void aux(To);
template <class To, class From> auto t(int) -> decltype(sizeof(aux<To>(From()), 1), char());
template <class, class> long t(...);
int t() { return sizeof(t<A *, D *>(0)) - sizeof(long); }
} // namespace ambiguous_bases_in_sfinae
namespace using_typename {
struct X {
  typedef int N;
};
template <class T> struct A {
  typedef X type;
};
template <class T> struct B : A<T> {
  using typename A<T>::type;
  typename type::N x;
};
template <class T> struct C : B<T> {
  using typename B<T>::type;
  typename type::N y;
};
struct D : C<int> {
  using C<int>::type;
  type::N z;
};
int t() {
  D d{};
  return d.z;
}
} // namespace using_typename
namespace conversion_to_function_pointer {
struct Z {
  typedef void (*F)(int);
  template <class T> operator F() const &&;
  template <class T> operator T() &&;
  operator F() const & { return nullptr; }
};
int t() {
  Z z;
  void (*p)(int) = z;
  return p != nullptr;
}
} // namespace conversion_to_function_pointer
namespace hidden_friend_class {
namespace N {
class A {
  friend class B;
  int i = 0;
};
} // namespace N
class N::B {
public:
  int f() { return A().i; }
};
int t() { return N::B().f(); }
} // namespace hidden_friend_class
namespace strong_directive {
namespace C {
namespace D {
int i = 0;
}
[[gnu::strong]] using namespace D;
} // namespace C
int t() { return C::i; }
} // namespace strong_directive
namespace two_phase_operators {
template <class T> struct wrap {};
template <class T> bool operator==(wrap<T>, wrap<T>) { return false; }
template <class T> int g(T, wrap<wrap<int>> x) {
  bool b = x == x;
  return b;
}
template <class T> void operator==(wrap<wrap<T>>, wrap<wrap<T>>);
int t() {
  wrap<wrap<int>> x;
  return g(17, x);
}
} // namespace two_phase_operators
namespace enum_behind_function {
namespace N {
enum e { a };
void e(char);
} // namespace N
int t() {
  using N::e;
  enum e x = N::a;
  return x;
}
} // namespace enum_behind_function
namespace operator_named_in_template {
struct S {};
namespace N {
template <class T> bool operator==(T, int) { return false; }
} // namespace N
namespace M {
template <class T> bool operator==(T, double) { return true; }
} // namespace M
template <class T> bool f(T t) {
  using N::operator==;
  return t == 1;
}
template <class T> bool g(T t) {
  using M::operator==;
  return t == 1;
}
int t() {
  S s;
  return f(s) + g(s) - 1;
}
} // namespace operator_named_in_template
namespace friend_function_of_other_instance {
template <class T> struct A {
  T x;
  A(T t) : x(t) {}
  friend A<int> foo(const A<unsigned> &);
};
A<int> foo(const A<unsigned> &a) {
  A<int> r(a.x);
  return r;
}
int t() { return foo(A<unsigned>(0)).x; }
} // namespace friend_function_of_other_instance
namespace value_behind_label {
int t() {
  if (({
        goto test;
      test:
        1;
      }) != 1)
    return 1;
  return 0;
}
} // namespace value_behind_label
namespace composite_pointers {
template <class T> T fn() { return T(); }
template <class T, class U> struct same;
template <class T> struct same<T, T> {};
struct A {};
template <class T, class U, class R> void t() { same<decltype(true ? fn<T>() : fn<U>()), R> s; }
int t() {
  t<const int *A::*, volatile int *A::*, const volatile int *const A::*>();
  t<int *const *, const int **, const int *const *>();
  return 0;
}
} // namespace composite_pointers
namespace braces_as_arguments {
struct S {
  int a, b;
};
template <S s> struct X {
  int v = s.b;
};
template <class T, T t> int g() { return t.a; }
int t() { return X<{1, 2}>().v + X<{}>().v - 2 + g<S, {3}>() - 3; }
} // namespace braces_as_arguments
namespace friend_member_template {
template <class T> struct A {
  template <class U> struct B {
    int f();
  };
};
class C {
  int i = 5;
  template <class T> template <class U> friend struct A<T>::B;
};
template <class T> template <class U> int A<T>::B<U>::f() {
  C c;
  return c.i;
}
int t() { return A<int>::B<char>().f() - 5; }
} // namespace friend_member_template
namespace friend_nested_class {
template <class T> struct A {
  struct B {
    int f();
  };
};
class C {
  int i = 5;
  template <class T> friend struct A<T>::B;
};
template <class T> int A<T>::B::f() {
  C c;
  return c.i;
}
int t() { return A<int>::B().f() - 5; }
} // namespace friend_nested_class
namespace enum_of_object {
template <class T> struct S {
  enum E { a };
  int f() { return this->E::a + this->S::a; }
};
int t() {
  S<int> s;
  return s.f() + s.E::a;
}
} // namespace enum_of_object
namespace type_of_function_in_conversion {
struct B {
  operator const int &() const {
    static int r = 0;
    return r;
  }
  int f() {
    using Y = int;
    return B::operator const Y &();
  }
};
int t() { return B().f(); }
} // namespace type_of_function_in_conversion
namespace conversion_of_own_instance {
template <class T> struct A {
  int i = 0;
};
struct B {
  operator A<B>() { return {}; }
  template <class T> int f() { return B::operator A<T>().i; }
};
int t() { return B().f<B>(); }
} // namespace conversion_of_own_instance
namespace specialized_member_names {
template <class T> struct D {
  typedef int Type;
  void f(Type);
};
template <> void D<char>::f(Type) {}
int t() {
  D<char>().f(1);
  return 0;
}
} // namespace specialized_member_names
namespace specialized_static_member {
template <class T> struct D {
  typedef int Type;
  static int v;
};
template <> int D<char>::v = sizeof(Type);
int t() { return D<char>::v - 4; }
} // namespace specialized_static_member
namespace default_arguments_of_templates {
template <class> struct M {
  static constexpr int v = 0;
};
template <template <class> class t, class T> struct M<t<T>> {
  static constexpr int v = 1;
};
template <template <class, class> class t, class T, class U> struct M<t<T, U>> {
  static constexpr int v = 2;
};
template <class, class = void> struct O {};
template <class> struct P;
int t() { return M<O<void, void>>::v * 4 + M<O<int>>::v * 16 + M<P<int>>::v - 41; }
} // namespace default_arguments_of_templates
namespace default_arguments_that_differ {
template <class> struct M {
  static constexpr int v = 0;
};
template <template <class> class t, class T> struct M<t<T>> {
  static constexpr int v = 1;
};
template <class, class = void> struct O {};
int t() { return M<O<void, void>>::v * 4 + M<O<int>>::v * 16 + M<O<int, int>>::v - 20; }
} // namespace default_arguments_that_differ
namespace local_operator {
struct S {};
namespace N {
int operator+(S, S) { return 0; }
} // namespace N
struct X {
  S s;
  int f() {
    using N::operator+;
    auto l = [&] { return s + s; };
    return l();
  }
};
int t() { return X().f(); }
} // namespace local_operator
namespace local_directive {
struct S {};
namespace N {
int operator+(S, S) { return 0; }
} // namespace N
template <class T> int f() {
  using namespace N;
  T s;
  return s + s;
}
int t() { return f<S>(); }
} // namespace local_directive
namespace call_with_known_arguments {
namespace N {
struct S {
  int i = 0;
};
int g(S, long) { return 0; }
} // namespace N
template <class T> int f(T t) {
  N::S s;
  return g(s, 1) + t;
}
namespace N {
int g(S, int) { return 1; }
} // namespace N
int t() { return f(0); }
} // namespace call_with_known_arguments
// The first is defined in a namespace, the second is the same function.
namespace c_functions {
namespace N {
extern "C" inline int same() { return 0; }
} // namespace N
namespace M {
extern "C" int same();
int t() { return same(); }
} // namespace M
using M::t;
} // namespace c_functions
namespace specialized_member_auto {
template <typename T> struct A {
  void g(auto);
};
template <typename T> void A<T>::g(auto) {}
template <> void A<int>::g(auto) {}
int t() {
  A<int>().g(1);
  return 0;
}
} // namespace specialized_member_auto
namespace specialized_nested_auto {
template <class T> struct A {
  template <class V> struct B {
    int g(auto) { return 1; }
  };
};
template <> template <> int A<int>::B<char>::g(auto) { return 2; }
int t() { return A<int>::B<char>().g(1) - 2 + A<int>::B<int>().g(1) - 1; }
} // namespace specialized_nested_auto
namespace specialized_member_template {
template <class T> struct A {
  template <class U> void f(U);
  template <class U> static constexpr int g() { return 0; }
};
template <> template <class U> void A<int>::f(U) {}
template <> template <class U> constexpr int A<int>::g() { return 1; }
static_assert(A<int>::g<int>() == 1);
static_assert(A<char>::g<int>() == 0);
int t() {
  A<int>().f(1);
  return 0;
}
} // namespace specialized_member_template
namespace specialized_partial {
template <typename T> struct A {
  template <typename U> struct B {
    static constexpr int y = 0;
  };
  template <typename U> struct B<U *> {
    static constexpr int y = 1;
  };
};
template <> template <typename U> struct A<int>::B {
  static constexpr int y = 3;
};
template <> template <typename U> struct A<long>::B<U &> {
  static constexpr int y = 5;
};
static_assert(A<int>::B<int *>::y == 3);
static_assert(A<long>::B<int *>::y == 1);
static_assert(A<long>::B<int &>::y == 5);
int t() { return 0; }
} // namespace specialized_partial
namespace specialized_member_variable {
template <typename T> struct A {
  template <typename U> static constexpr int x = 0;
  template <typename U> static constexpr int x<U *> = 1;
};
template <> template <typename U> constexpr int A<int>::x = 3;
template <> template <typename U> constexpr int A<long>::x<U &> = 5;
static_assert(A<int>::x<int *> == 3);
static_assert(A<long>::x<int *> == 1);
static_assert(A<long>::x<int &> == 5);
int t() { return 0; }
} // namespace specialized_member_variable
namespace specialized_in_class_constrained {
template <typename T> struct D {
  template <typename U> static constexpr int f(U);
  template <typename U>
  static constexpr int f(U)
    requires(sizeof(T) == 1);
  template <> constexpr int f(int) { return 1; }
};
static_assert(D<char>::f(0) == 1);
static_assert(D<char[2]>::f(0) == 1);
int t() { return 0; }
} // namespace specialized_in_class_constrained
namespace specialized_in_class {
template <class T> struct D {
  template <class U> int f(U) { return 0; }
  template <> int f(int) { return sizeof(T); }
  int g() { return f(1) + f('a'); }
};
int t() { return D<char>().g() - 1; }
} // namespace specialized_in_class
namespace class_specialized_in_class {
template <class T> struct D {
  template <class U> struct B {
    static constexpr int v = 0;
  };
  template <> struct B<int> {
    static constexpr int v = sizeof(T);
  };
};
static_assert(D<char>::B<int>::v == 1);
static_assert(D<short>::B<int>::v == 2);
static_assert(D<short>::B<char>::v == 0);
int t() { return 0; }
} // namespace class_specialized_in_class
namespace variable_specialized_in_class {
template <class T> struct D {
  template <class U> static constexpr int v = 0;
  template <> static constexpr int v<int> = sizeof(T);
};
static_assert(D<char>::v<int> == 1);
static_assert(D<short>::v<int> == 2);
static_assert(D<short>::v<char> == 0);
int t() { return 0; }
} // namespace variable_specialized_in_class
namespace specialized_in_plain_class {
struct D {
  template <class U> int f(U) { return 0; }
  template <> int f(int) { return 3; }
  int g() { return f(1); }
};
int t() { return D().g() - 3; }
} // namespace specialized_in_plain_class
namespace pack_of_template_parameters {
template <typename...> struct TL;
template <class... T> struct E {
  template <template <T> class... L, template <int> class... M> struct D {
    using X = TL<L<0>..., M<1>...>;
  };
};
template <int> struct I1;
template <char> struct C1;
using E2 = E<int, char>::D<I1, C1, I1, I1>::X;
using E2 = TL<I1<0>, C1<0>, I1<1>, I1<1>>;
int t() { return 0; }
} // namespace pack_of_template_parameters
namespace using_of_constrained {
template <class T>
concept E = sizeof(T) == 1;
struct B2 {
  template <E T> constexpr int foo() { return 0; }
  template <E T> constexpr int bar(T) { return 0; }
};
struct D2 : B2 {
  using B2::bar;
  using B2::foo;
  template <class T> constexpr int foo() { return 1; }
  template <class T> constexpr int bar(T) { return 1; }
};
static_assert(D2().foo<char>() == 0);
static_assert(D2().foo<int>() == 1);
static_assert(D2().bar('a') == 0);
static_assert(D2().bar(1) == 1);
int t() { return 0; }
} // namespace using_of_constrained
namespace conversion_to_alias {
template <typename T, bool B> using Fn = T() noexcept(B);
struct CB {
  template <typename T> operator Fn<T, true> *() { return nullptr; }
};
void (*p2)() = CB();
void (*p4)() noexcept = CB();
int t() { return 0; }
} // namespace conversion_to_alias
namespace alignment_of_pack {
template <typename... T> struct U {
  alignas(T...) char b[16];
};
struct alignas(8) A {
  char c;
};
struct B {
  short s;
};
static_assert(alignof(U<A, B>) == 8, "");
int t() { return 0; }
} // namespace alignment_of_pack
namespace other_instance_in_template {
template <typename T> struct A {
  template <typename U> static constexpr int f();
  template <typename U> struct B;
  template <typename U> struct B<U *>;
};
template <> template <typename U> constexpr int A<short>::f() { return A<long>::f<U>(); }
template <> template <typename U> constexpr int A<long>::f() { return 3; }
static_assert(A<short>::f<int>() == 3);
int t() { return 0; }
} // namespace other_instance_in_template
namespace constrained_members_of_instance {
template <class T>
concept I = sizeof(T) == 4;
template <class T>
concept J = I<T> && true;
template <class T> struct A {
  using V = T;
  struct N {
    static int f()
      requires I<V>
    {
      return 1;
    }
    static int f()
      requires J<T>
    {
      return 2;
    }
    template <class U>
    static int g(U)
      requires I<U> && I<T>
    {
      return 3;
    }
    template <class U>
    static int g(U)
      requires I<U> && J<V>
    {
      return 4;
    }
  };
};
int t() { return A<int>::N::f() * 10 + A<int>::N::g(1) - 24; }
} // namespace constrained_members_of_instance
namespace constrained_members_with_alias {
template <class T, class U>
concept C = (T(), true);
template <class T>
concept D = (T(), true);
template <class T> constexpr bool foo() { return false; }
template <class T>
  requires D<T>
constexpr bool foo()
  requires D<T>
{
  return true;
}
static_assert(foo<int>());
int t() { return 0; }
} // namespace constrained_members_with_alias
namespace constraint_before_auto {
template <class T>
concept One = sizeof(T) == 1;
template <class T>
  requires One<T>
auto f(T) {
  return 1;
}
template <class T> auto f(T) { return 2; }
int t() { return f('a') * 10 + f(1) - 12; }
} // namespace constraint_before_auto
namespace excluded_nested_class {
template <class T> struct Foo {
  struct __attribute__((exclude_from_explicit_instantiation)) I {
    static void n() { using Fail = typename T::fail; }
  };
};
template struct Foo<int>;
int t() { return 0; }
} // namespace excluded_nested_class
namespace constraint_with_capture {
template <class T> void test() {
  int x;
  auto l = [x = 1]()
    requires __is_same
  (const int &, decltype((x))) { return x; };
  l();
  auto m = [x = 1]() mutable
    requires __is_same
  (int &, decltype((x))) { return x; };
  m();
}
int t() {
  test<int>();
  return 0;
}
} // namespace constraint_with_capture
namespace reopened_inline_namespace {
inline namespace One {
namespace Term {}
} // namespace One
namespace Term {
void bob();
}
void One::Term::bob() {}
int t() {
  Term::bob();
  return 0;
}
} // namespace reopened_inline_namespace
namespace old_literal_operators {
void operator""
             "" _x(unsigned long long) {}
void operator""
             ""_w
             ""(unsigned long long) {}
int t() {
  3_x;
  4_w;
  return 0;
}
} // namespace old_literal_operators
namespace private_base_of_member_pointer {
struct B {};
struct D : private B {};
template <class T> T &&dv();
int B::*pm = 0;
template <class T, class = decltype(dv<T>().*pm)> constexpr int s(int) { return 1; }
template <class> constexpr int s(bool) { return 0; }
static_assert(s<D>(0) == 0);
template <class T, class = decltype(dv<T>()->*pm)> constexpr int u(int) { return 1; }
template <class> constexpr int u(bool) { return 0; }
static_assert(u<D *>(0) == 0);
int t() { return 0; }
} // namespace private_base_of_member_pointer
namespace anonymous_struct_in_signature {
template <class> struct C {
  struct {
    int i;
  };
  int g(const C m) {
    decltype(m.i) k = m.i;
    return k;
  }
  auto operator*(const C m) -> decltype(m.i) { return m.i; }
};
int t() {
  C<float> a{{3}};
  return a.g(a) - 3 + a * a - 3;
}
} // namespace anonymous_struct_in_signature
namespace escalation_in_templates {
consteval int zero(int) { return 0; }
constexpr int f(auto i) { return zero(i); }
constexpr int g(auto) { return f(42); }
auto q = &g<int>;
int t() { return g(2) + q(3); }
} // namespace escalation_in_templates
namespace escalation_before_definition {
consteval int f(int);
struct S {
  int a = 0;
  int b = f(a);
};
constexpr bool g(auto i) {
  S s{i};
  return s.b == 2 * i;
}
consteval int f(int i) { return 2 * i; }
int t() {
  static_assert(g(42));
  return 0;
}
} // namespace escalation_before_definition
namespace explicit_arguments_of_functions {
void e();
void e(int);
namespace N {
struct A {};
template <class T> int f(T) { return 1; }
template <class T> int e(T) { return 3; }
} // namespace N
int t() { return e<N::A>(N::A()) + f<N::A>(N::A()) - 4; }
} // namespace explicit_arguments_of_functions
namespace incomplete_interconvertible {
struct A;
static_assert(__is_pointer_interconvertible_base_of(A, A));
static_assert(__is_pointer_interconvertible_base_of(const A, volatile A));
int t() { return 0; }
} // namespace incomplete_interconvertible
namespace reversed_operator_of_template {
template <class T> struct A {
  template <class U> bool operator==(const A<U> &) { return true; }
};
int t() {
  A<int> a;
  A<void> b;
  return !(a == b);
}
} // namespace reversed_operator_of_template
namespace destructor_name_of_argument {
template <template <class> class T, class U> struct Test {
  void fun() {
    T<U> d;
    d.~GG<int>();
  }
};
template <class> struct GG {};
int t() {
  Test<GG, int> b;
  b.fun();
  return 0;
}
} // namespace destructor_name_of_argument
namespace friend_with_explicit_arguments {
template <int X, int Y> int bar() { return X + Y; }
template <class T> struct R {
  template <int X> friend int foo(R<T>);
};
template <class T, int Y> struct W {
  template <int X> friend int foo(R<T>) { return bar<X, Y>(); }
};
int t() {
  W<int, 20>{};
  return foo<10>(R<int>{}) - 30;
}
} // namespace friend_with_explicit_arguments
namespace hidden_moves {
struct M {
  M() {}
  M(const M &) {}
  M(M &&) = delete;
  M &operator=(const M &) { return *this; }
  M &operator=(M &&) = delete;
};
struct S {
  int copied = 0, moved = 0;
  S() {}
  S(const S &o) : copied(o.copied + 1), moved(o.moved) {}
  S(S &&o) : copied(o.copied), moved(o.moved + 1) {}
  S &operator=(const S &) {
    ++copied;
    return *this;
  }
  S &operator=(S &&) {
    ++moved;
    return *this;
  }
};
struct B {
  M m;
};
struct D {
  B b;
  S s;
};
int t() {
  D a;
  D b = static_cast<D &&>(a);
  b = static_cast<D &&>(a);
  return b.s.copied * 10 + b.s.moved - 2;
}
} // namespace hidden_moves
namespace returned_nonconst_copy {
struct F {
  struct C {
    C() {}
    C(C &) {}
  } b;
};
int t() {
  F f;
  auto g = [&] {
    F h;
    return h;
  };
  g();
  return 0;
}
} // namespace returned_nonconst_copy
namespace noexcept_delete {
struct T {
  void operator delete(void *) throw();
};
struct V {
  void operator delete(void *);
};
T *p;
V *q;
static_assert(noexcept(delete p) && noexcept(delete q));
int t() { return 0; }
} // namespace noexcept_delete
namespace reference_initializers_in_arrays {
struct T;
struct A {
  int a = 1;
  int &&b = 2;
};
A x{};
A y[2]{{}};
struct W {
  A a[2];
};
W w{};
int t() { return x.b + y[1].b + w.a[1].b - 6; }
} // namespace reference_initializers_in_arrays
namespace assignment_of_base_by_using {
struct A;
struct B {
  constexpr A &operator=(const A &);
};
struct A : B {
  using B::operator=;
  int k;
};
int t() {
  A a, b;
  b.k = 2;
  a = b;
  return a.k - 2;
}
} // namespace assignment_of_base_by_using
namespace deduced_alias_parameter {
template <class C, unsigned N> struct S {
  constexpr S(const C (&p)[N]) {
    for (int i = 0; i < N; ++i)
      d[i] = p[i];
  }
  C d[N]{};
};
template <unsigned N> using F = S<char, N>;
template <F p> constexpr int foo() { return p.d[0]; }
int t() { return foo<"hello">() - 'h'; }
} // namespace deduced_alias_parameter
namespace deduced_alias_in_class {
template <class C, unsigned N> struct S {
  constexpr S(const C (&p)[N]) {
    for (int i = 0; i < N; ++i)
      d[i] = p[i];
  }
  C d[N]{};
};
template <unsigned N> using F = S<char, N>;
template <F p> struct Q {
  static constexpr int v = sizeof(p.d);
};
int t() { return Q<"hello">::v - 6; }
} // namespace deduced_alias_in_class
namespace overloads_for_later_parameters {
void f(int);
void f(float);
template <class T, T F, T G, bool b = F == G> struct X {
  static constexpr int v = b;
};
int t() { return X<void(int), f, f>::v - 1; }
} // namespace overloads_for_later_parameters
namespace guide_of_specialization {
template <class... T> struct I;
template <class A, class... T> struct I<A, T...> {};
template <class... T> struct X : I<T...> {
  template <class... U> static constexpr bool ok() { return sizeof...(T) == sizeof...(U); }
  X(const T &...) {}
  template <class... U>
    requires(ok<U...>())
  X(U &&...) {}
  int a = 2;
};
template <> struct X<> {
  int a = 1;
};
template <class... T> X(T...) -> X<T...>;
int t() {
  X x(1, 2);
  X y;
  return x.a * 2 + y.a - 5;
}
} // namespace guide_of_specialization
namespace guide_with_plain_parameter {
struct Tag {};
template <class T> struct X {
  template <class U>
    requires(sizeof(U) > 0)
  X(Tag, U, T) {}
  X(int, T, int) {}
  int a = 2;
};
int t() {
  X x(1, 2, 3);
  X y(Tag(), 1, 2);
  return x.a + y.a - 4;
}
} // namespace guide_with_plain_parameter
namespace lambda_class_as_argument {
template <class F> int f() { return F{}(4); }
int t() {
  return f<decltype([](auto x) {
           struct A {
             int z;
             int g() { return z; }
           };
           A y{x};
           return y.g();
         })>() -
         4;
}
} // namespace lambda_class_as_argument
namespace nested_lambda_as_argument {
template <class F> int f() { return F{}(4); }
int t() {
  return f<decltype([](int x) {
           enum { a = 1 };
           auto h = [&](auto y) { return x + y - a; };
           return h(1);
         })>() -
         4;
}
} // namespace nested_lambda_as_argument
namespace lambda_in_member_alias {
template <class T> struct Q {
  using F = decltype([](T a) {
    T b = a;
    return b;
  });
  template <class U> static constexpr auto h = [](U a) { return a; };
};
int t() { return Q<int>::F{}(3) - 3 + Q<int>::h<int>(0); }
} // namespace lambda_in_member_alias
namespace pack_for_fixed_parameters {
template <typename... T> struct A {
  template <T...> struct B {};
};
template <int... Ns> int f(A<unsigned, char, long long>::B<0, Ns...>) { return sizeof...(Ns); }
int t() { return f<1, 2>({}) - 2; }
} // namespace pack_for_fixed_parameters
namespace generic_lambda_as_argument {
template <class F> auto f(int) { F{}(0); }
template <class F, int... J> void g() { (..., f<F>(J)); }
int t() {
  g<decltype([](auto) {}), 1, 2>();
  return 0;
}
} // namespace generic_lambda_as_argument
namespace static_overload_in_generic_lambda {
int r;
struct A {
  void f(int) { r = 1; }
  static void f(double) { r = 2; }
  int b() {
    auto l0 = [&](auto z) { return sizeof(f(z), 1); };
    l0(0.0);
    return l0(1) - 4;
  }
};
int t() {
  A a;
  return a.b();
}
} // namespace static_overload_in_generic_lambda
namespace static_overload_without_object {
int r;
struct A {
  void f(int) { r = 1; }
  static void f(double) { r = 2; }
};
struct O {
  void f(int) { r = 1; }
  static void f(double) { r = 2; }
};
struct B : A {
  int b() {
    auto l0 = [&](auto) {
      O::f(2.4);
      A::f(2.4);
    };
    l0(0.0);
    return r;
  }
};
int t() {
  B a;
  return a.b() - 2;
}
} // namespace static_overload_without_object
namespace inline_namespace_reopened {
inline namespace One {
inline namespace Two {}
} // namespace One
inline namespace Two {
int weed();
}
int One::Two::weed() { return 0; }
int t() { return weed(); }
} // namespace inline_namespace_reopened
namespace virtual_consteval {
struct I {
  virtual consteval int f() const = 0;
  virtual int g() { return 5; }
};
struct A : I {
  consteval int f() const override { return 1; }
};
struct B : A {
  constexpr B() {}
  consteval int f() const override { return 2; }
  int g() override { return 7; }
};
consteval int f() {
  B b;
  const I &i = b;
  const A a = b;
  return i.f() * 10 + static_cast<const I &>(a).f();
}
static_assert(f() == 21);
int t() {
  B b;
  I *i = &b;
  return i->g() - 7 + sizeof(B) - 8;
}
} // namespace virtual_consteval
namespace lambda_in_requires {
void test(auto p)
  requires requires {
    {
      [](auto p) { return p; }(p)
    };
  }
{}
int t() {
  test(1);
  return 0;
}
} // namespace lambda_in_requires
namespace member_function_without_call {
template <class D, class T>
constexpr decltype(auto) invoke(D(T::*p), T &&t) noexcept(noexcept(t.*p))
  requires requires { t.*p; }
{
  return t.*p;
}
char invoke(...);
struct A {
  int f();
};
int t() {
  static_assert(sizeof(invoke(&A::f, A())) == 1);
  return 0;
}
} // namespace member_function_without_call
namespace elided_braces_after_designator {
struct O {
  struct P {
    int x;
  } put;
};
O y{.put = 3};
O z{.put = {4}};
int t() { return y.put.x + z.put.x - 7; }
} // namespace elided_braces_after_designator
namespace this_in_lambda_parameters {
struct C {
  int f() {
    auto z = []<class T, decltype(T()(this)) n>() { return n - 8; };
    return z.template operator()<int (*)(C *), 8>();
  }
};
int t() { return C().f(); }
} // namespace this_in_lambda_parameters
namespace initializer_of_specialized_member {
template <class T> class C {
  enum E { a = 3 };
  static int o;
};
template <> int C<int>::o = a;
int t() { return 0; }
} // namespace initializer_of_specialized_member
namespace constructor_of_specialized_member {
template <class T> class C {
  template <class P> C(P) {}
  static C o;
};
template <> C<int> C<int>::o(0);
int t() { return 0; }
} // namespace constructor_of_specialized_member
namespace hidden_move_in_traits {
struct M {
  M() {}
  M &operator=(const M &) { return *this; }
  M &operator=(M &&) = delete;
};
struct B {
  M m;
};
static_assert(__is_assignable(B &, B &&));
static_assert(!__is_assignable(M &, M &&));
static_assert(__is_assignable(B &, B));
int t() { return 0; }
} // namespace hidden_move_in_traits
namespace narrowed_template_argument {
template <bool, class T = void> struct E {};
template <class T> struct E<true, T> {
  typedef T type;
};
template <class T>
concept c = requires { typename E<sizeof(T), bool>::type; };
static_assert(c<char> && !c<int>);
int t() { return 0; }
} // namespace narrowed_template_argument
namespace narrowed_in_operator {
template <class T> struct A {};
template <bool, class T = void> struct E {};
template <class T> struct E<true, T> {
  typedef T type;
};
template <class T> auto operator==(A<T>, A<T>) -> typename E<sizeof(T() == T()), bool>::type;
struct D {};
int operator==(D, D);
template <class T>
concept c = requires(A<T> t) { t == t; };
template <class T>
concept n = requires(A<T> t) { t != t; };
static_assert(!c<D> && c<int> && !n<D>);
int t() { return 0; }
} // namespace narrowed_in_operator
namespace cast_from_incomplete {
struct I;
template <typename B> struct P : B {};
void t(I *i) {
  auto *p = (P<I> *)i;
  (void)p;
}
int t() { return 0; }
} // namespace cast_from_incomplete
namespace member_variable_template {
template <class T> struct B {
  template <class U> static int v;
  template <class U> static int v<U *>;
};
template <class T> template <class U> int B<T>::v = 1;
template <class T> template <class U> int B<T>::v<U *> = sizeof(T) + sizeof(U);
int t() { return B<int>::v<char *> * 10 + B<int>::v<char> - 51; }
} // namespace member_variable_template
namespace captured_type_in_result {
int t() {
  int x = 0;
  auto l = [x]() -> decltype((x)) { return x; };
  static_assert(__is_same(decltype(l()), const int &));
  auto m = [x]() mutable -> decltype((x)) { return x; };
  static_assert(__is_same(decltype(m()), int &));
  return 0;
}
} // namespace captured_type_in_result
namespace captured_type_by_default {
int t() {
  int x = 0;
  auto l = [=]() -> decltype((x)) { return x; };
  static_assert(__is_same(decltype(l()), const int &));
  auto m = [&]() -> decltype((x)) { return x; };
  static_assert(__is_same(decltype(m()), int &));
  return 0;
}
} // namespace captured_type_by_default
namespace captured_type_of_initializer {
int t() {
  int x = 0;
  auto l = [y = x]() -> decltype((y)) { return y; };
  static_assert(__is_same(decltype(l()), const int &));
  auto k = [x](decltype((x)) z) { return x; };
  return 0;
}
} // namespace captured_type_of_initializer
namespace captured_type_in_generic_lambda {
int t() {
  int x = 0;
  auto l = [x](auto z) -> decltype((x)) { return x; };
  static_assert(__is_same(decltype(l(1)), const int &));
  return 0;
}
} // namespace captured_type_in_generic_lambda
namespace this_in_result_of_lambda {
struct A {
  int x = 3;
  int f() {
    auto l = [this]() -> decltype(this->x) { return x; };
    auto m = [this]() -> decltype(x) { return x; };
    auto g = [this](auto y) -> decltype(this->x + y) { return x + y; };
    auto n = [this](auto y) -> decltype(h(y)) { return h(y); };
    auto p = [=, *this]() mutable -> decltype((x)) { return x; };
    return l() + m() + g(1) + n(2) + p() - 15;
  }
  int h(int i) { return i; }
};
int t() { return A().f(); }
} // namespace this_in_result_of_lambda
namespace const_this_in_result {
struct A {
  int x = 3;
  int f() const {
    auto l = [this]() -> decltype((x)) { return x; };
    static_assert(__is_same(decltype(l()), const int &));
    auto k = [this]() -> decltype(this) { return this; };
    static_assert(__is_same(decltype(k()), const A *));
    return l() - 3;
  }
};
int t() { return A().f(); }
} // namespace const_this_in_result
namespace this_of_class_in_lambda {
struct A {
  int x = 3;
  int y = [this]() -> decltype(this->x) { return x + 1; }();
  int z = [this](auto a) -> decltype(this->x + a) { return x + a; }(2);
  static int s() {
    struct B {
      int k = 5;
      int g() {
        return [&](auto) -> decltype(this->k) { return k; }(0);
      }
    };
    return B().g();
  }
};
int t() { return A().y + A().z + A::s() - 14; }
} // namespace this_of_class_in_lambda
namespace captures_in_nested_results {
int t() {
  int x = 1;
  auto f = [&](auto y) { return [=](auto z) -> decltype((x)) { return x; }; };
  static_assert(__is_same(decltype(f(1)(2)), const int &));
  auto g = [&x](auto z) -> decltype((x)) { return x; };
  g(1) = 5;
  auto h = [](int a) -> decltype((a)) { return a; };
  static_assert(__is_same(decltype(h(1)), int &));
  return x - 5;
}
} // namespace captures_in_nested_results
namespace this_in_nested_results {
struct A {
  int x = 2;
  template <class T> int f(T t) {
    auto o = [this, t](auto u) -> decltype(this->x + t + u) {
      auto i = [&](auto w) -> decltype(this->x + w) { return this->x + w; };
      return i(t) + u;
    };
    return o(3);
  }
};
int t() { return A().f(4) - 9; }
} // namespace this_in_nested_results
namespace friend_defined_in_the_namespace {
template <class T> struct A {
  template <class U> friend int f(A, U);
  template <class... U> friend auto g(A a, U... u) { return f(a, u...); }
};
int n = f(A<int>(), 'a'), m = g(A<int>(), 1);
template <class U> int f(A<int>, U u) { return u + sizeof(U); }
int t() { return n * 10 + m == 985 ? 0 : 1; }
} // namespace friend_defined_in_the_namespace
namespace function_defined_by_a_friend {
int f(int, int = 3);
template <class T> struct A {
  friend int f(int x, int y) {
    static int c = 0;
    return x * 100 + y * 10 + sizeof(T) + c++;
  }
};
int n = f(1);
template struct A<char>;
int t() { return n * 1000 + f(2) == 131232 ? 0 : 1; }
} // namespace function_defined_by_a_friend
namespace template_defined_by_a_friend {
template <class T> int f(T, int = 2);
int n = f(1);
template <class T> struct A {
  template <class U> friend int f(U u, int k) { return u * 10 + k; }
};
template struct A<int>;
int t() { return n * 100 + f(3) == 1232 ? 0 : 1; }
} // namespace template_defined_by_a_friend
namespace friend_of_no_instance {
int f(int);
template <class T> struct A {
  friend int f(int x) { return x + sizeof(T); }
};
int f(int x) { return x; }
int t() { return f(0); }
} // namespace friend_of_no_instance
namespace friend_declared_again {
template <int N> struct A {
  template <class T> friend int f(A, T t) { return t + N; }
};
template struct A<3>;
template <class T> int f(A<3>, T);
int t() { return f(A<3>(), 1) - 4; }
} // namespace friend_declared_again
namespace scope_of_a_friend {
struct O {
  template <class T> struct A {
    template <class U> friend int f(A, U u) { return P{u}.i; }
  };
  template <class T> struct B {
    template <class U> friend int f(A<T>, U);
  };

private:
  struct P {
    int i;
  };
};
template struct O::B<int>;
int t() { return f(O::A<int>(), 5) + f(O::A<char>(), 4) - 9; }
} // namespace scope_of_a_friend
namespace friend_defined_by_another {
template <int N> struct A {
  template <class... T> friend constexpr int f(A, T...);
};
int n = f(A<1>(), 1, 'a');
template <int N> struct B {
  template <class... T> friend constexpr int f(A<N> a, T... t) { return N + sizeof(a) + (0 + ... + sizeof(t)); }
};
template struct B<1>;
int t() {
  static_assert(f(A<1>(), 1, 'a') == 7);
  return n - 7;
}
} // namespace friend_defined_by_another
namespace captures_in_a_clause {
struct H {
  int n = 5;
  int g(int i) { return n + i; }
  int f() {
    int x = 3;
    auto l = [this, x](auto v)
      requires requires {
        g(v + x);
        requires __is_same(decltype((x)), const int &);
      }
    { return g(v + x); };
    return l(1);
  }
};
int t() { return H().f() - 9; }
} // namespace captures_in_a_clause
namespace friend_that_is_matched {
template <class, class = void> struct has {
  static const int value = 0;
};
template <class T> struct has<T, typename T::type> {
  static const int value = 1;
};
class Child {
  friend struct has<Child>;
  typedef void type;
};
class Other {
  typedef void type;
};
int t() { return has<Child>::value != 1 || has<Other>::value; }
} // namespace friend_that_is_matched
namespace bounds_of_parameters {
int count;
int g(int n) { return ++count, n; }
int f(int n, int a[n]) { return a[n - 1]; }
struct A {
  int i = 2;
  int f() {
    int x[3] = {1, 2, 3};
    auto l = [&](int[i]) { return i; };
    auto m = [](int n, int a[g(n)]) { return a[n]; };
    return l(x) * 10 + m(1, x);
  }
};
template <class T> int h(int n, T a[n]) { return 0; }
template <class T> int h(int, const T *) { return 1; }
int t() {
  int x[3] = {1, 2, 3};
  return f(3, x) * 1000 + A().f() * 10 + count + h(3, x) - 3222;
}
} // namespace bounds_of_parameters
namespace std {
template <class T> struct initializer_list {
  const T *a;
  decltype(sizeof(0)) n;
};
template <> struct initializer_list<char> {
  int size() { return 0; }
};
} // namespace std
namespace aggregate_initializer_list {
struct S {
  int i;
  constexpr S(const char *p) : i(p[0]) {}
};
struct V {
  int k;
  constexpr V(std::initializer_list<S> l) : k(l.a[0].i + l.n) {}
};
struct Y {
  V v;
};
struct X {
  Y y{{"a"}};
} x;
int size(std::initializer_list<char> l) { return l.size(); }
std::initializer_list<int> list = {.a = nullptr, .n = 3};
int t() { return x.y.v.k - 98 + size({}) + list.n - 3; }
} // namespace aggregate_initializer_list
// Their first mention is in tokens that are read twice, or in the parameters of a function.
namespace classes_only_named {
struct Known {};
int first(int a) {
  (void)(struct Cast *)0;
  int b = 2, c = 3;
  struct Cast *p = 0;
  int f(struct Param *);
  int d = 4, size = sizeof(struct Size *);
  struct Param *q = 0;
  struct Size *r = 0;
  return a + 10 * b + 100 * c + 1000 * d + size - 8 + !!p + !!q + !!r - 4321;
}
template <class T> int second(T a) {
  int f(struct Param *);
  (void)(struct Cast *)0;
  int b = 2;
  struct Param *q = 0;
  struct Cast *p = 0;
  return a + 10 * b + !!p + !!q - 21;
}
auto result() -> struct Known {
  return {};
} int t() {
  delete new struct Known {};
  result();
  return first(1) + second(1);
}
} // namespace classes_only_named
namespace members_with_open_types {
template <class... T> struct tuple {
  static const int value = sizeof...(T);
};
template <template <class...> class I, class T> struct Z;
template <template <class...> class I, class... T> struct Z<I, tuple<T...>> {
  using type = I<T...>;
};
template <template <class...> class I, class... T> struct A {
  tuple<T...> a;
  static tuple<T...> b;
  using type = typename Z<I, decltype(a)>::type;
  using other = typename Z<I, decltype(b)>::type;
  type f() { return {}; }
  other g() { return {}; }
};
// Nothing uses it.
template <class T, class... U> A<tuple, T, U...> f(T &&, U &&...) { return {}; }
int t() { return A<tuple, int, char>().f().value - 2; }
} // namespace members_with_open_types
namespace inherited_default_constructor {
struct A {
  int i;
};
struct B : A {
  using A::A;
  constexpr B(int) : A{1} {}
};
static_assert(__is_trivially_constructible(B) && B().i == 0 && B(2).i == 1);
struct C {
  int i;
  C(int n = 4) : i(n) {}
};
struct D : C {
  using C::C;
  D(int, int) : C(7) {}
  int j = 1;
};
int t() {
  D d, e(5);
  return d.i * 100 + e.i * 10 + d.j - 451;
}
} // namespace inherited_default_constructor
namespace alignment_of_typedefs {
typedef int T __attribute__((aligned(64)));
typedef int T;
typedef int U __attribute__((aligned(16)));
typedef int U __attribute__((aligned(2)));
int t() {
  typedef int V __attribute__((aligned(32)));
  typedef int V;
  return alignof(T) + alignof(U) + alignof(V) - 112;
}
} // namespace alignment_of_typedefs
namespace reference_arguments {
struct X {
  int i;
} x{5};
struct Y {
} y;
int h(X &) { return 1; }
int h(const X &x) { return 2 + x.i; }
template <const X &v> int g() {
  static_assert(__is_same(decltype((v)), const X &));
  return h(v);
}
template <decltype(auto) v> int f() { return __is_same(decltype(v), Y &) ? 1 : __is_same(decltype(v), Y) ? 2 : 3; }
template int f<(y)>();
template int f<Y{}>();
template <> int f<(x)>() { return 4; }
int t() { return g<x>() * 1000 + f<(y)>() * 100 + f<Y{}>() * 10 + f<(x)>() - 7124; }
} // namespace reference_arguments
namespace decltype_of_captures {
int t() {
  int y = 1;
  const int c = 2;
  int &r = y;
  [&y, &c] {
    decltype(auto) b = y;
    b = 5;
    decltype(auto) d = c;
    static_assert(__is_same(decltype(d), const int));
  }();
  [&r] {
    decltype(auto) b = r;
    b += 2;
  }();
  [&z = y] {
    decltype(auto) b = z;
    b += 4;
  }();
  [=]() mutable {
    decltype(auto) b = r;
    decltype(auto) e = (y);
    static_assert(__is_same(decltype(e), int &));
  }();
  return y - 7;
}
} // namespace decltype_of_captures
namespace results_of_captures {
template <class T> int f(T y) {
  [&](auto) {
    decltype(auto) b = y;
    b = 9;
  }(0);
  return y;
}
struct P {
  int a, b;
};
int t() {
  P p{1, 2};
  auto &[c, d] = p;
  [&] {
    decltype(auto) z = d;
    z = 5;
  }();
  int i = 4;
  auto l = [&i]() -> decltype(auto) { return i; };
  static_assert(__is_same(decltype(l()), int));
  auto m = [&i]() -> decltype(auto) { return (i); };
  m() = 6;
  return f(3) * 100 + p.b * 10 + i - 326;
}
} // namespace results_of_captures
namespace designators_without_braces {
struct S {
  int a;
  int b[2];
  int c;
};
struct I {
  int a, c;
};
struct T {
  I i;
  int c;
};
struct U {
  struct {
    int a;
    struct {
      int b, c;
    };
  };
  int d;
};
int t() {
  S s = {1, 2, .c = 5}, r = {.b = 3, 4, .a = 6};
  T t = {1, .c = 5};
  U u = {.b = 5, 6, 7};
  return s.b[0] * 100 + s.b[1] * 10 + s.c - 205 + r.b[1] * 10 + r.a - 46 + t.i.c * 10 + t.c - 5 + u.b * 100 + u.c * 10 +
         u.d - 567;
}
} // namespace designators_without_braces
namespace designators_of_members {
struct P {
  int x, y;
};
struct S {
  P p, q;
  int r;
};
int t() {
  S s = {.q.y = 1, .p.x = 2, .q.x = 3, .r = 4};
  S t = {.p = {1, 2}, .p.y = 5, 6};
  return s.p.x * 1000 + s.q.x * 100 + s.q.y * 10 + s.r - 2314 + t.p.x * 100 + t.p.y * 10 + t.q.x - 156;
}
} // namespace designators_of_members
namespace designators_of_elements {
struct D {
  int i = 3;
  ~D() {}
};
enum K { A, B, C, N };
constexpr const char *names[N] = {[A] = "a", [C] = "ccc", [B] = "bb"};
static_assert(names[1][1] == 'b' && names[2][2] == 'c');
template <class T, int N> int f(T x) {
  T a[] = {[1] = x, x + 1, [0] = 9, [N... N + 2] = 5, [N + 1] = 1};
  return a[0] * 1000 + a[2] * 100 + a[N] * 10 + a[N + 1] + sizeof(a) / sizeof(T);
}
int t() {
  D d[4] = {[2] = {5}};
  return d[0].i * 1000 + d[1].i * 100 + d[2].i * 10 + d[3].i - 3353 + f<int, 4>(2) - 9358;
}
} // namespace designators_of_elements
namespace order_of_designators {
int n;
int g(int i) {
  n = n * 10 + i;
  return i;
}
struct A {
  int v;
  A(int v) : v(v) {}
  A(const A &) = delete;
};
struct S {
  int a, b, c, d, e;
};
struct T {
  A a, b;
  int c = 7;
};
int f(S s) { return s.d * 1000 + s.e * 100 + s.b * 10 + s.c; }
int t() {
  S s = {.c = g(3), .a = g(1), .b = g(2)};
  T t = {.b{5}, .a = 6};
  return n - 123 + s.c - 3 + t.a.v * 100 + t.b.v * 10 + t.c - 657 + f({.d = 5, 6, .b = 2, 3}) - 5623 +
         f({b : 1, c : 2}) - 12;
}
} // namespace order_of_designators
namespace forms_of_auto {
struct S {
  int a;
  const int b = 1;
  int f() { return 1; }
  int g() const { return 1; }
};
template <auto v> struct Y {
  static const int n = 0;
};
template <const auto *p> struct Y<p> {
  static const int n = 1;
};
template <auto (*p)()> struct Y<p> {
  static const int n = 2;
};
template <auto S::*p> struct Y<p> {
  static const int n = 3;
};
template <auto (S::*p)()> struct Y<p> {
  static const int n = 4;
};
template <auto *const *p> struct Y<p> {
  static const int n = 5;
};
template <auto v> int z = 0;
template <auto *p> int z<p> = 1;
const int i = 1;
int k, *pk;
int g() { return 1; }
int gn() noexcept { return 1; }
int h(int) { return 1; }
int t() {
  static_assert(Y<nullptr>::n == 0 && Y<&i>::n == 1 && Y<&k>::n == 1 && Y<g>::n == 2 && Y<gn>::n == 2 && Y<h>::n == 0 &&
                Y<&S::b>::n == 3 && Y<&S::f>::n == 4 && Y<&S::g>::n == 3 && Y<&pk>::n == 5 && Y<3>::n == 0);
  return z<3> + z<&k> - 1;
}
} // namespace forms_of_auto
namespace types_of_values {
template <class... T> struct L;
template <auto... V> struct TT {
  using t = void;
};
template <class T, class... Ms, Ms T::*...P> struct TT<P...> {
  using t = L<T, Ms...>;
};
template <auto *...p> struct TT<p...> {
  using t = L<int>;
};
template <auto v> struct M;
template <class T, auto T::*p> struct M<p> {
  using t = T;
};
template <class T, auto (T::*p)()> struct M<p> {
  using t = T *;
};
struct X {
  int x;
  double y;
  int f();
};
int k;
template <class... T, T... v> int f(TT<v...>) { return (sizeof(T) + ...) * 10 + (v + ...); }
int t() {
  static_assert(__is_same(TT<&X::x, &X::y>::t, L<X, int, double>) && __is_same(TT<1, 2>::t, void) &&
                __is_same(TT<&k>::t, L<int>) && __is_same(M<&X::x>::t, X) && __is_same(M<&X::f>::t, X *));
  return f(TT<1, 'b'>()) - 149;
}
} // namespace types_of_values
namespace types_of_bounds {
template <class T, T n> int g(int (&)[n], T) { return sizeof(T); }
template <class T, T n, T m> int h(int (&)[n], T, char (&)[m]) { return sizeof(T); }
int t() {
  int a[3];
  char c[5];
  return g(a, 'a') + g(a, 1) + h(a, short(1), c) - 7;
}
} // namespace types_of_bounds
namespace auto_in_function_types {
int f(auto fp()->auto) { return fp(); }
template <class T> struct A {
  static int f(auto (&fp)(T)->auto, T t) { return sizeof(fp(t)); }
};
int k(auto (*...fp)()->auto) { return (fp() + ...); }
auto l = [](auto (*fp)()->auto) -> auto { return fp(); };
char c(int) { return 1; }
int one() { return 1; }
long two() { return 2; }
int t() { return f(one) + A<int>::f(c, 1) + k(one, two) + l(two) - 7; }
} // namespace auto_in_function_types
namespace conditional_conversions {
struct F {
  template <class T> operator T *() const { return nullptr; }
};
struct G {
  operator int *() const { return nullptr; }
};
int t() {
  auto p = true ? F() : G();
  static_assert(__is_same(decltype(p), int *));
  return (true ? [](auto x) noexcept { return x; } : [](int) { return 2; })(3) +
         (false ? [](auto x) { return x; } : [](int) { return 2; })(3) - 5 + (p != nullptr);
}
} // namespace conditional_conversions
// The object is evaluated, although no function gets it.
namespace objects_of_static_operators {
struct S {
  static int operator[](int i) { return i; }
  static int operator()(int i) { return i; }
};
int num_calls;
template <class T> T &counted(T &x) { return ++num_calls, x; }
int t() {
  S s;
  return counted(s)[1] + counted(s)(2) + num_calls != 5;
}
} // namespace objects_of_static_operators
namespace types_with_attributes {
typedef int Vector __attribute__((vector_size(16)));
typedef double Array[4][4] __attribute__((aligned(32)));
int t() { return !__is_aggregate(Vector) + (__alignof__(Array) != 32) + (__alignof__(const Array) != 32); }
} // namespace types_with_attributes
// operator delete of a class hides the global one, whichever operator new is called.
namespace deletes_for_constructors {
struct Tag {};
int called;
struct None {
  None() { throw 1; }
};
struct Plain : None {
  void operator delete(void *) { called = 1; }
};
struct Placement : None {
  void operator delete(void *, Tag) { called = 2; }
};
struct New : None {
  void *operator new(__SIZE_TYPE__ n, Tag) { return ::operator new(n); }
};
struct Default : None {
  void *operator new(__SIZE_TYPE__ n, double = 0) { return ::operator new(n); }
  void operator delete(void *, double) { called = 3; }
  void operator delete(void *) { called = 4; }
};
template <class T> int test() {
  called = 0;
  try {
    new (Tag{}) T;
  } catch (int) {
  }
  return called;
}
} // namespace deletes_for_constructors
void *operator new(__SIZE_TYPE__ n, deletes_for_constructors::Tag) { return ::operator new(n); }
void operator delete(void *, deletes_for_constructors::Tag) { deletes_for_constructors::called = 5; }
namespace deletes_for_constructors {
int t() {
  int fails = (test<None>() != 5) + (test<Plain>() != 0) + (test<Placement>() != 2) + (test<New>() != 5);
  try {
    new Default;
  } catch (int) {
  }
  return fails + (called != 3);
}
} // namespace deletes_for_constructors
namespace cookies {
void *allocated;
struct Sized {
  void *operator new[](__SIZE_TYPE__ n) { return allocated = ::operator new(n); }
  void operator delete[](void *, __SIZE_TYPE__) {}
};
struct Both : Sized {
  void operator delete[](void *) {}
  void operator delete[](void *, __SIZE_TYPE__) {}
};
template <class T> bool hasCookie() {
  void *p = new T[3];
  return p != allocated;
}
int t() { return !hasCookie<Sized>() + hasCookie<Both>(); }
} // namespace cookies
namespace typeid_of_null {
struct S {
  virtual ~S();
};
int t() {
  int n = 0;
  try {
    typeid(++n, *(S *)nullptr).name();
  } catch (std::bad_typeid &) {
    return n != 1;
  }
  return 1;
}
} // namespace typeid_of_null
namespace traits_of_unions_and_assignments {
union U {};
struct S {
  S &operator=(const S &) noexcept { return *this; }
};
struct T {
  T &operator=(const T &) { return *this; }
};
int t() { return __is_base_of(U, U) + !__has_nothrow_assign(S) + __has_nothrow_assign(T); }
} // namespace traits_of_unions_and_assignments
namespace overloaded_template_ids {
template <class T> int g(void (*)(T)) { return sizeof(T); }
template <class> auto id(int) {}
template <class> auto id(char) { return 0; }
struct S {
  template <class T> static void id(T) {}
  template <class T> static int id(T, T) { return 0; }
};
template <class T> int h(void (*)(T), T) { return sizeof(T); }
template <class T, class U> void open(T, U) {}
template <class T, class U> void open(U) {}
int t() { return g(id<int>) - 4 + g(S::id<char>) - 1 + g(&S::id<int>) - 4 + h(open<int>, 'a') - 1; }
} // namespace overloaded_template_ids
namespace members_as_patterns {
struct A {
  template <class T> class B {};
};
template <template <class> class TT, class T> struct X {
  static const int n = 0;
};
template <class T> struct X<T::template B, T> {
  static const int n = 1;
};
int t() { return X<A::B, A>::n - 1 + X<A::B, int>::n; }
} // namespace members_as_patterns
namespace specialized_friends {
class A {
  template <class T> friend int f(A, T v) { return v; }
};
template <> int f(A, int v) { return v + 1; }
int t() { return f(A(), 1) - 2 + f(A(), 'a') - 'a'; }
} // namespace specialized_friends
namespace behind_override {
struct A {
  virtual int f() { return 1; }
  virtual ~A() {}
};
struct B : A {
  int f() override __attribute__((noinline));
  ~B() override __attribute__((noinline)) {}
};
int B::f() { return 2; }
struct C final : B {
  int f() final __attribute__((noinline, cold)) { return 3; }
};
typedef int V __attribute__((vector_size(16)));
struct S {
  V v;
};
int &&r = S{{1, 2, 3, 4}}.v[1];
int t() {
  C c;
  B b;
  A &x = c, &y = b;
  return x.f() * 10 + y.f() - 32 + r - 2;
}
} // namespace behind_override
namespace defaults_in_blocks {
int g(int a, int b = 3) { return a * 10 + b; }
double g(double a, int b) { return a + b; }
int first() {
  int k(int, int = 8);
  return k(1);
}
int k(int a, int b = 1) { return a * 10 + b; }
template <class T> int f(T) {
  int g(T a, T b = sizeof(T));
  {
    int g(T a, T b = 5);
    if (g(1) != 15)
      return 1;
  }
  return g(1) - 14;
}
int t2(int (*p)(int, int)) { return p(1, 2); }
int h() { return g(1); }
int (*at())(int, int) { return &g; }
int t() {
  int s = g(1);
  int g(int, int = 7);
  double g(double, int = 5);
  s = s * 100 + g(1);
  {
    int g(int, int = 6);
    s = s * 100 + g(1);
    int g(int = 2, int);
    s += g();
  }
  auto l = [] { return g(2) + (int)g(2.0); };
  return s - 131742 + l() - 34 + f(1) + h() - 13 + first() - 18 + k(1) - 11 + t2(&g) - 12 +
         (static_cast<int (*)(int, int)>(&g) == at()) - 1;
}
} // namespace defaults_in_blocks
namespace constexpr_dynamic_classes {
struct B {
  int i = 3;
  constexpr virtual int f() const { return 1; }
};
struct A {
  constexpr virtual int g() const { return 5; }
};
struct C : A, B {
  int j = 4;
  constexpr int f() const override { return i + j; }
  constexpr int g() const override { return 6; }
};
constexpr int h() {
  constexpr C c;
  constexpr C d[2];
  const B &b = c;
  const A &a = d[1];
  return b.f() * 10 + a.g();
}
static_assert(h() == 76);
int t() { return h() - 76; }
} // namespace constexpr_dynamic_classes
namespace references_as_defaults {
template <class T> struct I {
  typedef T type;
};
constexpr int zero = 0, other = 0;
template <class T, typename I<T>::type = zero> struct A {};
template <class T> struct S {
  static const int n = 0;
};
template <class T> struct S<A<const T &>> {
  static const int n = 1;
};
template <class T> int f(A<const T &>) { return 1; }
int f(...) { return 2; }
int t() {
  return S<A<const int &>>::n - 1 + S<A<const int &, other>>::n + S<A<int, 0>>::n + f(A<const int &>()) * 10 +
         f(A<const int &, other>()) - 12;
}
} // namespace references_as_defaults
namespace bases_of_incomplete_types {
template <class T> struct X {
  T a;
  X();
};
template <class T> struct Y : X<T> {};
extern const Y<int> y;
static_assert(__is_same(decltype(X{y}), X<int>));
extern const Y<char> z;
static_assert(__is_same(decltype(X(z)), X<char>));
int t() { return 0; }
} // namespace bases_of_incomplete_types
namespace layout_compatible {
struct A {
  int a;
  char b;
};
struct B {
  const int c;
  volatile char d;
};
struct E {};
struct I : A {};
struct M : E {
  const int a;
  volatile char b;
};
struct N : E, I {};
union G {
  int a;
  long b;
  unsigned char c;
  int d;
};
union H {
  unsigned char a;
  int b, c;
  long d;
};
union J {
  int a, b;
  long c, d;
  unsigned char e;
};
struct K {
  int a;
  alignas(8) char b;
};
struct L {
  int a;
  char b;
  int c;
};
struct E2 {};
struct NU {
  [[no_unique_address]] E e;
  int a;
};
struct NV {
  E e;
  int a;
};
struct NW {
  [[no_unique_address]] E e;
  int a;
};
int t() {
  static_assert(__is_layout_compatible(A, B) && __is_layout_compatible(I, const A) && __is_layout_compatible(A, M) &&
                __is_layout_compatible(N, B) && __is_layout_compatible(G, H) && !__is_layout_compatible(G, J) &&
                !__is_layout_compatible(A, L) && !__is_layout_compatible(A, K) && __is_layout_compatible(E, E2) &&
                !__is_layout_compatible(NU, NV) && !__is_layout_compatible(NU, NW));
  return 0;
}
} // namespace layout_compatible
namespace string_operators {
template <bool, class T = void> struct E {};
template <class T> struct E<true, T> {
  typedef T type;
};
template <class C, C... S> typename E<sizeof...(S) == 6, int>::type operator""_s() { return 5; }
template <class C, C... S> typename E<sizeof...(S) == 3, int>::type operator""_s() { return 3; }
template <class C, C... S> int operator""_n() { return sizeof...(S); }
template <class C, C... S>
  requires(sizeof...(S) == 5)
int operator""_n() {
  return 50;
}
template <class C, C... S> int operator""_p() { return sizeof(C) * 10 + sizeof...(S); }
template <char... S> int operator""_p() { return sizeof...(S); }
int t() { return "hello!"_s - 5 + u8"hi!"_s - 3 + "hello"_n - 50 + "hi"_n - 2 + L"abc"_p - 43 + 1234_p - 4; }
} // namespace string_operators
namespace const_auto_parameters {
int i = 3;
int o(int &) { return 1; }
int o(const int &) { return 2; }
template <const auto &r> int g() { return o(r); }
template <const auto *p> int h() { return o(*p); }
template <const auto *p> struct S {
  static int f() { return o(*p); }
};
int t() { return g<i>() * 100 + h<&i>() * 10 + S<&i>::f() - 222; }
} // namespace const_auto_parameters
namespace functions_for_const_auto {
void f() {}
template <void (&)()> struct X {};
template <const auto &r> int g(X<r>) {
  r();
  return 0;
}
int t() { return g(X<f>()); }
} // namespace functions_for_const_auto
// Private names in constraints and default arguments of templates have the access of the class that declares them.
namespace access_in_templates {
template <class T, class U>
concept AreObjects = sizeof(T) > 0 && sizeof(U) > 0;
template <class V> class View {
public:
  struct Iterator {
    int i;
  };
  class Sentinel {
    using Base = V;
    int end = 3;
    template <class I>
      requires AreObjects<Base, I>
    friend bool operator==(const I &x, const Sentinel &y) {
      return x.i == y.end;
    }
  };
};
class Variant {
  template <class T> static constexpr bool is_accepted = sizeof(T) == sizeof(int);
  template <bool, class T> struct If {
    using type = T;
  };

public:
  int i;
  template <class T, class = typename If<is_accepted<T>, T>::type> Variant(T x) : i(x) {}
};
struct Derived : Variant {
  using Variant::Variant;
};
class Base {
protected:
  template <class T> static constexpr bool has_value = sizeof(T) == 1;
};
template <bool B> struct Constant {
  static constexpr bool value = B;
};
// Nothing completes Traits<char>.
template <class T> struct Traits : Base {
  template <class U> static Constant<has_value<T>> get() { return {}; }
};
int t() {
  return !(View<int>::Iterator{3} == View<int>::Sentinel()) + (Derived(4).i != 4) + !Traits<char>::get<int>().value;
}
} // namespace access_in_templates
// Instances for types of a function.
namespace names_of_local_instances {
template <class T> struct Queue {
  T c = 5;
  using type = T;
  Queue() {}
  Queue(int, int) : c(7) {}
  template <class V> int visit(V v) { return v(c); }
};
template <class T> struct Traits : Queue<T> {};
template <class T> struct Aligned {
  using Word = unsigned;
  template <class U> struct Bytes {
    static constexpr int bytes = 4 * sizeof(U);
  };
  using Ref = Bytes<Word>;
  alignas(Ref::bytes) Word word;
};
struct Int {
  int i;
  Int(int i) : i(i) {}
};
int t() {
  struct X : Int {
    using Int::Int;
  };
  using A = int;
  struct Y : Queue<X> {
    using Queue<X>::visit;
  };
  struct Z : access_in_templates::Derived, Queue<A> {
    using Queue::Queue;
    Z() : Derived(1), Queue(1, 2) {}
  };
  using T = Traits<X>::type;
  T x = 3;
  return (Y().visit([](X x) { return x.i; }) != 5) + (Z().c != 7) + (x.i != 3) + (alignof(Aligned<char>) != 16);
}
} // namespace names_of_local_instances
// The class is complete before a static member gets its value.
namespace values_of_static_members {
template <int N> struct Int {
  static constexpr int value = N;
};
template <class T> struct Time {
  static constexpr int digits() { return sizeof(typename Time::Rest) / sizeof(T); }
  static constexpr int width = digits();
  struct Rest {
    T values[3];
  };
  using Precision = Int<width>;
  Precision precision;
};
constexpr int width = Time<int>::width;
int t() { return width + Time<int>::Precision::value - 6; }
} // namespace values_of_static_members
namespace static_members_in_generic_lambdas {
struct A {
  int m = 7;
  int f(int) { return m; }
  static int f(double) { return 1; }
  template <class T> static int f(T *) { return 2; }
  static int f(int, int) { return 3; }
  int g() {
    const int c = 1;
    int v = 2;
    auto a = [&](auto) { return f(2.4); };
    auto b = [&](auto) { return f(1); };
    auto d = [&](auto x) { return f(x); };
    auto e = [&](auto) { return f((int *)0); };
    auto h = [&](auto) { return A::f(1, c); };
    auto i = [&](auto, double y) { return f(y); };
    auto j = [&](auto) { return f(double(v)); };
    return a(0) * 100000 + b(0) * 10000 + d(1.0) * 1000 + e(0) * 100 + h(0) * 10 + i(0, 1.0) + j(0) +
           (sizeof(a) == 1) * 1000000 + (sizeof(b) == 8) * 2000000 + (sizeof(d) == 8) * 4000000 +
           (sizeof(e) == 1) * 8000000;
  }
};
int t() { return A().g() - 15171232; }
} // namespace static_members_in_generic_lambdas
namespace static_members_for_open_types {
template <class T> struct A {
  int m = 7;
  int f(int) { return m; }
  static int f(T *) { return 1; }
  int g(T *p) {
    auto a = [=](auto) { return f(p); };
    auto b = [=](auto) { return f(nullptr) + f(0); };
    auto c = [&](auto) { return [&](auto) { return f(p); }(1); };
    return a(0) + b(0) * 10 + (sizeof(a) == 8) * 100 + (sizeof(b) == 8) * 200 + c(1) * 1000 + (sizeof(c) == 8) * 2000;
  }
};
int t() { return A<char>().g(0) - 3381; }
} // namespace static_members_for_open_types
namespace functions_by_typeof {
int f(int);
extern __typeof(f) f;
__typeof((f)) g;
int f(int x) { return x; }
int g(int x) { return x + 1; }
typedef int F();
volatile F h;
int h();
int h() { return 2; }
struct S {
  static __typeof__(int(int)) s;
};
int S::s(int x) { return x; }
int t() { return f(1) + g(-3) + h() + S::s(-1); }
} // namespace functions_by_typeof
namespace destructors_by_typedefs {
int n;
class X {
public:
  typedef X classtype;
  ~X() { ++n; }
};
typedef X globaltype;
int t() {
  typedef X localtype;
  alignas(X) char b[8];
  X *p = (X *)b;
  p->~X();
  p->~localtype();
  p->~classtype();
  p->~globaltype();
  p->X::~X();
  p->X::~classtype();
  p->X::~localtype();
  p->globaltype::~globaltype();
  return n - 8;
}
} // namespace destructors_by_typedefs
namespace destructors_of_scalars {
struct C {
  typedef int I;
};
typedef int I1, I2;
int t() {
  int i;
  int *p = &i, *q = &i;
  p->C::I::~I();
  q->I1::~I2();
  return 0;
}
} // namespace destructors_of_scalars
namespace destructors_by_members_of_templates {
int n;
template <class T> struct V {
  typedef T value;
  typedef V self;
  ~V() { ++n; }
};
template <class T> void f(T *p) { p->~self(); }
template <class T> void g(V<T> *p) {
  p->~self();
  p->V<T>::~V();
  p->~V();
}
int t() {
  alignas(8) char b[8];
  auto *p = (V<int> *)b;
  f(p);
  g(p);
  return n - 4;
}
} // namespace destructors_by_members_of_templates
namespace destructors_by_dependent_scopes {
template <class T> void f(T *p) {
  typedef T U;
  p->~U();
  p->~T();
  p->U::~U();
  p->T::~T();
}
struct S {
  typedef int I;
  typedef S me;
};
template <class T> void g(int *p) { p->T::I::~I(); }
int t() {
  int i;
  S s;
  f(&i);
  f(&s);
  g<S>(&i);
  return 0;
}
} // namespace destructors_by_dependent_scopes
namespace destructors_by_prefix {
int n;
struct S {
  typedef int I;
  ~S() { ++n; }
};
struct A {
  typedef S I;
};
int t() {
  alignas(8) char b[8];
  S *p = (S *)b;
  p->A::I::~I();
  return n - 1;
}
} // namespace destructors_by_prefix
namespace destructors_of_objects_first {
int n;
struct I {
  ~I() { n += 10; }
};
struct X {
  typedef X I;
  typedef int J;
  ~X() { ++n; }
};
typedef X J;
int t() {
  X *p = (X *)new char[8];
  p->~I();
  p->~J();
  return n - 2;
}
} // namespace destructors_of_objects_first
namespace destructors_of_bases {
int n;
struct B {
  typedef B base;
  ~B() { ++n; }
};
struct D : B {
  ~D() { n += 10; }
};
int t() {
  D *p = (D *)new char[8];
  p->base::~base();
  p->B::~base();
  p->D::~D();
  p->destructors_of_bases::B::~B();
  p->destructors_of_bases::D::base::~base();
  return n - 15;
}
} // namespace destructors_of_bases
namespace conversions_defined_by_typename {
template <class T> struct A {
  typedef T *P;
  template <class U> struct R {
    typedef U V;
  };
  operator P() const;
  operator typename R<T>::V() const;
  template <class U> operator U &();
  T t;
};
template <class T> A<T>::operator typename A<T>::P() const { return nullptr; }
template <class T> A<T>::operator typename A<T>::template R<T>::V() const { return t; }
template <class T> template <class U> A<T>::operator U &() {
  static U u = 5;
  return u;
}
int t() {
  A<int> a{3};
  const A<int> c{4};
  int *p = c;
  long &l = a;
  return int(c) + l - 9 + (p != nullptr);
}
} // namespace conversions_defined_by_typename
namespace classes_in_linkage {
extern "C" struct Test0 {
  int x;
  int f() {
    int k = 3;
    return k + x;
  }
  struct In {
    int y;
  };
  static int s;
};
extern "C" struct Q {
  int q;
} qv, *qp;
int Test0::s = 4;
Q qv, *qp;
extern "C" int g(int a) {
  int b = a;
  struct L {
    int c;
  } l = {b};
  return l.c;
}
int t() {
  Test0 t{1};
  return t.f() + Test0::s - 8 + g(3) - 3;
}
} // namespace classes_in_linkage
namespace namespaces_in_linkage {
extern "C" namespace N {
  int i = 1;
  int j;
  struct S {
    int k;
  };
}
extern "C" inline namespace M {
  struct R {
    int k;
  } r;
}
int t() { return N::i + N::j + M::r.k - 1; }
} // namespace namespaces_in_linkage
namespace linkage_in_linkage {
extern "C" extern "C++" {
  int a;
  namespace {
  int b;
  }
}
extern "C" extern "C++" {
  extern "C" {
  int c = 2;
  int d;
  }
}
extern "C" {
extern "C++" int e;
}
int e = 4;
int t() { return a + b + c + d + e - 6; }
} // namespace linkage_in_linkage
namespace types_of_auto_in_front_of_star {
struct V {
  typedef int value_type;
};
int t() {
  auto vec = V{};
  int i = 3;
  decltype(vec)::value_type *p = &i;
  return *p - 3;
}
} // namespace types_of_auto_in_front_of_star
namespace types_of_auto_in_casts {
struct V {
  typedef int value_type;
};
int t() {
  auto vec = V{};
  double i = 3.5;
  return (decltype(vec)::value_type)i - 3;
}
} // namespace types_of_auto_in_casts
namespace types_of_auto_as_operands {
struct V {
  typedef int value_type;
};
int t() {
  auto vec = V{};
  return sizeof(decltype(vec)::value_type) - 4 + sizeof(decltype(vec)::value_type *) - 8;
}
} // namespace types_of_auto_as_operands
namespace types_of_auto_as_arguments {
struct V {
  typedef int value_type;
};
template <class T> struct S {
  T *p;
};
int t() {
  auto vec = V{};
  S<decltype(vec)::value_type *> s{};
  S<decltype(vec)::value_type &&> *r{};
  S<decltype(vec)::value_type *const> t{};
  S<decltype(vec)::value_type **> u{};
  return s.p || r || t.p || u.p;
}
} // namespace types_of_auto_as_arguments
namespace values_of_auto {
struct V {
  typedef int value_type;
  static const int n = 2;
};
template <int N> struct S {
  int a[N];
};
int t() {
  auto vec = V{};
  const int k = 3;
  S<decltype(vec)::n * k> s;
  S<decltype(vec)::n & k> r;
  int a = decltype(vec)::n * k;
  return sizeof(s) - 24 + sizeof(r) - 8 + a - 6;
}
} // namespace values_of_auto
namespace constructors_of_auto {
struct V {
  struct In {
    int k;
    In(int k = 1) : k(k) {}
    int g() { return k; }
    static int s() { return 2; }
  };
};
int t() {
  auto vec = V{};
  return decltype(vec)::In(3).g() + decltype(vec)::In{4}.g() + decltype(vec)::In::s() + decltype(vec)::In().g() - 10;
}
} // namespace constructors_of_auto
namespace types_of_variables_in_members {
struct V {
  typedef int value_type;
  typedef const int *iterator;
  int a[2] = {1, 2};
  iterator begin() const { return a; }
};
template <class T> struct Tr {
  typedef T value_type;
  typedef T *pointer;
};
template <class T> struct Tr<T *> : Tr<T> {};
struct M {
  V v;
  V get() { return v; }
  const V &cget() const { return v; }
  int f() {
    auto x = v;
    decltype(x)::value_type *p = x.a;
    auto y = get();
    decltype(y)::value_type *q = y.a;
    auto z = this->v.begin();
    Tr<decltype(z)>::pointer r = z;
    return *p + *q + *r - 3;
  }
  int g() const {
    const auto c = cget();
    const decltype(c)::value_type *p = c.a;
    auto *t = this;
    Tr<decltype(t->v)>::value_type::value_type &q = const_cast<int &>(t->v.a[1]);
    return *p + q - 3;
  }
  static int s() {
    auto x = V();
    decltype(x)::value_type *p = x.a;
    return *p - 1;
  }
};
int t() {
  M m;
  return m.f() + m.g() + m.s();
}
} // namespace types_of_variables_in_members
namespace types_of_variables_in_lambdas {
struct V {
  typedef int value_type;
  int a = 1;
};
int t() {
  auto x = V{};
  auto y = x, *z = &y;
  auto &w = *z;
  auto l = [&, k = x](V p, decltype(x) q) {
    decltype(y)::value_type *r = &y.a;
    decltype(p)::value_type *s = &p.a;
    auto u = q;
    decltype(u)::value_type *t = &u.a;
    auto in = [&] {
      auto v = p;
      decltype(v)::value_type *a = &v.a;
      return *a;
    };
    return *r + *s + *t + in() + k.a;
  };
  return l(x, y) - 5;
}
} // namespace types_of_variables_in_lambdas
namespace types_of_variables_in_conditions {
struct V {
  typedef int value_type;
  int a = 1;
  explicit operator bool() const { return true; }
};
V get() { return V(); }
int t() {
  int n = 0;
  if (auto x = get()) {
    decltype(x)::value_type *p = &x.a;
    n += *p;
  }
  for (auto x = get(); n < 3; ++n) {
    decltype(x)::value_type *p = &x.a;
    n += *p;
  }
  while (auto x = get()) {
    decltype(x)::value_type *p = &x.a;
    n += *p;
    break;
  }
  if (V x; true) {
    decltype(x)::value_type *p = &x.a;
    n += *p;
  }
  switch (auto x = get(); x.a) {
  case 1:
    decltype(x)::value_type *p = &x.a;
    n += *p;
  }
  return n - 6;
}
} // namespace types_of_variables_in_conditions
namespace constants_in_scopes {
template <int N> struct A {
  typedef int I;
  typedef int T[N];
  static const int v = N;
};
int t() {
  const int n = 3;
  constexpr auto m = n + 1;
  const auto k = m * 2;
  int i = 2;
  A<n>::I *p = &i;
  A<m>::I *q = &i;
  A<k>::T a, *b = &a;
  A<sizeof(i)>::I *r = &i;
  static const int s = 5;
  A<s>::I *t = &i;
  return *p + *q + *r + *t - 8 + sizeof(*b) - 32;
}
} // namespace constants_in_scopes
namespace addresses_in_scopes {
template <int *P> struct A {
  typedef int I;
  I *f() { return P; }
};
int t() {
  static int s = 4;
  int i = 2;
  A<&s>::I *p = &i;
  A<&s> a;
  return *p + *a.f() - 6;
}
} // namespace addresses_in_scopes
namespace local_types_in_scopes {
struct V {
  typedef int value_type;
};
template <class T> struct W {
  typedef typename T::value_type type;
  typedef T self;
};
int t() {
  struct L {
    typedef int value_type;
    int k = 3;
  };
  auto x = L{};
  int i = 2;
  W<L>::type j = 1;
  typedef V U;
  auto u = U{};
  decltype(u)::value_type *p = &i;
  using X = decltype(u);
  auto y = X{};
  W<decltype(y)>::type *q = &i;
  return *p + *q - 4 + j - 1 + x.k - 3;
}
} // namespace local_types_in_scopes
namespace variables_of_deduced_classes {
template <class T> struct S {
  typedef T type;
  S(T) {}
  T *p = nullptr;
};
int t() {
  S s(3);
  auto t = S(4L);
  S u = t;
  int i = 1;
  long l = 2;
  decltype(s)::type *p = &i;
  decltype(t)::type *q = &l;
  decltype(u)::type *r = &l;
  int a[] = {1, 2, 3};
  auto (*g)(int)->S<char> = nullptr;
  decltype(g(1))::type *c = nullptr;
  auto h = g;
  return *p + *q + *r - 5 + sizeof(a) - 12 + (c != nullptr) + (h != nullptr);
}
} // namespace variables_of_deduced_classes
namespace deduced_classes_in_scopes {
template <class T> struct S {
  typedef T type;
  S(T) {}
};
int t() {
  const S s = 3;
  const auto t = s;
  int i = 1;
  decltype(s)::type *p = &i;
  decltype(t)::type *q = &i;
  auto f = [](S<int> a, decltype(S(1L))::type b) {
    S c = b;
    decltype(c)::type *p = &b;
    return *p;
  };
  return *p + *q - 2 + f(1, 0);
}
} // namespace deduced_classes_in_scopes
namespace types_of_copies {
template <class T, class U> struct Same {
  static const int v = 1;
};
template <class T> struct Same<T, T> {
  static const int v = 2;
};
int t() {
  float x = 1, &r = x;
  int n = 0;
  [=, &n] {
    n += Same<decltype((x)), const float &>::v + 10 * Same<decltype(((r))), const float &>::v +
         100 * Same<decltype(x), float>::v;
  }();
  [=, &n]() mutable { n += Same<decltype((x)), float &>::v; }();
  [&] { n += Same<decltype((x)), float &>::v; }();
  [x, &n] {
    n += Same<decltype((x)), const float &>::v;
    [&] { n += Same<decltype((x)), const float &>::v; }();
  }();
  return n - 230;
}
} // namespace types_of_copies
namespace vector_variables_in_scopes {
template <class T> struct Size {
  static const int v = sizeof(T);
};
int t() {
  __attribute__((vector_size(16))) int a = {};
  int b __attribute__((vector_size(32))) = {};
  auto c = a;
  [[maybe_unused]] auto d = b;
  const auto e = a[0];
  return Size<decltype(a)>::v + Size<decltype(b)>::v + Size<decltype(c)>::v + Size<decltype(d)>::v +
         Size<decltype(e)>::v - 100;
}
} // namespace vector_variables_in_scopes
namespace types_of_parameters_in_scopes {
template <class T> struct Size {
  static const int v = sizeof(T);
};
int f(int (&a)[3], int b[3], int c(), const int d) {
  return Size<decltype(a)>::v + Size<decltype(b)>::v + Size<decltype(c)>::v + Size<decltype(*a)>::v +
         Size<decltype((d))>::v;
}
int g() { return 0; }
int t() {
  int a[3];
  return f(a, a, g, 1) - 36;
}
} // namespace types_of_parameters_in_scopes
namespace declared_types_in_lambdas {
template <class T, class U> struct Same {
  static const int v = 1;
};
template <class T> struct Same<T, T> {
  static const int v = 2;
};
struct V {
  typedef int T;
  int begin() { return 0; }
};
int t() {
  V v;
  auto w = v;
  int n = [&] { return Same<decltype(w.begin()), int>::v; }() + [=] {
    decltype(w)::T *p = nullptr;
    return p == nullptr;
  }();
  return n - 3;
}
} // namespace declared_types_in_lambdas
namespace types_of_captures {
template <class T, class U> struct Same {
  static const int v = 1;
};
template <class T> struct Same<T, T> {
  static const int v = 2;
};
int t() {
  int i = 1;
  auto f = [i](int k, decltype((i)) j) { return Same<decltype((k)), int &>::v + Same<decltype((j)), int &>::v; };
  auto g = [k = i]() mutable { return Same<decltype((k)), int &>::v; };
  auto h = [k = i] { return Same<decltype((k)), const int &>::v; };
  static int s = 1;
  constexpr int c = 2;
  auto m = [=] { return Same<decltype((s)), int &>::v + Same<decltype((c)), const int &>::v; };
  return f(1, i) + g() + h() + m() - 12;
}
} // namespace types_of_captures
namespace members_in_const_functions {
template <class T, class U> struct Same {
  static const int v = 1;
};
template <class T> struct Same<T, T> {
  static const int v = 2;
};
struct B {
  int y;
};
struct S : B {
  int x;
  int f() const {
    return Same<decltype((x)), const int &>::v + Same<decltype((this->x)), const int &>::v +
           Same<decltype((y)), const int &>::v + Same<decltype(x), int>::v;
  }
  int g() volatile { return Same<decltype((x)), volatile int &>::v; }
  int h() { return Same<decltype((x)), int &>::v + Same<decltype((y)), int &>::v; }
  int i() const {
    return
        [this] { return Same<decltype((x)), const int &>::v; }() + [&] { return Same<decltype(&x), const int *>::v; }();
  }
  static int j() { return Same<decltype((x)), int &>::v; }
  int a[Same<decltype((x)), int &>::v];
};
int t() {
  S s{};
  return s.f() + s.g() + s.h() + s.i() + s.j() + sizeof(s.a) / 4 - 22;
}
} // namespace members_in_const_functions
namespace members_in_lambdas {
template <class T, class U> struct Same {
  static const int v = 1;
};
template <class T> struct Same<T, T> {
  static const int v = 2;
};
struct S {
  int x;
  int f() {
    return [*this] { return Same<decltype((x)), const int &>::v; }() + [=] { return Same<decltype((x)), int &>::v; }() +
           [this] { return Same<decltype((this->x)), int &>::v; }() + [&] { return Same<decltype(x + 1L), long>::v; }();
  }
  int g() const {
    return Same<decltype((x)), const int &>::v + [=] { return Same<decltype((x)), const int &>::v; }();
  }
};
int t() {
  S s{1};
  return s.f() + s.g() - 12;
}
} // namespace members_in_lambdas
namespace conversions_to_spelled_vectors {
typedef short V __attribute__((vector_size(16)));
struct H {
  V v;
  operator __attribute__((vector_size(16))) short() { return v; }
};
int t() {
  H h{{1, 2, 3}};
  return sizeof(h.operator V()) - 16;
}
} // namespace conversions_to_spelled_vectors
namespace conversions_to_vectors_outside {
typedef short V __attribute__((vector_size(16)));
struct H {
  V v;
  operator __attribute__((vector_size(16))) short();
};
H::operator V() { return v; }
int t() {
  H h{{1, 2, 3}};
  V a = h;
  return a[1] - 2;
}
} // namespace conversions_to_vectors_outside
namespace conversions_to_vectors_in_templates {
typedef short V __attribute__((vector_size(16)));
template <class T> struct H {
  T v[8];
  operator __attribute__((vector_size(8 * sizeof(T)))) T() {
    V a = {v[0], v[1]};
    return (__attribute__((vector_size(8 * sizeof(T)))) T) a;
  }
};
int t() {
  H<short> h{{1, 2, 3}};
  V a = h;
  return a[1] - 2;
}
} // namespace conversions_to_vectors_in_templates
namespace vectors_from_lists_of_classes {
typedef int W __attribute__((vector_size(16)));
struct H {
  W w;
  operator W() const { return w; }
};
struct A {
  W w;
};
int t() {
  H h{{4, 5}};
  W d{h};
  W e = {h};
  A a{h};
  A b = {{h}};
  W c[] = {h, {1, 2}};
  W f{1, 2};
  return d[1] + e[1] + a.w[1] + b.w[1] + c[0][1] + c[1][1] + f[1] - 29;
}
} // namespace vectors_from_lists_of_classes
namespace vectors_behind_references {
int t() {
  __attribute__((vector_size(16))) short a = {1, 2}, *p = &a, &r = a;
  auto *q = new __attribute__((vector_size(16))) short;
  *q = *p;
  int n = (*q)[1] + r[1] + sizeof(r) - 20;
  delete q;
  return n;
}
} // namespace vectors_behind_references
namespace vectors_behind_member_pointers {
struct S {
  __attribute__((vector_size(16))) int m;
};
__attribute__((vector_size(16))) int S::*pm = &S::m;
int t() {
  S s = {{1, 2, 3}};
  return (s.*pm)[2] - 3;
}
} // namespace vectors_behind_member_pointers
namespace parameters_that_refer_to_vectors {
int f(__attribute__((vector_size(16))) int &r, __attribute__((vector_size(16))) const int &c,
      __attribute__((vector_size(16))) int &&x) {
  r[0] = 5;
  return c[1] + x[2];
}
int t() {
  __attribute__((vector_size(16))) int a = {1, 2, 3};
  return f(a, a, static_cast<__attribute__((vector_size(16))) int &&>(a)) + a[0] - 10;
}
} // namespace parameters_that_refer_to_vectors
namespace deduced_elements_of_vectors {
template <class T> int f(__attribute__((vector_size(16))) T &r) { return r[1] + sizeof(r) + sizeof(T); }
int t() {
  __attribute__((vector_size(16))) int a = {1, 2, 3};
  return f(a) - 22;
}
} // namespace deduced_elements_of_vectors
namespace vectors_of_dependent_elements {
typedef int V __attribute__((vector_size(16)));
struct S {
  V m;
};
template <class T> struct A {
  __attribute__((vector_size(16))) T S::*p;
  __attribute__((vector_size(16))) T &r;
};
int t() {
  S s = {{1, 2}};
  A<int> a = {&S::m, s.m};
  return (s.*a.p)[1] + a.r[0] - 3;
}
} // namespace vectors_of_dependent_elements
namespace attributes_on_functions_and_references {
template <class T, class U> constexpr bool same = __is_same(T, U);
using F = __attribute__((aligned(16))) int(int);
using R = int &__attribute__((may_alias));
int f(int x) { return x; }
int t() {
  static_assert(same<F, int(int)>);
  static_assert(same<R, int &>);
  F *p = f;
  int x = 2;
  R r = x;
  return p(r) + ((__attribute__((aligned(8))) int (&)(int))f)(1) - 3;
}
} // namespace attributes_on_functions_and_references
namespace aliases_of_vectors_in_templates {
typedef short V __attribute__((vector_size(16)));
template <class T> struct A {
  using R = __attribute__((vector_size(16))) T &;
  using F = __attribute__((vector_size(16))) T(T);
};
V f(short s) { return V{s, s}; }
int t() {
  V v = {1, 2};
  A<short>::R r = v;
  A<short>::F *p = f;
  return r[1] + p(3)[1] - 5;
}
} // namespace aliases_of_vectors_in_templates
namespace addresses_of_constrained_templates {
int v;
struct A {};
template <class U>
void g(U &)
  requires(sizeof(U) == 1)
{
  v = 10;
}
template <class U>
void g(U &)
  requires(sizeof(U) > 1)
{
  v = 20;
}
int t() {
  void (*p)(A &) = g;
  A a;
  p(a);
  return v - 10;
}
} // namespace addresses_of_constrained_templates
namespace constrained_templates_in_substitution {
struct A {};
template <class U>
int g(U &)
  requires(sizeof(U) > 1)
{
  return 1;
}
template <class T> auto f(int) -> decltype(static_cast<int (*)(T &)>(&g), 1) { return 5; }
template <class T> int f(long) { return 6; }
int t() { return f<A>(0) + f<int>(0) - 11; }
} // namespace constrained_templates_in_substitution
namespace addresses_of_constrained_members {
struct S {
  template <class U>
  int m(U)
    requires(sizeof(U) > 1)
  {
    return 1;
  }
  template <class U>
  int m(U)
    requires(sizeof(U) == 1)
  {
    return 2;
  }
};
int t() {
  int (S::*p)(char) = &S::m;
  int (S::*q)(int) = &S::m;
  S s;
  return (s.*p)('a') * 10 + (s.*q)(1) - 21;
}
} // namespace addresses_of_constrained_members
namespace conversions_of_constrained_lambdas {
template <class P>
concept C = requires(P p) { static_cast<int (*)(char)>(p); };
int t() {
  auto l = [](auto x)
    requires(sizeof(x) > 1)
  { return 1; };
  auto k = [](auto x)
    requires(sizeof(x) == 1)
  { return 1; };
  return C<decltype(l)> * 2 + C<decltype(k)> - 1;
}
} // namespace conversions_of_constrained_lambdas
namespace friends_of_instances_with_results {
template <class T> struct R {
  friend auto flag(R) noexcept;
};
template <class T> struct W {
  static constexpr int v = 1;
  friend auto flag(R<T>) noexcept { return 3; }
};
int t() {
  int x = W<int>::v;
  return flag(R<int>()) - 3;
}
} // namespace friends_of_instances_with_results
namespace friend_templates_of_instances {
template <class T> struct R {
  template <class U> friend auto flag(R, U);
};
template <class T> struct W {
  static constexpr int v = 1;
  template <class U> friend auto flag(R<T>, U) { return sizeof(U) + sizeof(T); }
};
int t() {
  int x = W<int>::v;
  int y = W<char>::v;
  return flag(R<int>(), 'a') * 10 + flag(R<char>(), 1) - 55;
}
} // namespace friend_templates_of_instances
namespace friends_in_requires {
template <class T> struct R {
  template <class> friend auto flag(R) noexcept;
};
template <class T> struct W {
  static constexpr int v = 1;
  template <class> friend auto flag(R<T>) noexcept {}
};
template <class T, int N> constexpr int f() {
  if constexpr (requires { flag<void>(R<T>()); })
    return 5;
  else
    return 1;
}
int t() {
  int x = W<int>::v;
  static_assert(f<int, 1>() == 5);
  static_assert(f<char, 1>() == 1);
  return 0;
}
} // namespace friends_in_requires
namespace friends_of_bases_of_scopes {
template <int N> struct Tag {
  friend constexpr auto flag(Tag);
};
template <int N, class T> struct Writer {
  friend constexpr auto flag(Tag<N>) { return sizeof(T); }
};
template <int N, class T> struct Store : Writer<N, T> {
  static constexpr int v = N;
};
int t() {
  constexpr int n = Store<7, short>::v;
  return n + flag(Tag<7>()) - 9;
}
} // namespace friends_of_bases_of_scopes
namespace friends_of_inner_classes {
template <int N> struct Tag {
  friend constexpr auto flag(Tag);
};
template <int N, class T> struct Outer {
  struct Inner {
    friend constexpr auto flag(Tag<N>) { return sizeof(T); }
    typedef int type;
  };
};
int t() {
  Outer<3, short>::Inner::type n = 1;
  return n + flag(Tag<3>()) - 3;
}
} // namespace friends_of_inner_classes
namespace scopes_inside_of_instances {
template <class T> struct Self {
  typedef T type;
  static constexpr int n = 4;
  int a[Self<T>::n];
  typename Self::type b;
  friend int size(const Self &s) { return sizeof(s.a) / sizeof(typename Self<T>::type); }
};
int t() {
  Self<int> s;
  return size(s) - Self<int>::n;
}
} // namespace scopes_inside_of_instances
namespace statement_expressions_in_types {
int t() {
  int x = 0;
  decltype(({
             int y = x;
             y;
           }) +
           0) v = 0;
  return v;
}
} // namespace statement_expressions_in_types
namespace classes_in_statement_expressions {
int t() {
  int x = 0;
  decltype(({
             struct A {
               int k;
             };
             A{x};
           }).k) v = 0;
  decltype(-({
    int y = x;
    y;
  })) w = 0;
  return v + w;
}
} // namespace classes_in_statement_expressions
namespace spellings_of_linkage {
extern R"(C)" int raw_c(int);
extern "C"
       "++" int
       g(int x) {
  return x;
}
extern ""
       "C" {
  int raw_c(int x) { return x + 1; }
}
namespace n {
extern "C" int raw_c(int);
}
int t() { return n::raw_c(1) + g(2) - 4; }
} // namespace spellings_of_linkage
namespace typeof_without_parentheses {
int x = 3;
__typeof__ x y = 4;
__typeof__ - x z = 5;
__typeof__(x) w = 6;
int f() {
  __typeof__ x *p = &y;
  __typeof__ y v = 1;
  return *p + v;
}
template <class T> int g(T t) {
  __typeof__ t u = t;
  __typeof__ *&t w = 1;
  return u + w;
}
int t() { return f() + z + w + g(2) - 19; }
} // namespace typeof_without_parentheses
namespace alignment_of_local_variables {
template <class T, class U> constexpr bool same = false;
template <class T> constexpr bool same<T, T> = true;
template <class T> struct W {
  T a;
  char b;
};
int t() {
  alignas(16) char c = 1;
  auto d = c;
  W<decltype(c)> w;
  alignas(32) static int s = 2;
  alignas(8) char x[3] = {1, 2, 3};
  auto &r = x;
  return sizeof(w) + alignof(decltype(d)) + alignof(decltype(s)) + alignof(decltype(x)) + sizeof(x) +
         !same<decltype(c), char> + !same<decltype(r), char (&)[3]> - 2 - 1 - 4 - 1 - 3;
}
} // namespace alignment_of_local_variables
namespace alignment_in_templates {
template <class T> int f(T) {
  alignas(16) T c = 1;
  auto l = [c] { return alignof(decltype(c)); };
  struct S {
    decltype(c) m;
    char n;
  };
  return sizeof(S) + l();
}
int t() { return f('a') + f(1) - 2 - 1 - 8 - 4; }
} // namespace alignment_in_templates
namespace alignment_in_deduction {
template <class T> int g(T &) { return alignof(T); }
int t() {
  alignas(64) short c = 1;
  alignas(32) const int k = 3;
  int n = g(c) + g(k);
  for (alignas(16) char i = 0; i < 1; ++i)
    n += g(i);
  if (alignas(8) char q = 1)
    n += alignof(decltype(q));
  return n - 8;
}
} // namespace alignment_in_deduction
namespace packs_in_alignas {
template <class... Ts> void sink(Ts...) {}
template <class... Ts> int f(Ts...) {
  int n = 0;
  sink([&] {
    alignas(Ts) char c = 1;
    n += alignof(decltype(c)) + c;
    struct B {
      alignas(Ts) char d;
    };
    n += alignof(B);
    return 0;
  }()...);
  return n;
}
int t() { return f(0, 'a', 1L) - 19; }
} // namespace packs_in_alignas
namespace scopes_of_deduced_variables {
struct A {
  template <int> static constexpr int a() { return 2; }
};
A e;
template <class T> int d() {
  auto c = e;
  using b = decltype(c);
  if constexpr (b::a<2>())
    return 2;
  return 1;
}
int t() { return d<int>() - 2; }
} // namespace scopes_of_deduced_variables
namespace overloads_for_deduced_variables {
int over(int) { return 1; }
int over(long) { return 2; }
int over(...) { return 3; }
template <class T> int d(T t) {
  auto a = 1L;
  auto b = a;
  auto c = t;
  auto *p = &a;
  int n = over(a) * 1000 + over(b) * 100 + over(c) * 10 + over(p);
  long one[] = {1};
  for (auto x : one)
    n += over(x);
  auto f = [a, k = a] { return over(a) + over(k); };
  auto g = [&](auto y) {
    auto z = a;
    auto w = y;
    return over(z) * 10 + over(w);
  };
  return n + f() + g(1) + g(1L);
}
int t() { return d(1) - 2213 - 2 - 4 - 21 - 22; }
} // namespace overloads_for_deduced_variables
namespace types_of_deduced_variables {
template <class T, class U> constexpr bool same = false;
template <class T> constexpr bool same<T, T> = true;
template <class T> int d(T) {
  const int k = 3;
  auto a = k;
  const auto b = a;
  auto c = b;
  auto z = 0;
  auto s = "abc";
  auto l = [] { return sizeof(T); };
  auto m = l;
  auto q = ({
    struct S {
      T t;
    };
    S s;
    s;
  });
  return !same<decltype(a), int> + !same<decltype(b), const int> + !same<decltype(c), int> + !same<decltype(z), int> +
         !same<decltype(s), const char *> + (m() != sizeof(T)) + (sizeof(q) != sizeof(T));
}
int t() { return d(1) + d('a') + d(1.0); }
} // namespace types_of_deduced_variables
namespace lists_of_friends {
struct A;
struct B;
namespace n {
struct D;
}
struct Y {
  friend A, class C, B, int, struct n::D;

private:
  static int g() { return 3; }
};
struct A {
  int f() { return Y::g(); }
};
class C {
public:
  int f() { return Y::g(); }
};
struct n::D {
  int f() { return Y::g(); }
};
int t() { return A().f() + C().f() + n::D().f() - 9; }
} // namespace lists_of_friends
namespace packs_of_friends {
template <class... Ts> class R {
  friend Ts...;
  static const int x = 1;
};
template <class... Ts, class... Us> class R<R<Ts...>, R<Us...>> {
  friend typename Ts::N..., Us...;
  static const int x = 2;
};
struct C;
struct E {
  struct N {
    int f() { return R<R<E>, R<C, int>>::x; }
  };
};
struct C {
  int f() { return R<R<E>, R<C, int>>::x + R<C, char>::x; }
};
int t() { return E::N().f() + C().f() - 5; }
} // namespace packs_of_friends
namespace bases_as_friends {
template <class D, class M> struct Rec {
  int receive(M) { return static_cast<D *>(this)->p += 1; }
};
template <class... Ms> struct Dis : Rec<Dis<Ms...>, Ms>... {
  using Rec<Dis, Ms>::receive...;
  friend Rec<Dis, Ms>...;

private:
  int p = 0;
};
int t() {
  Dis<int, float> d;
  return d.receive(0) + d.receive(0.0f) - 3;
}
} // namespace bases_as_friends
namespace instances_as_friends {
template <class... P> struct Z {
  template <template <class> class T> struct In {
    friend T<P>...;

  private:
    int x = 4;
  };
};
template <class T> struct TS {
  int f() { return Z<int, long>::In<TS>().x; }
};
int t() { return TS<int>().f() + TS<long>().f() - 8; }
} // namespace instances_as_friends
namespace parenthesized_members_and_friends {
struct C {
  C(f)(int);
  C(int (*g)(int)) : n(g(1)) {}
  C(int i) : n(i) {}
  int n;
};
C C::f(int i) { return C(i); }
int two(int) { return 2; }
int t() { return C(1).f(3).n + C(two).n - 5; }
} // namespace parenthesized_members_and_friends
namespace parenthesized_friends_of_templates {
template <typename T> struct C {
  friend C(T::fn)();
  friend C(T::gn)(int), hn(int);

private:
  C() : n(4) {}

public:
  int n;
};
struct U {
  static C<U> fn();
  static C<U> gn(int);
};
C<U> U::fn() { return C<U>(); }
C<U> U::gn(int) { return C<U>(); }
int t() { return U::fn().n + U::gn(1).n - 8; }
} // namespace parenthesized_friends_of_templates
namespace friend_templates_in_parentheses {
template <class t> class vect;
template <class t> vect<t> f(const vect<t> &);
template <class t> class vect {
  friend vect<t>(friend_templates_in_parentheses::f<>)(const vect<t> &);
  int a_;

public:
  vect(int i) : a_(i) {}
  int get() { return a_; }
};
template <class t> vect<t> f(const vect<t> &a) { return vect<t>(a.a_ + 1); }
int t() { return f(vect<int>(3)).get() - 4; }
} // namespace friend_templates_in_parentheses
namespace functions_with_elaborated_friends {
struct O {
  struct Y {
    struct Z {
      int i;
    };
  };
  template <class U> friend struct Y::Z f(U);
  template <class U> friend class G;

private:
  static const int k = 7;
};
template <class U> struct O::Y::Z f(U) {
  O::Y::Z z = {O::k};
  return z;
}
template <class U> class G {
public:
  static int g() { return O::k; }
};
int t() { return f(1).i + G<int>::g() - 14; }
} // namespace functions_with_elaborated_friends
namespace scoped_enumerations_of_instances {
template <class T> struct S {
  enum class E { e = T() };
  E m;
  E get() { return E(3); }
};
S<int> a;
S<double>::E c;
S<double> d;
int t() { return (int)S<int>::E::e + (int)d.get() + (int)c + sizeof(d) - 7; }
} // namespace scoped_enumerations_of_instances
namespace types_of_scoped_enumerations {
template <class T> struct S {
  enum class E : char { x = sizeof(T), y };
  static int f(E e) {
    switch (e) {
    case E::x:
      return 1;
    case E::y:
      return 2;
    }
    return 3;
  }
};
int t() {
  typedef S<int>::E E;
  E v{};
  E w = E(4);
  auto u = static_cast<E>(5);
  return S<int>::f(v) + S<int>::f(w) + S<int>::f(u) + sizeof(E) - 7;
}
} // namespace types_of_scoped_enumerations
namespace names_of_base_templates {
template <class T> struct B {
  static int f() { return sizeof(T); }
};
struct D1 : B<char> {};
struct D2 : B<int> {};
struct D : D1, D2 {
  int g() { return B<char>::f() + D::B<int>::f(); }
  int h() {
    B<long> b;
    return b.f();
  }
};
int t() {
  D d;
  return d.g() + d.h() - 13;
}
} // namespace names_of_base_templates
namespace bases_in_qualified_names {
struct A {
  int a;
  A(int i) : a(i) {}
  virtual int f() { return a; }
};
struct D : A {
  D() : D::A(4) {}
  int g() {
    D::A x(3);
    D::A(y)(2);
    return x.a + y.a + D::A(1).a + D::A{5}.a + D::A::f();
  }
};
struct E : D {
  using D::A;
  int h() {
    A z(6);
    return z.a;
  }
};
int t() { return D().g() + E().h() - 21; }
} // namespace bases_in_qualified_names
namespace bases_with_equal_names {
namespace n {
struct A {
  int v = 1;
};
} // namespace n
struct A : n::A {
  int v = 2;
  int f() { return A().v + n::A().v + bases_with_equal_names::A().v; }
};
struct B : A {
  int g() { return B::A().v; }
};
int t() { return A().f() + B().g() - 7; }
} // namespace bases_with_equal_names
namespace dependent_bases_in_qualified_names {
template <class T> struct B {
  T t;
  B(T t) : t(t) {}
};
template <class T> struct D : B<T> {
  D() : B<T>(3) {}
  T f() { return typename D::B(4).t + D::B::t; }
};
int t() { return D<int>().f() - 7; }
} // namespace dependent_bases_in_qualified_names
namespace const_arrays_in_calls {
using arr = const int[2];
using brr = int[2];
using grid = const int[2][3];
template <class T, class U> constexpr bool same = false;
template <class T> constexpr bool same<T, T> = true;
static_assert(same<decltype(arr{1, 2}), const int[2]>);
static_assert(same<decltype(grid{}), const int[2][3]>);
static_assert(same<decltype(brr{1, 2}), int[2]>);
template <class T, unsigned S> int f(T (&&)[S]) { return __is_const(T); }
int g(const int (&&)[2]) { return 1; }
int g(int (&&)[2]) { return 2; }
int t() { return !(f(arr{1, 2}) == 1 && g(arr{1, 2}) == 1 && f(brr{1, 2}) == 0 && g(brr{1, 2}) == 2); }
} // namespace const_arrays_in_calls
namespace incomplete_results_in_types {
struct X;
X f(int);
struct A {
  X operator+(int);
  X operator[](int);
  X operator-();
  X m();
};
X operator,(A, A);
template <class T> int cast(...) { return 1; }
template <class T> int cast(decltype((void)f(T())) *) { return 2; }
template <class T> int call(...) { return 1; }
template <class T> int call(decltype(f(T())) *) { return 2; }
template <class T> int comma(...) { return 1; }
template <class T> int comma(decltype(0, (f(T()))) *) { return 2; }
template <class T>
concept Called = requires(T t) { f(t); };
static_assert(!Called<int>);
template <class T> auto operators(T a) -> decltype(a + 1, a[1], -a, a.m()) *;
typedef decltype((A(), A())) *Comma;
int operators(...);
static_assert(sizeof(operators(A())) == sizeof(int));
template <class T> int plus(decltype(T() + 1) *) { return 2; }
template <class T> int plus(...) { return 1; }
int t() { return !(cast<int>(0) == 1 && call<int>(0) == 2 && comma<int>(0) == 2 && plus<A>(0) == 2); }
} // namespace incomplete_results_in_types
namespace constant_member_pointers_as_arguments {
union U {
  int a;
  int b;
};
struct X {
  int x, y;
  int f() { return x; }
  int g() { return -x; }
};
struct T {
  static constexpr int X::*p = &X::y;
};
struct E {
  int X::*p;
  int k;
};
constexpr E table[] = {{&X::x, 1}, {&X::y, 2}};
constexpr int U::*pa = &U::a;
constexpr int U::*pb = &U::b;
constexpr int X::*py = &X::y;
constexpr int X::*pick(bool b) { return b ? &X::x : &X::y; }
constexpr int X::*none() { return nullptr; }
constexpr int (X::*method(bool b))() { return b ? &X::f : &X::g; }
template <int U::*P> int &of() {
  static int n;
  return n;
}
template <int X::*P> int get(X &x) { return x.*P; }
template <int (X::*P)()> int call(X &x) { return (x.*P)(); }
template <int X::*P> constexpr bool null = P == nullptr;
template <class V> int via(X &x) { return get<V::p>(x); }
static_assert(null<none()> && !null<py> && !null<pick(true)>);
struct B {
  int b;
};
struct D : B {
  int d;
};
constexpr int D::*from_base = &B::b;
template <int D::*P> int in(D &d) { return d.*P; }
int t() {
  of<&U::a>() = 1;
  of<pb>() = 2;
  X x{3, 4};
  D d;
  d.b = 5;
  d.d = 6;
  return !(of<pa>() == 1 && of<&U::b>() == 2 && get<py>(x) == 4 && get<T::p>(x) == 4 && via<T>(x) == 4 &&
           get<pick(true)>(x) == 3 && get<pick(false)>(x) == 4 && get<table[1].p>(x) == 4 &&
           call<method(true)>(x) == 3 && call<method(false)>(x) == -3 && in<from_base>(d) == 5);
}
} // namespace constant_member_pointers_as_arguments
namespace templates_by_other_paths {
namespace n {
template <class T> constexpr bool v = true;
template <class T> struct C {
  static constexpr bool v = true;
};
template <class T>
concept Any = true;
template <bool> struct S {};
} // namespace n
namespace m {
using n::Any;
using n::C;
using n::v;
} // namespace m
using n::v;
template <class T> int variable(n::S<m::v<T>>);
template <class T> int variable(n::S<v<T>>);
template <class T> int variable(n::S<n::v<T>>) { return 1; }
template <class T> int member(n::S<m::C<T>::v>);
template <class T> int member(n::S<n::C<T>::v>) { return 2; }
template <class T>
  requires m::v<T>
int clause(T);
template <class T>
  requires n::v<T>
int clause(T) {
  return 3;
}
template <class T> int concept_id(n::S<m::Any<T>>);
template <class T> int concept_id(n::S<n::Any<T>>) { return 4; }
int t() { return variable<int>({}) * 1000 + member<int>({}) * 100 + clause(1) * 10 + concept_id<int>({}) != 1234; }
} // namespace templates_by_other_paths
// The name of a class means its template in the class, too.
namespace own_name_with_arguments {
template <int> struct X {};
template <class T> struct Y {
  static const int dim = 1;
  template <class U> X<Y<T>::dim> f();
};
template <class T> template <class U> X<Y<T>::dim> Y<T>::f() { return {}; }
template <class T> struct Y<T *> {
  X<Y<T>::dim> g();
};
template <class T> X<Y<T>::dim> Y<T *>::g() { return {}; }
void t() { Y<int>().f<int>(), Y<int *>().g(); }
} // namespace own_name_with_arguments
namespace spellings_of_bases_of_objects {
namespace s {
template <class A> struct v {
  A a;
  int size() { return sizeof(A); }
  int f(int x) { return x + size(); }
  template <class T> int g() { return sizeof(T) + size(); }
};
} // namespace s
struct D : s::v<double>, s::v<int> {
  int inside() { return v<int>::size() + this->v<double>::size(); }
};
struct One : s::v<char> {};
template <class T> struct Of : s::v<T>, s::v<T *> {
  int f() { return Of::template v<T>::size() + this->template v<T *>::size(); }
};
struct W {
  int x;
};
int width = 5;
bool less(W p) { return p.x < 0 || p.x > ::spellings_of_bases_of_objects::width; }
// The name of the member is that of a template, too.
template <class T> struct x {};
bool less(W *p) { return p->x < 0 || p->x > ::spellings_of_bases_of_objects::width; }
template <bool B> struct Flag {
  int value() { return B; }
};
struct Flags : Flag<true>, Flag<false> {};
int flags(Flags f) { return f.Flag<1 || 0>::value() * 2 + f.Flag<1 && 0>::value(); }
int t() {
  D d, *p = &d;
  One o;
  Of<char> of;
  d.v<int>::a = 7;
  W six{6};
  return !(p->v<int>::size() == 4 && d.v<double>::f(1) == 9 && d.v<double>::g<int>() == 12 && p->inside() == 12 &&
           o.v<char>::size() == 1 && of.f() == 9 && p->v<int>::a == 7 && less({6}) && !less({5}) && less(&six) &&
           flags({}) == 2);
}
} // namespace spellings_of_bases_of_objects
namespace lists_as_template_arguments {
struct E {
  int k;
};
template <int N> int integer() { return N; }
template <long N, E e> int two() { return N * 10 + e.k; }
int t() { return !(integer<{3}>() == 3 && integer<{}>() == 0 && two<{4}, {.k = 5}>() == 45); }
} // namespace lists_as_template_arguments
namespace operands_of_decltype {
struct A;
struct B {
  A operator+(B);
  A operator,(B);
};
A f(int);
template <class T> int g(...) { return 1; }
template <class T> int g(decltype((T() + T(), 1)) *) { return 2; }
template <class T> int h(...) { return 1; }
template <class T> int h(decltype(((T(), T()), 1)) *) { return 2; }
template <class T> int i(...) { return 1; }
template <class T> int i(decltype((T(), T())) *) { return 2; }
template <class T> int j(...) { return 1; }
template <class T> int j(decltype((f(T()), 1)) *) { return 2; }
template <class T> int k(...) { return 1; }
template <class T> int k(decltype(f(T()) + 1) *) { return 2; }
template <class T> int l(...) { return 1; }
template <class T> int l(decltype(-f(T())) *) { return 2; }
template <class T> int m(...) { return 1; }
template <class T> int m(decltype(T() + T()) *) { return 2; }
template <class T> int n(...) { return 1; }
template <class T> int n(decltype(sizeof(T() + T())) *) { return 2; }
template <class T> void all_operands() {
  T t;
  typedef decltype((t, t)) *comma;
  typedef decltype((0, (t + t))) *behind;
  typedef decltype(((t + t))) *inside;
}
int t() {
  all_operands<B>();
  return g<B>(0) * 1000 + h<B>(0) * 100 + i<B>(0) * 10 + j<int>(0) != 1121 ||
         k<int>(0) * 1000 + l<int>(0) * 100 + m<B>(0) * 10 + n<B>(0) != 1121;
}
} // namespace operands_of_decltype
namespace literals_in_signatures {
template <class T> constexpr int f(const T *p, const T *q) { return p[0] + q[1]; }
template <int> struct N {};
template <class T> int g(T, N<f((const T *)"1", (const T *)"ab")>);
template <class T> int g(T, N<f((const T *)"2", (const T *)"ab")>) { return 2; }
template <class T> int g(T, N<f((const T *)"1", (const T *)"ab")>) { return 1; }
template <class T> int h(T, N<sizeof(T) + sizeof("a\0b")>);
template <class T> int h(T, N<sizeof(T) + sizeof("a\0c") + 1>) { return 5; }
template <class T> int h(T, N<sizeof(T) + sizeof("a\0b")>) { return 4; }
int t() { return g('1', N<'1' + 'b'>()) != 1 || h('1', N<5>()) != 4 || h('1', N<6>()) != 5; }
} // namespace literals_in_signatures
namespace operators_with_auto_parameters {
struct S {
  constexpr int operator=(auto x) const { return x(); }
  constexpr int operator+=(auto x) { return x + 1; }
  constexpr int operator,(auto x) const { return x + 2; }
};
struct T {
  int operator=(auto x);
};
int T::operator=(auto x) { return x + 3; }
constexpr int operator|=(S, auto x) { return x + 4; }
int t() {
  S s;
  T u;
  return (s = [] { return 1; }) + (s += 1) + (s, 1) + (u = 1) + (s |= 1) - 1 - 2 - 3 - 4 - 5;
}
} // namespace operators_with_auto_parameters

int main() {
  int fails = 0;
#define RUN(x)                                                                                                         \
  if (x::t())                                                                                                          \
  ++fails, printf("%s: %d\n", #x, x::t())
  RUN(operators_in_partial_specializations);
  RUN(fixed_parameters_first);
  RUN(pseudo_destructors);
  RUN(ambiguous_bases_in_sfinae);
  RUN(using_typename);
  RUN(conversion_to_function_pointer);
  RUN(hidden_friend_class);
  RUN(strong_directive);
  RUN(two_phase_operators);
  RUN(enum_behind_function);
  RUN(operator_named_in_template);
  RUN(friend_function_of_other_instance);
  RUN(value_behind_label);
  RUN(composite_pointers);
  RUN(braces_as_arguments);
  RUN(friend_member_template);
  RUN(friend_nested_class);
  RUN(enum_of_object);
  RUN(type_of_function_in_conversion);
  RUN(conversion_of_own_instance);
  RUN(specialized_member_names);
  RUN(specialized_static_member);
  RUN(default_arguments_of_templates);
  RUN(default_arguments_that_differ);
  RUN(local_operator);
  RUN(local_directive);
  RUN(call_with_known_arguments);
  RUN(c_functions);
  RUN(specialized_member_auto);
  RUN(specialized_nested_auto);
  RUN(specialized_member_template);
  RUN(specialized_partial);
  RUN(specialized_member_variable);
  RUN(specialized_in_class_constrained);
  RUN(specialized_in_class);
  RUN(class_specialized_in_class);
  RUN(variable_specialized_in_class);
  RUN(specialized_in_plain_class);
  RUN(pack_of_template_parameters);
  RUN(using_of_constrained);
  RUN(conversion_to_alias);
  RUN(alignment_of_pack);
  RUN(other_instance_in_template);
  RUN(constrained_members_of_instance);
  RUN(constrained_members_with_alias);
  RUN(constraint_before_auto);
  RUN(excluded_nested_class);
  RUN(constraint_with_capture);
  RUN(reopened_inline_namespace);
  RUN(old_literal_operators);
  RUN(private_base_of_member_pointer);
  RUN(anonymous_struct_in_signature);
  RUN(escalation_in_templates);
  RUN(escalation_before_definition);
  RUN(explicit_arguments_of_functions);
  RUN(incomplete_interconvertible);
  RUN(reversed_operator_of_template);
  RUN(destructor_name_of_argument);
  RUN(friend_with_explicit_arguments);
  RUN(hidden_moves);
  RUN(returned_nonconst_copy);
  RUN(noexcept_delete);
  RUN(reference_initializers_in_arrays);
  RUN(assignment_of_base_by_using);
  RUN(deduced_alias_parameter);
  RUN(deduced_alias_in_class);
  RUN(overloads_for_later_parameters);
  RUN(guide_of_specialization);
  RUN(guide_with_plain_parameter);
  RUN(lambda_class_as_argument);
  RUN(nested_lambda_as_argument);
  RUN(lambda_in_member_alias);
  RUN(pack_for_fixed_parameters);
  RUN(generic_lambda_as_argument);
  RUN(static_overload_in_generic_lambda);
  RUN(static_overload_without_object);
  RUN(inline_namespace_reopened);
  RUN(virtual_consteval);
  RUN(lambda_in_requires);
  RUN(member_function_without_call);
  RUN(elided_braces_after_designator);
  RUN(this_in_lambda_parameters);
  RUN(initializer_of_specialized_member);
  RUN(constructor_of_specialized_member);
  RUN(hidden_move_in_traits);
  RUN(narrowed_template_argument);
  RUN(narrowed_in_operator);
  RUN(cast_from_incomplete);
  RUN(member_variable_template);
  RUN(captured_type_in_result);
  RUN(captured_type_by_default);
  RUN(captured_type_of_initializer);
  RUN(captured_type_in_generic_lambda);
  RUN(this_in_result_of_lambda);
  RUN(const_this_in_result);
  RUN(this_of_class_in_lambda);
  RUN(captures_in_nested_results);
  RUN(this_in_nested_results);
  RUN(friend_defined_in_the_namespace);
  RUN(function_defined_by_a_friend);
  RUN(template_defined_by_a_friend);
  RUN(friend_of_no_instance);
  RUN(friend_declared_again);
  RUN(scope_of_a_friend);
  RUN(friend_defined_by_another);
  RUN(captures_in_a_clause);
  RUN(friend_that_is_matched);
  RUN(members_with_open_types);
  RUN(bounds_of_parameters);
  RUN(aggregate_initializer_list);
  RUN(classes_only_named);
  RUN(inherited_default_constructor);
  RUN(alignment_of_typedefs);
  RUN(reference_arguments);
  RUN(decltype_of_captures);
  RUN(results_of_captures);
  RUN(designators_without_braces);
  RUN(designators_of_members);
  RUN(designators_of_elements);
  RUN(order_of_designators);
  RUN(inherited_default_constructor);
  RUN(forms_of_auto);
  RUN(types_of_values);
  RUN(types_of_bounds);
  RUN(auto_in_function_types);
  RUN(conditional_conversions);
  RUN(objects_of_static_operators);
  RUN(types_with_attributes);
  RUN(deletes_for_constructors);
  RUN(cookies);
  RUN(typeid_of_null);
  RUN(traits_of_unions_and_assignments);
  RUN(overloaded_template_ids);
  RUN(members_as_patterns);
  RUN(specialized_friends);
  RUN(behind_override);
  RUN(defaults_in_blocks);
  RUN(constexpr_dynamic_classes);
  RUN(references_as_defaults);
  RUN(bases_of_incomplete_types);
  RUN(layout_compatible);
  RUN(string_operators);
  RUN(const_auto_parameters);
  RUN(functions_for_const_auto);
  RUN(access_in_templates);
  RUN(names_of_local_instances);
  RUN(values_of_static_members);
  RUN(static_members_in_generic_lambdas);
  RUN(static_members_for_open_types);
  RUN(functions_by_typeof);
  RUN(destructors_by_typedefs);
  RUN(destructors_of_scalars);
  RUN(destructors_by_members_of_templates);
  RUN(destructors_by_dependent_scopes);
  RUN(destructors_by_prefix);
  RUN(destructors_of_objects_first);
  RUN(destructors_of_bases);
  RUN(conversions_defined_by_typename);
  RUN(classes_in_linkage);
  RUN(namespaces_in_linkage);
  RUN(linkage_in_linkage);
  RUN(types_of_auto_in_front_of_star);
  RUN(types_of_auto_in_casts);
  RUN(types_of_auto_as_operands);
  RUN(types_of_auto_as_arguments);
  RUN(values_of_auto);
  RUN(constructors_of_auto);
  RUN(types_of_variables_in_members);
  RUN(types_of_variables_in_lambdas);
  RUN(types_of_variables_in_conditions);
  RUN(constants_in_scopes);
  RUN(addresses_in_scopes);
  RUN(local_types_in_scopes);
  RUN(variables_of_deduced_classes);
  RUN(deduced_classes_in_scopes);
  RUN(types_of_copies);
  RUN(vector_variables_in_scopes);
  RUN(types_of_parameters_in_scopes);
  RUN(declared_types_in_lambdas);
  RUN(types_of_captures);
  RUN(members_in_const_functions);
  RUN(members_in_lambdas);
  RUN(conversions_to_spelled_vectors);
  RUN(conversions_to_vectors_outside);
  RUN(conversions_to_vectors_in_templates);
  RUN(vectors_from_lists_of_classes);
  RUN(vectors_behind_references);
  RUN(vectors_behind_member_pointers);
  RUN(parameters_that_refer_to_vectors);
  RUN(deduced_elements_of_vectors);
  RUN(vectors_of_dependent_elements);
  RUN(attributes_on_functions_and_references);
  RUN(aliases_of_vectors_in_templates);
  RUN(addresses_of_constrained_templates);
  RUN(constrained_templates_in_substitution);
  RUN(addresses_of_constrained_members);
  RUN(conversions_of_constrained_lambdas);
  RUN(friends_of_instances_with_results);
  RUN(friend_templates_of_instances);
  RUN(friends_in_requires);
  RUN(friends_of_bases_of_scopes);
  RUN(friends_of_inner_classes);
  RUN(scopes_inside_of_instances);
  RUN(statement_expressions_in_types);
  RUN(classes_in_statement_expressions);
  RUN(spellings_of_linkage);
  RUN(typeof_without_parentheses);
  RUN(alignment_of_local_variables);
  RUN(alignment_in_templates);
  RUN(alignment_in_deduction);
  RUN(packs_in_alignas);
  RUN(scopes_of_deduced_variables);
  RUN(overloads_for_deduced_variables);
  RUN(types_of_deduced_variables);
  RUN(lists_of_friends);
  RUN(packs_of_friends);
  RUN(bases_as_friends);
  RUN(instances_as_friends);
  RUN(parenthesized_members_and_friends);
  RUN(parenthesized_friends_of_templates);
  RUN(friend_templates_in_parentheses);
  RUN(functions_with_elaborated_friends);
  RUN(scoped_enumerations_of_instances);
  RUN(types_of_scoped_enumerations);
  RUN(names_of_base_templates);
  RUN(bases_in_qualified_names);
  RUN(bases_with_equal_names);
  RUN(dependent_bases_in_qualified_names);
  RUN(const_arrays_in_calls);
  RUN(incomplete_results_in_types);
  RUN(constant_member_pointers_as_arguments);
  RUN(templates_by_other_paths);
  RUN(spellings_of_bases_of_objects);
  RUN(lists_as_template_arguments);
  RUN(operands_of_decltype);
  RUN(literals_in_signatures);
  RUN(operators_with_auto_parameters);
  return fails;
}
