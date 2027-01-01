// The number and the kinds of the arguments of templates.
// RUN: %S/Inputs/verify.py %s -std=c++20
template <class T, class U> struct A { static const int v = 1; };
template <int N, int M = 1> struct B { static const int v = N; };
template <template <class> class X> struct C {};
template <class T> struct One {};
template <class... T> struct Pack {};
template <class T, int... N> struct Mix {};
template <class T, class U = int> struct D {};
template <class T> struct D<T, T> {};
template <class T, class U> struct D2;
template <class T, class U = int> struct D2;
template <class T, class U> struct D2 {};
template <class T> using Al = One<T>;
template <class T, int N> int var = 0;
template <class T> concept Con = true;
template <class T, class U> concept Con2 = true;
struct Outer { template <class T, int N> struct In {}; template <class T> using Q = T; int m; static const int k = 3; };
namespace n { template <class T> struct Nm {}; using ::A; }
D2<int> d2;
Pack<int, 1, 2> p1; // expected-error {{template argument for template type parameter must be a type}}
Pack<1> p2; // expected-error {{template argument for template type parameter must be a type}}
Mix<int, 1, 2, int, 3> m1; // expected-error {{template argument for non-type template parameter must be an expression}}
Mix<> m2; // expected-error {{too few template arguments for class template 'Mix'}}
Mix<1> m3; // expected-error {{template argument for template type parameter must be a type}}
Al<int, int> al; // expected-error {{too many template arguments for alias template 'Al'}}
Al<> al2; // expected-error {{too few template arguments for alias template 'Al'}}
int v1 = var<int>; // expected-error {{too few template arguments for variable template 'var'}}
int v2 = var<int, 1, 2>; // expected-error {{too many template arguments for variable template 'var'}}
int v3 = var<1, 1> + A<int>::v + B<int>::v + A<int, 1>::v; // expected-error {{template argument for non-type template parameter must be an expression}} // expected-error 2 {{template argument for template type parameter must be a type}} // expected-error {{too few template arguments for class template 'A'}}
Outer::In<int> in1; // expected-error {{too few template arguments for class template 'In'}}
Outer::In<int, 1, 2> in2; // expected-error {{too many template arguments for class template 'In'}}
Outer::Q<1> q; // expected-error {{template argument for template type parameter must be a type}}
n::Nm<int, int> nm; // expected-error {{too many template arguments for class template 'Nm'}}
n::A<int> na; // expected-error {{too few template arguments for class template 'A'}}
C<One<int>> c1; // expected-error {{template argument for template template parameter must be a class template or type alias template}}
C<3> c2; // expected-error {{template argument for template template parameter must be a class template or type alias template}}
C<Al> c3;
C<undeclared> c4; // expected-error {{use of undeclared identifier 'undeclared'}}
A<undeclared, int> a0; // expected-error {{use of undeclared identifier 'undeclared'}}
A<One, int> a1; // expected-error {{use of class template 'One' requires template arguments}}
B<One> b1; // expected-error {{template argument for non-type template parameter must be an expression}}
B<Outer::k> b2;
A<int(), int(*)()> a4;
template <class T> struct Dep {
  A<T> a; // expected-error {{too few template arguments for class template 'A'}}
  A<T, typename T::x> b;
  A<T, T::x> c; // expected-error {{template argument for template type parameter must be a type; did you forget 'typename'?}}
  B<T::x> d;
  B<typename T::x> e; // expected-error {{template argument for non-type template parameter must be an expression}}
  C<T::template X> f;
  C<T> g; // expected-error {{template argument for template template parameter must be a class template or type alias template}}
  A<T, T, T> h; // expected-error {{too many template arguments for class template 'A'}}
  Dep<T> i;
  Dep<T, T> j; // expected-error {{too many template arguments for class template 'Dep'}}
  Dep<1> *k; // expected-error {{template argument for template type parameter must be a type}}
  Dep *l;
  C<Dep> cc;
  A<Dep, Dep> dd;
  B<Dep> ee; // expected-error {{template argument for non-type template parameter must be an expression}}
  T x[A<T>::v]; // expected-error {{too few template arguments for class template 'A'}}
  void f1(A<T>, A<int>); // expected-error 2 {{too few template arguments for class template 'A'}}
  A<T> f2() { A<int> x; return A<T>(); } // expected-error 3 {{too few template arguments for class template 'A'}}
  template <class U> struct Deep { Deep<int, int> z; A<U> y; }; // expected-error {{too few template arguments for class template 'A'}} // expected-error {{too many template arguments for class template 'Deep'}}
};
template <template <class, class> class TT, class... Ts> struct Tpl {
  TT<int> a; TT<int, int> b; TT<Ts...> c; TT<int, int, int> d; TT<1, int> e; A<Ts...> f; A<int, Ts...> g; A<int, int, Ts...> h; A<int, int, int, Ts...> i; // expected-error {{template argument for template type parameter must be a type}} // expected-error {{too few template arguments for template template parameter 'TT'}} // expected-error 2 {{too many template arguments for class template 'A'}} // expected-error {{too many template arguments for template template parameter 'TT'}}
};
template <Con<int> T> void c5(); // expected-error {{too many template arguments for concept 'Con'}}
template <Con<int, int> T> void c6(); // expected-error {{too many template arguments for concept 'Con'}}
template <Con2<int> T> void c7();
void c8(Con2<int> auto);
void c9(Con2<int, int> auto); // expected-error {{too many template arguments for concept 'Con2'}}
bool c10 = Con<int, int>; // expected-error {{too many template arguments for concept 'Con'}}
bool c11 = Con2<int>; // expected-error {{too few template arguments for concept 'Con2'}}
bool c12 = Con<1>; // expected-error {{template argument for template type parameter must be a type}}
template <class T> void fn() { A<int>::v; if (A<T>::v < 3) {} (A<T> *)0; sizeof(A<T>); new A<T>; } // expected-error 5 {{too few template arguments for class template 'A'}}
struct E : A<int> { using A<int>::v; }; // expected-error 2 {{too few template arguments for class template 'A'}}
template <class T> struct F : A<T> {}; // expected-error {{too few template arguments for class template 'A'}}
A<int> g1(int); // expected-error {{too few template arguments for class template 'A'}}
int g2(A<int> *); // expected-error {{too few template arguments for class template 'A'}}
auto g3 = [](A<int> *) {}; // expected-error {{too few template arguments for class template 'A'}}
auto g4() -> A<int>; // expected-error {{too few template arguments for class template 'A'}}
bool r1 = requires { typename A<int>; }; // expected-error {{too few template arguments for class template 'A'}}
bool r2 = requires { A<int>(); }; // expected-error {{too few template arguments for class template 'A'}}
template <class T> bool r3 = requires { typename A<T>; }; // expected-error {{too few template arguments for class template 'A'}}
template <class T> bool r4 = requires { A<T>(); }; // expected-error {{too few template arguments for class template 'A'}}
template <class T> concept r5 = requires { typename A<T>; A<int>::v; }; // expected-error 2 {{too few template arguments for class template 'A'}}
template <class T> auto sf(T) -> A<T>; // expected-error {{too few template arguments for class template 'A'}}
template <class T> A<T> sf2(T); // expected-error {{too few template arguments for class template 'A'}}
template <class T, class = A<T>> void sf3(T); // expected-error {{too few template arguments for class template 'A'}}
template <class T> struct One<A<T>> {}; // expected-error {{too few template arguments for class template 'A'}}
template <> struct One<A<int>> {}; // expected-error {{too few template arguments for class template 'A'}}
template <> struct A<int> {}; // expected-error {{too few template arguments for class template 'A'}}
template <class T> struct A<T *> {}; // expected-error {{too few template arguments for class template 'A'}}
template <class T> struct A<T *, 1> {}; // expected-error {{template argument for template type parameter must be a type}}
template <> struct A<int, int, int> {}; // expected-error {{too many template arguments for class template 'A'}}
template struct A<int>; // expected-error {{too few template arguments for class template 'A'}}
extern template struct A<int, int, int>; // expected-error {{too many template arguments for class template 'A'}}
template <> int var<int> = 1; // expected-error {{too few template arguments for variable template 'var'}}
struct Fr { friend struct A<int>; friend A<int, int, int>; friend void A<int>::f(); }; // expected-error 2 {{too few template arguments for class template 'A'}} // expected-error {{too many template arguments for class template 'A'}}
A<int>::X x1; // expected-error {{too few template arguments for class template 'A'}}
void loc() { A<int> a; A<int> *p = nullptr; for (A<int> x;;) {} if (A<int> *q = nullptr) {} (A<int>)1; A<int>{}; B<> b; int A<int>::*pm; } // expected-error 7 {{too few template arguments for class template 'A'}} // expected-error {{too few template arguments for class template 'B'}}
typedef A<int> Td; // expected-error {{too few template arguments for class template 'A'}}
using Us = A<int>; // expected-error {{too few template arguments for class template 'A'}}
B<1 + 1, 2 * 3, 4 / 2> bin; // expected-error {{too many template arguments for class template 'B'}}
A<A<int>, int> nested; // expected-error {{too few template arguments for class template 'A'}}
A<A<int, int>, A<int>> nested2; // expected-error {{too few template arguments for class template 'A'}}

void A<int>::f() {} // expected-error {{too few template arguments for class template 'A'}}
int A<int>::v = 3; // expected-error {{too few template arguments for class template 'A'}}
template <> void A<int>::f() {} // expected-error {{too few template arguments for class template 'A'}}
template <class T> void A<T>::f() {} // expected-error {{too few template arguments for class template 'A'}}
template <class T> int A<T>::v = 2; // expected-error {{too few template arguments for class template 'A'}}
// These are valid.
template <class T> requires Con<T> auto clause(T x) { return x; }
template <class T> requires Con2<T, int> && Con<T> auto clause2(T x) { return x; }
static_assert(sizeof(clause(1)) + sizeof(clause2(1)) == 8);
int of_local() {
  struct S { typedef int type; } s;
  return A<decltype(s)::type, int>::v;
}
template <class... T> struct Outer2 {
  template <T... N> struct Values {};
  template <T... N, class U> static void f(U);
};
Outer2<int, char>::Values<1, 'a'> values;
Outer2<int, char>::Values<1> values1; // expected-error {{too few template arguments for class template 'Values'}}
struct MB { int a; int f(); };
struct MD : MB {};
template <int MD::*P> struct FieldOf {};
template <int (MD::*P)()> struct MethodOf {};
constexpr int MD::*converted = &MB::a;
constexpr int MB::*unconverted = &MB::a;
FieldOf<converted> member_pointer1;
FieldOf<&MD::a> member_pointer2; // expected-error {{constant expression}}
FieldOf<unconverted> member_pointer3; // expected-error {{constant expression}}
MethodOf<&MD::f> member_pointer4; // expected-error {{constant expression}}

// No typename is implied in a template argument, so that this is a cast.
template <class> struct OfType {};
template <class T> struct WithCast {
  OfType<bool(T::value)> cast; // expected-error {{template argument for template type parameter must be a type}}
  OfType<bool(int, T::value)> function; // expected-error {{missing 'typename' prior to dependent type name 'T::value'}}
  OfType<bool(typename T::value)> type;
};

namespace converted_addresses {
struct Base { int m; };
struct Derived : Base {} d;
int x, array[2];
template <const Base *> struct ToBase {};
template <const Base &> struct Refers {};
template <const void *> struct ToVoid {};
template <const int *> struct ToConst {};
ToBase<&d> a; // expected-error {{Base *' is not allowed in a converted constant expression}}
Refers<d> b; // expected-error {{Base &' is not allowed in a converted constant expression}}
ToVoid<&x> c; // expected-error {{conversion from 'int *' to 'const void *' is not allowed in a converted constant expression}}
ToVoid<array> e; // expected-error {{conversion from 'int[2]' to 'const void *' is not allowed in a converted constant expression}}
// The value of a pointer that has the type already can be the address of a base.
constexpr const Base *p = &d;
constexpr const Base &r = d;
constexpr const void *v = &x;
struct Converts { constexpr operator const Base *() const { return p; } };
ToBase<p> f;
ToBase<Converts{}> g;
ToBase<nullptr> h;
Refers<r> i;
ToVoid<v> j;
ToVoid<nullptr> k;
ToConst<array> l;
// Without an instance, another overload is taken.
template <const Base *> int pick();
template <const Derived *> void pick();
void t() { pick<&d>(); }
} // namespace converted_addresses

// The type of the value is a parameter of the argument itself.
namespace values_of_own_types {
template <class T, T> struct Own {}; // expected-error {{against 'int' for parameter}}
template <class T, T *...> struct Pointers {}; // expected-error {{against 'int' for parameter}}
template <template <class, int> class> struct Int {};
Int<Own> a1;
template <template <class, int *...> class> struct IntPointers {};
IntPointers<Pointers> a2;
template <template <class T, T> class> struct Same {};
Same<Own> a3;
template <class> constexpr int v = 0;
template <template <class, int> class C, class T> constexpr int v<C<T, 1>> = 1;
static_assert(v<Own<int, 1>> == 0);
template <class T> struct Outer {
  template <class U, T> struct Inner {};
  Int<Inner> a4;
};
Outer<int> a5;
} // namespace values_of_own_types

// Only a qualification conversion may change the type of a pointer or reference.
namespace qualifiers {
int n;
extern const int c;
template <int *> struct P {};
template <const int *> struct PC {};
template <const int &> struct RC {};
template <int (*)()> struct F {};
template <const int *> constexpr int f() { return 1; }
template <int *> constexpr int f() { return 2; }
static_assert(f<&c>() == 1);
template <template <int *> class> struct TP {};
template <template <const int *> class> struct TPC {}; // expected-error {{' is not implicitly convertible to 'int *'}}
template <template <const int &> class> struct TRC {};
template <template <int (*)() noexcept> class> struct TF {};
TPC<PC> a1;
TPC<P> a2;
TP<PC> a3;
TRC<RC> a4;
TF<F> a5;
} // namespace qualifiers
