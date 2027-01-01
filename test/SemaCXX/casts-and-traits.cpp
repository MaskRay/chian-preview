// Constructions and casts that are errors, in SFINAE; traits of classes; what noexcept says about typeid.
// RUN: %S/Inputs/verify.py %s -std=c++17
// expected-no-diagnostics
#include <initializer_list>
#include <typeinfo>
template <class T> T &&declval();
template <class T, class = decltype(T())> char f(int); template <class> char (&f(...))[2];
template <class T, class = decltype(T{})> char g(int); template <class> char (&g(...))[2];
template <class T, class U, class = decltype(T{declval<U>()})> char h(int); template <class, class> char (&h(...))[2];
template <class T, class U, class = decltype(T(declval<U>()))> char k(int); template <class, class> char (&k(...))[2];
template <class T, class U, class = decltype(static_cast<T>(declval<U>()))> char s(int); template <class, class> char (&s(...))[2];
template <class T, class = decltype(::new T())> char n(int); template <class> char (&n(...))[2];
#define NO(X) static_assert(sizeof(X(0)) == 2, #X)
#define YES(X) static_assert(sizeof(X(0)) == 1, #X)
struct B2 { B2(...); }; struct DD { DD() = default; ~DD() = delete; }; struct Abs { virtual ~Abs() = 0; }; struct B {}; struct D : private B {};
NO(f<int[]>); NO(f<int[3]>); NO(f<B2[2]>); NO(f<int &>); NO(f<void()>); NO(f<Abs>); NO(f<DD>); YES(f<int>); YES(f<void>);
NO(g<DD>); NO(g<DD[2]>); NO(g<Abs>); YES(g<int[2]>); NO(g<int &>); NO(g<void()>);
NO((h<B, D>)); NO((h<D, B>)); NO((h<B *, D *>)); NO((h<D *, B *>)); NO((h<B &, D &>)); NO((h<D &, B &>));
NO((s<B &, D &>)); NO((s<D *, B *>)); NO((s<B *, D *>)); NO((k<B, D>)); NO((s<B, D>));
NO(n<Abs>); NO(n<DD &>); NO(n<void>); YES(n<int>);
enum F : bool { No, Yes }; struct S { constexpr operator F() const { return Yes; } operator bool() = delete; }; template <class T> struct A { enum E : T { Z, O }; };
static_assert(static_cast<F>(2) == Yes, "2"); static_assert(static_cast<F>(-1) == Yes, "-1"); static_assert((F)2 == Yes, "c"); static_assert(static_cast<F>(0.5) == Yes, "0.5"); static_assert(static_cast<F>(S{}) == Yes, "S");
static_assert(static_cast<A<bool>::E>(6) == A<bool>::O, "A"); static_assert(static_cast<A<char>::E>(6) == 6, "char");
Abs *ap; B *bp; static_assert(!noexcept(typeid(*ap)), "typeid"); static_assert(noexcept(typeid(*bp)), "typeid2"); static_assert(noexcept(typeid(ap)), "typeid3"); 
using Arr = int[2]; static_assert(__is_same(decltype((Arr{0})[0]), int &&), "xvalue 1"); static_assert(__is_same(decltype(0[Arr{0}]), int &&), "xvalue 2"); static_assert(__is_same(decltype(Arr{0}[0]), int &&), "xvalue 3");
struct U { int i : 24; int : 8; }; struct V { int : 24; int j : 8; }; struct W { int i; int : 0; int j; }; struct X { int i : 24, j : 8; };
static_assert(!__has_unique_object_representations(U), "u"); static_assert(!__has_unique_object_representations(V), "v"); static_assert(__has_unique_object_representations(W), "w"); static_assert(__has_unique_object_representations(X), "x");
struct A1 { A1(int) = delete; }; struct A2 { template <class T> A2(T) = delete; }; template <class U> struct A3 { A3(U) = delete; }; template <class U> struct A4 { template <class T> A4(T, U) = delete; }; template <class U> struct A5 { A5(U); };
static_assert(__is_aggregate(A1), "a1"); static_assert(__is_aggregate(A2), "a2"); static_assert(__is_aggregate(A3<int>), "a3"); static_assert(__is_aggregate(A4<int>), "a4"); static_assert(!__is_aggregate(A5<int>), "a5");
struct E1 {}; struct E2 {}; struct S1 { [[no_unique_address]] E1 e; }; struct S2 : S1 { [[no_unique_address]] E2 e; }; struct S3 : S1 {}; struct S4 : S3 { int i; }; static_assert(__is_standard_layout(S1), "s1"); static_assert(!__is_standard_layout(S2), "s2"); static_assert(__is_standard_layout(S3), "s3"); static_assert(!__is_standard_layout(S4), "s4");
NO((s<D &, B &>)); NO((s<D &&, B>)); struct Q : B {}; YES((s<Q *, B *>)); YES((s<Q &, B &>)); static_assert(sizeof((D *)(B *)0) == 8, ""); extern Abs &rr; static_assert(noexcept(typeid(rr)), "typeid ref");
DD *pd = new DD(); struct P0 { ~P0() = delete; int x; }; P0 *pp = new P0{3}; 

// (A()) is a value in front of an operator that is never unary, not the type of a function.
namespace values_in_parentheses {
struct A {
  int d;
  int operator->*(int A::*);
  A &operator+=(int);
  A &operator>>=(int);
};
int a = (A()).*&A::d, b = (A())->*&A::d;
void f() {
  (A()) += 1;
  (A()) >>= 1;
}
template <class T> int g() { return (T()).*&T::d; }
int c = g<A>();
} // namespace values_in_parentheses
