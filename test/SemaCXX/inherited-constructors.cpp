// Which constructors a class can inherit, and which of them can be called.
// RUN: %S/Inputs/verify.py %s -std=c++20
struct L { L(int) {} }; struct R { R(int) {} }; struct NoD { ~NoD() = delete; }; struct Ok { Ok(); };
struct P { template <class T> P(T) {} }; struct LC { constexpr LC(int) {} }; struct NC { NC(); };
template <class T> concept C = requires { T(1); };
// Constraints only compare constructors of the same class.
namespace constraints {
template <class T> concept Small = sizeof(T) <= 4;
template <class T> struct A1 { int v; constexpr A1(T) requires Small<T> : v(1) {} constexpr A1() : v(0) {} };
template <class T> struct A2 { constexpr A2(T) {} constexpr A2() {} };
template <class T> struct B : A1<T>, A2<T> { using A1<T>::A1; using A2<T>::A2; };
static_assert(!__is_constructible(B<int>, int) && __is_constructible(B<long>, long));
template <class T> struct D : A1<T> { using A1<T>::A1; constexpr D(T) {} };
static_assert(D<int>(1).v == 0);
}
namespace n0 { struct D : L, R { using L::L; }; static_assert(!C<D>); D d(1); } // expected-error {{constructor inherited by '}}
namespace n1 { struct D : L, Ok { using L::L; }; static_assert(C<D>); D d(1); }
namespace n2 { struct D : L { using L::L; const int x; }; static_assert(!C<D>); D d(1); } // expected-error {{constructor inherited by '}}
namespace n3 { struct D : L { using L::L; const int x = 1; }; static_assert(C<D>); D d(1); }
namespace n4 { struct D : L { using L::L; int &x; }; static_assert(!C<D>); D d(1); } // expected-error {{constructor inherited by '}}
namespace n5 { struct D : L { using L::L; R r; }; static_assert(!C<D>); D d(1); } // expected-error {{constructor inherited by '}}
namespace n6 { struct D : L { using L::L; R r = 1; }; static_assert(C<D>); D d(1); }
namespace n7 { struct D : L { using L::L; R r[2]; }; static_assert(!C<D>); D d(1); } // expected-error {{constructor inherited by '}}
namespace n8 { struct D : L { using L::L; NoD r; }; static_assert(!C<D>); }
namespace n9 { struct D : L { using L::L; union { int x; R r; }; }; static_assert(!C<D>); }
namespace n10 { struct D : L { using L::L; union { int x; int y; }; }; static_assert(C<D>); }
namespace n11 { struct D : P { using P::P; R r; }; static_assert(!C<D>); D d(1); } // expected-error {{constructor inherited by '}}
namespace n12 { struct D : P { using P::P; int r; }; static_assert(C<D>); D d(1); }
namespace n13 { struct D : P, R { using P::P; }; static_assert(!C<D>); D d(1); } // expected-error {{constructor inherited by '}}
namespace n14 { struct D : virtual L { using L::L; }; static_assert(C<D>); D d(1); }
namespace n15 { struct D : virtual L { using L::L; }; struct E : D { using D::D; }; static_assert(!C<E>); E d(1); } // expected-error {{static assertion failed}}
namespace n16 { struct D : virtual L { using L::L; virtual void f() = 0; }; struct E : D { E() : L(1), D(1) {} void f(); }; E e; }
namespace n17 { struct D : virtual R, L { using L::L; }; static_assert(!C<D>); }
namespace n18 { struct D : virtual R, L { using L::L; virtual void f() = 0; }; struct E : D { E() : R(1), D(1) {} void f(); }; E e; }
namespace n19 { struct D : L, R { using L::L; using R::R; }; static_assert(!C<D>); }
namespace n20 { struct L2 { L2(char *); }; struct D : L2, Ok { using L2::L2; using Ok::Ok; D(int); }; static_assert(C<D>); D d((char *)0); }
namespace n21 { struct D : L { using L::L; D(int, int); R r; }; static_assert(!C<D>); D d(1); } // expected-error {{constructor inherited by '}}
namespace n22 { struct D : L { using L::L; D(int); R r; }; static_assert(C<D>); D d(1); }
namespace n23 { struct X { X(int) = delete; }; struct D : X { using X::X; }; static_assert(!C<D>); D d(1); } // expected-error {{call to deleted constructor of '}}
namespace n24 { struct D : L { using L::L; R r; }; void f(D); void f(...); void g() { f(1); } } // expected-error {{constructor inherited by '}}
namespace n25 { struct D : L { using L::L; R r; }; void f(D); void g() { f(1); } } // expected-error {{constructor inherited by '}}
namespace n26 { struct D : LC { using LC::LC; }; constexpr D d(1); }
namespace n27 { struct D : LC { using LC::LC; NC n; }; constexpr D d(1); } // expected-error {{constexpr variable}}
namespace n28 { struct D : LC { using LC::LC; NC n; }; D d(1); }
namespace n30 { struct D : LC { using LC::LC; int x = 1; }; constexpr D d(1); static_assert(d.x == 1); }
namespace n31 { struct D : LC { using LC::LC; Ok x = Ok(); }; constinit D d(1); } // expected-error {{variable does not have a constant initializer}}
namespace n32 { template <class T> struct D : L { using L::L; T r; }; static_assert(!C<D<R>>); static_assert(C<D<int>>); D<Ok> d(1); D<R> e(1); } // expected-error {{constructor inherited by '}}
namespace n33 { template <class T> struct D : T { using T::T; T r; }; static_assert(!C<D<R>>); static_assert(!C<D<P>>); }
namespace n34 { template <class T> struct D : T { using T::T; T r = 1; }; static_assert(C<D<R>>); static_assert(C<D<P>>); }
namespace n35 { struct Q { private: ~Q(); }; struct D : L { using L::L; Q q; }; static_assert(!C<D>); }
namespace n36 { struct Q { protected: Q(int); }; struct D : Q { using Q::Q; }; static_assert(!C<D>); D d(1); } // expected-error {{calling a protected constructor of class 'n36::Q'}}
namespace n37 { struct Q { protected: Q(int); friend struct D; }; struct D : Q { using Q::Q; }; static_assert(!C<D>); }
namespace n38 { struct Q { Q(int = 1); }; struct D : Q { using Q::Q; }; static_assert(C<D>); D d; }
namespace n39 { struct Q { Q(int = 1); }; struct D : Q, R { using Q::Q; }; static_assert(!C<D>); D d; } // expected-error {{call to implicitly-deleted default constructor of '}}
namespace n40 { struct A { A(int, char * = 0); A(int, int = 0); }; A a(1); static_assert(!C<A>); A b = 1; A c{1}; A d = {1}; } // expected-error 3 {{call to constructor of '}} // expected-error {{conversion from 'int' to '}}
namespace n41 { struct V { V(int); }; struct V1 : virtual V { using V::V; }; struct V2 : virtual V { using V::V; }; struct D : V1, V2 { using V1::V1; using V2::V2; }; D d(1); }
namespace n43 { struct V { template <class T> V(T); }; struct W { template <class T> W(T); }; struct D : V, W { using V::V; using W::W; }; D d(1); } // expected-error {{call to constructor of '}}

// One constructor for several parts of the object.
namespace several_parts {
struct A { A(int); };
struct B : A { using A::A; };
struct C1 : B { using B::B; };
struct C2 : B { using B::B; };
struct D : C1, C2 {
  using C1::C1;
  using C2::C2;
};
D d(0); // expected-error {{constructor of 'A' inherited from multiple base class subobjects}}
struct V1 : virtual B { using B::B; };
struct V2 : virtual B { using B::B; };
struct E : V1, V2 {
  using V1::V1;
  using V2::V2;
};
E e(0);
// Nothing uses it.
struct F : C1, C2 {
  using C1::C1;
  using C2::C2;
};
} // namespace several_parts
// A constructor template of the class hides the same one of the base.
namespace hidden_templates {
template <class T> concept Small = sizeof(T) <= 4;
struct A { template <class T> A(T); template <class T> A(T, int) requires Small<T>; };
struct B : A { using A::A; template <class T> explicit B(T); template <class T> explicit B(T, int) requires Small<T>; };
static_assert(!__is_convertible(int, B) && __is_constructible(B, int));
B b = {1, 2}; // expected-error {{chosen constructor is explicit in copy-initialization}}
struct D : A { using A::A; template <class T> explicit D(T) requires Small<T>; template <class T> explicit D(T, int); };
static_assert(__is_convertible(long, D));
D d = {1, 2};
template <class T> struct F { F(T) requires Small<T>; };
template <class T> struct G : F<T> { using F<T>::F; explicit G(T) requires Small<T>; };
template <class T> struct H : F<T> { using F<T>::F; explicit H(T); };
static_assert(!__is_convertible(int, G<int>) && __is_convertible(int, H<int>) && !__is_convertible(long, H<long>));
}
namespace several_subobjects {
struct B : L { using L::L; }; struct D : L, B { using L::L; using B::B; D(); };
static_assert(!__is_constructible(D, int));
// Also if a base has the two subobjects.
struct B1 : L { using L::L; }; struct B2 : L { using L::L; }; struct F : B1, B2 { using B1::B1; using B2::B2; F(); }; struct G : F { using F::F; }; struct H : G { using G::G; };
#ifdef __lamvil__
// clang only looks at the last class.
static_assert(!C<G> && !C<H>);
#endif
struct V1 : virtual L { using L::L; }; struct V2 : virtual L { using L::L; }; struct E : V1, V2 { using V1::V1; using V2::V2; E(); };
static_assert(__is_constructible(E, int));
}
// A template can be a default constructor: of the class, so that it gets no implicit one, or of the base.
namespace default_templates {
struct A { A(int); protected: A(); };
struct B : A { using A::A; template <class... T> B(T...); };
struct D : A { using A::A; template <class T> D(T, T); };
static_assert(!__is_constructible(B) && __is_constructible(D));
B b; // expected-error {{calling a protected constructor of class}}
struct E { protected: template <class... T> explicit E(T...); };
struct F : E { using E::E; F(int *); };
static_assert(__is_constructible(F) && !__is_constructible(F, int));
F f = {};
}
namespace virtual_bases {
struct A { A(); A(int) noexcept; }; struct B : virtual A { using A::A; }; struct D : B { using B::B; };
static_assert(noexcept(B(1)) && noexcept(D(1)) && !noexcept(D()));
}
namespace several_templates {
struct A { template <class T> A(T); template <class T> A(T, T); };
struct V1 : virtual A { using A::A; }; struct V2 : virtual A { using A::A; }; struct D : V1, V2 { using V1::V1; using V2::V2; }; struct E : D { using D::D; };
D d(1); E e(1, 2);
struct B1 : A { using A::A; }; struct B2 : A { using A::A; }; struct F : B1, B2 { using B1::B1; using B2::B2; F(); };
static_assert(!__is_constructible(F, int));
}
namespace default_exceptions {
struct A { A(int = 1) noexcept; }; struct B : A { using A::A; template <class... T> B(T...); }; struct D : B {}; struct E { B b; E() = default; };
static_assert(noexcept(B()) && noexcept(D()) && noexcept(E()));
struct F { F(int = 1); }; struct G : F { using F::F; template <class... T> G(T...) noexcept; }; struct H : G {};
static_assert(!noexcept(G()) && !noexcept(H()));
}
namespace constrained_defaults {
struct A { int v; constexpr A() : v(1) {} constexpr A(int *) : v(2) {} };
template <class X> struct B : A { using A::A; constexpr B() requires (sizeof(X) == 4) : A(nullptr) {} };
static_assert(B<int>().v == 2 && B<char>().v == 1);
template <class X> struct D : A { using A::A; constexpr D(int = 1) requires (sizeof(X) == 4) : A(nullptr) {} };
static_assert(D<int>().v == 2 && D<char>().v == 1);
template <class X> struct E : A { using A::A; int w; E() requires (sizeof(X) == 4) = default; };
static_assert(E<int>().w == 0);
#ifdef __lamvil__
// clang zeroes the object at run time, but not in constant expressions.
static_assert(E<char>().w == 0);
#endif
}
// The inherited A() and A(int) are equally good, so that no class can use B().
namespace ambiguous_defaults {
struct A { A(); A(int = 1); };
struct B : A { using A::A; template <class... T> B(T...); };
struct D : B {}; struct E { B b; }; struct F : B, L { using L::L; };
static_assert(!__is_constructible(B) && !__is_constructible(D) && !__is_constructible(E) && !__is_constructible(F, int));
}
