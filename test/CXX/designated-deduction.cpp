// Designated initializers in the deduction of class template arguments: a reference refers to what is given.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t output
#include <initializer_list>
extern "C" int printf(const char *, ...);
struct R {
  int d[4] = {1, 2, 3, 4};
};
struct P {
  R &a;
  int b;
};
struct Q {
  R &&a;
  int b;
};
struct K {
  const R &a;
  int b;
};
template <class T> struct E {
  T a;
  int b;
};
template <class T> E(T &&, int) -> E<T &&>;
template <class T, class U = int> struct G {
  U a;
  T b = {};
};
template <class T> struct J {
  int a = 1;
  T b;
};
template <class T> constexpr int kind = 0;
template <> constexpr int kind<double> = 1;
template <> constexpr int kind<char> = 2;
template <class T, class U> int kinds(G<T, U>) { return kind<T> * 10 + kind<U>; }
template <class T> int kinds(J<T>) { return kind<T>; }
struct O {
  P p;
  int c;
};
struct I {
  int &i;
};
struct Defaults { int a = 0, b = 0; };
int second(const Defaults &d) { return d.b; }

// Lists that leave out braces, and arrays in them.
namespace elided {
template <class, class> constexpr bool same = false; template <class T> constexpr bool same<T, T> = true;
template <class T, int N> struct A { T a[N]; }; A a1 = {{1, 2, 3}}; A a2 = {"meow"}; A a3 = {{"meow", "x"}};
static_assert(same<decltype(a1), A<int, 3>> && same<decltype(a2), A<char, 5>> && same<decltype(a3), A<const char *, 2>>);
template <class T> struct B { T a[2]; int n; }; B b1 = {1, 2, 3}; B b2 = {{1L, 2L}, 3}; B b3 = {1.0, 2.0}; B b4{'a'};
static_assert(same<decltype(b1), B<int>> && same<decltype(b2), B<long>> && same<decltype(b3), B<double>> && same<decltype(b4), B<char>>);
struct I { int x, y; }; template <class T> struct C { I i; T n; }; C c1 = {1, 2, 3.0}; C c2 = {I{1, 2}, 'c'}; C c3{{1}, 5L};
static_assert(same<decltype(c1), C<double>> && same<decltype(c2), C<char>> && same<decltype(c3), C<long>>);
template <class T> struct E { T t[3][2]; }; E e1{1, 2, 3, 4, 5}; E e2{{{1, 2}, {3, 4}}}; static_assert(same<decltype(e1), E<int>> && same<decltype(e2), E<int>>);
template <class T, class U> struct P { T t; U u[2]; int *p; }; P p1{1, 'a', 'b', nullptr}; static_assert(same<decltype(p1), P<int, char>>);
template <class T> int rows(const T (&a)[3][2]) { return sizeof(T) * 10 + a[1][0]; } template <class T, int N> int rows(T (&&a)[N][2]) { return sizeof(T) * 10 + N; }
void t() { printf("%s %d %d %d %d\n", a2.a, b1.a[1], b1.n, (int)c1.n, e1.t[2][0]); printf("%d\n", rows({{1L, 2L}, {3L, 4L}})); }
} // namespace elided

template <class, class> constexpr bool same = false;
template <class T> constexpr bool same<T, T> = true;
// A pack is no default argument, so that {1} is not a list for such a constructor.
namespace lists_and_packs {
template <class... T> struct A { A(std::initializer_list<int>, T...); };
struct B { template <class... T> B(std::initializer_list<int>, T...) {} };
template <class T> concept FromOne = requires { T{1}; };
template <class T> concept FromList = requires { T{{1}}; T{{1}, 2}; };
template <class S, class... T> auto deduced(T... t) -> decltype(A{t...}, 1);
template <class S> long deduced(...);
static_assert(!FromOne<B> && FromList<B> && same<decltype(deduced<int>(1)), long> && same<decltype(A{{1}, 2}), A<int>>);
} // namespace lists_and_packs
// The guide for copies competes with those of the program, and takes a list and an object of a derived class.
namespace copies {
template <class... T> struct Empty { Empty(); };
template <class T = int> struct Defaulted { Defaulted(int, int); };
template <class T> struct List { List(std::initializer_list<T>); List(); };
struct Derived : List<int> {};
template <class T> struct Guided { Guided(T); template <class U> Guided(Guided<U>); };
Guided(Guided<int>) -> Guided<long>;
template <class T> struct Pointer { Pointer(T); };
struct FromInt : Pointer<int> {};
template <class T> using ToPointer = Pointer<T *>;
template <class T> concept HasPointer = requires(T t) { ToPointer(t); };
static_assert(same<decltype(Empty({})), Empty<>> && same<decltype(Empty{{Empty{}}}), Empty<>>);
static_assert(same<decltype(Defaulted({1, 2})), Defaulted<int>>);
static_assert(same<decltype(List{Derived()}), List<int>> && same<decltype(List{Derived(), Derived()}), List<Derived>>);
static_assert(same<decltype(Guided(Guided<int>(1))), Guided<long>> && same<decltype(Guided(Guided<char>('a'))), Guided<char>>);
static_assert(!HasPointer<FromInt> && HasPointer<int *>);
} // namespace copies
// Only a class without constructors has a guide without parameters, also if it is just declared.
namespace without_constructor {
template <class T = int> struct Declared;
template <> struct Declared<int> {};
template <class... T> struct Packed { Packed(int); };
template <class... T> auto make(T... t) -> decltype(Packed{t...}, 1);
long make(...);
static_assert(same<decltype(Declared()), Declared<int>> && same<decltype(make()), long> && same<decltype(make(1)), int>);
} // namespace without_constructor
// {} calls a constructor or guide that takes a list, unless a guide that is not a template has no parameters.
namespace empty_lists {
template <class T = int> struct A { A(std::initializer_list<T>); };
template <class T = int> struct B { B(); B(std::initializer_list<long>); };
B(std::initializer_list<long>) -> B<long>;
template <class T = int> struct C { C(); C(std::initializer_list<long>); };
C(std::initializer_list<long>) -> C<long>;
C() -> C<char>;
static_assert(same<decltype(A{}), A<int>> && same<decltype(B{}), B<long>> && same<decltype(C{}), C<char>>);
} // namespace empty_lists
// A string is the value of an array of characters, but the first element of T a[2].
namespace strings_in_arrays {
template <class T> struct A { T a[2]; };
template <class T> struct B { const T a[2]; int n; };
template <class T> struct C { char a[3]; T n; };
template <class T, int N> struct D { T a[N]; };
static_assert(same<decltype(A{"x"}), A<const char *>> && same<decltype(A{"x", "yz"}), A<const char *>>);
static_assert(same<decltype(B{"x", "y", 1}), B<const char *>> && same<decltype(C{"xy", 1}), C<int>>);
static_assert(same<decltype(D{"xy"}), D<char, 3>> && same<decltype(D("xy")), D<char, 3>>);
} // namespace strings_in_arrays
int main() {
  elided::t();
  R r;
  P p{.a = r, .b = 1};
  P p2 = {.a = r};
  Q q{.a = static_cast<R &&>(r)};
  K k{.a = r};
  E e{.a = r, .b = 1};
  E<R &> e2{.a = r, .b = 1};
  auto e3 = E{.a = r, .b = 1};
  O o{.p = {.a = r}, .c = 2};
  int n = 0;
  I i{.i = n};
  printf("%d %d %d %d %d %d %d %d %d\n", &p.a == &r, &p2.a == &r, &q.a == &r, &k.a == &r, &e.a == &r, &e2.a == &r,
         &e3.a == &r, &o.p.a == &r, &i.i == &n);
  J j{.b = 2.0};
  G g{.a = 'a', .b = 2.0};
  // The initializer of a, a full expression of its own, comes while m of the enclosing one is not read yet.
  constexpr int m = 1;
  printf("%d %d %d %g %d\n", kinds(j), kinds(g), j.a, j.b, [&] { return m + second({.b = 8}); }());
}
