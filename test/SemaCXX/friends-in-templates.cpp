// Friends that are members of instances, and friend templates in templates.
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
template <class T> struct A {
  struct B { int f(T &t) { return t.n; } static int s(T &t); }; // expected-error {{'n' is a private member of 'n12::X'}}
  struct N { int f(T &t) { return t.n; } }; // expected-error {{'n' is a private member of 'n2::X'}} // expected-error {{'n' is a private member of 'n21::X<int>'}} // expected-error {{'n' is a private member of 'n26::X<int>'}}
  int g(T &t) { return t.n; } // expected-error {{'n' is a private member of 'n3::X'}}
  template <class U> struct D {
    int f(T &t) { return t.n; } // expected-error {{'n' is a private member of 'n17::X'}}
    struct E { int f(T &t) { return t.n; } };
  };
  enum M { m = 1 };
};
template <class T> int A<T>::B::s(T &t) { return t.n; }
template <class T, class V> struct P { struct B { int f(T &t) { return t.n; } }; };
template <class T> struct A<T *> {
  struct B { int f(T &t) { return t.n; } }; // expected-error {{'n' is a private member of 'n7::X'}}
  struct Y { int f(T &t) { return t.n; } };
};
struct H { struct Q { template <class T> int f(T &t) { return t.n; } }; };
namespace n0 { class X { int n; template <class T> friend struct A<T>::B; }; int a = A<X>::B().f(*new X); }
namespace n1 { class X { int n; template <class T> friend struct A<T>::B; }; int a = A<X>::B::s(*new X); }
namespace n2 { class X { int n; template <class T> friend struct A<T>::B; }; int a = A<X>::N().f(*new X); }
namespace n3 { class X { int n; template <class T> friend struct A<T>::B; }; int a = A<X>().g(*new X); }
namespace n4 { class X { int n; template <class T> friend struct A<T *>::B; }; int a = A<X *>::B().f(*new X); }
namespace n5 { class X { int n; template <class T> friend struct A<T>::Y; }; int a = A<X *>::Y().f(*new X); }
namespace n6 { class X { int n; template <class T> friend struct A<T *>::Y; }; int a = A<X *>::Y().f(*new X); }
namespace n7 { class X { int n; template <class T> friend struct A<T *>::Y; }; int a = A<X *>::B().f(*new X); }
namespace n8 { class X { int n; template <class T> friend struct P<T, int>::B; }; int a = P<X, int>::B().f(*new X); }
namespace n9 { class X { int n; template <class T, class U> friend struct P<T, U>::B; }; int a = P<X, int>::B().f(*new X); }
namespace n10 { class X { int n; template <class T> friend struct P<T, T>::B; }; int a = P<X, X>::B().f(*new X); }
namespace n11 { class X { int n; template <class T> template <class U> friend struct A<T>::D; }; int a = A<X>::D<int>().f(*new X); }
namespace n12 { class X { int n; template <class T> template <class U> friend struct A<T>::D; }; int a = A<X>::B().f(*new X); }
namespace n13 { class X { int n; template <class T> template <class U> friend struct A<T *>::D; }; }
namespace n14 { class X { int n; template <class T> friend struct A<T>::template D<int>; }; int a = A<X>::D<int>().f(*new X); }
namespace n15 { class X { int n; template <class T> friend struct A<T>::D<int>; }; int a = A<X>::D<int>().f(*new X); }
namespace n16 { class X { int n; friend struct A<X>::D<int>; }; int a = A<X>::D<int>().f(*new X); }
namespace n17 { class X { int n; friend struct A<X>::D<int>; }; int a = A<X>::D<char>().f(*new X); }
namespace n20 { template <class Z> class X { int n; template <class T> friend struct A<T>::B; }; int a = A<X<int>>::B().f(*new X<int>); }
namespace n21 { template <class Z> class X { int n; template <class T> friend struct A<T>::B; }; int a = A<X<int>>::N().f(*new X<int>); }
namespace n22 { template <class Z> class X { int n; template <class T> friend struct A<T *>::B; }; int a = A<X<int> *>::B().f(*new X<int>); }
namespace n23 { template <class Z> class X { int n; template <class T> friend struct A<Z>::B; }; X<int> x; } // expected-error {{redefinition of 'B' as different kind of symbol}}
namespace n24 { template <class Z> class X { int n; friend struct A<X<Z>>::B; }; int a = A<X<int>>::B().f(*new X<int>); }
namespace n25 { template <class Z> class X { int n; friend struct A<X>::B; }; int a = A<X<int>>::B().f(*new X<int>); }
namespace n26 { template <class Z> class X { int n; friend struct A<X>::B; }; int a = A<X<int>>::N().f(*new X<int>); }
namespace n27 { template <class Z> class X { int n; template <class T> friend struct P<T, Z>::B; }; int a = P<X<int>, int>::B().f(*new X<int>); }
namespace n28 { template <class Z> class X { int n; template <class T> friend struct A<X>::D; }; int a = A<X<int>>::D<int>().f(*new X<int>); }
namespace n29 { template <class Z> class X { int n; friend struct A<X>::template D<int>; }; int a = A<X<int>>::D<int>().f(*new X<int>); }
namespace n30 { template <class Z> class X { int n; friend struct Z::Q; }; int a = H::Q().f(*new X<H>); }
namespace n31 { template <class Z> class X { int n; friend typename Z::Q; }; int a = H::Q().f(*new X<H>); }
namespace n32 { template <class Z> class X { int n; friend struct Z::R; }; X<H> x; } // expected-error {{no struct named 'R' in 'H'}}
namespace n33 { template <class Z> class X { int n; friend union Z::Q; }; X<H> x; } // expected-error {{use of 'Q' with tag type that does not match previous declaration}}
namespace n36 { template <class Z> using L = A<Z *>; class X { int n; template <class T> friend struct L<T>::B; }; } // expected-error {{'L<T>' does not name a class template}}
namespace n37 { class X { int n; template <class T> friend union A<T>::B; }; }
namespace n38 { class X { int n; template <class T> friend enum A<T>::M; }; }
namespace n39 { template <class Z> struct W { class X { int n; template <class T> friend struct A<T>::B; }; }; int a = A<W<int>::X>::B().f(*new W<int>::X); }
namespace n40 { template <class Z> struct W { struct B { template <class T> int f(T &t) { return t.n; } }; class X { int n; template <class T> friend struct W<T>::B; friend struct B; }; }; int a = W<char>::B().f(*new W<int>::X); }
namespace n41 { template <class Z> struct W { struct B { template <class T> int f(T &t) { return t.n; } }; class X { int n; friend struct W::B; }; }; int a = W<int>::B().f(*new W<int>::X); }
namespace n42 { template <class Z> struct W { struct B { template <class T> int f(T &t) { return t.n; } }; class X { int n; friend struct W::B; }; }; int a = W<char>::B().f(*new W<int>::X); } // expected-error {{'n' is a private member of 'n42::W<int>::X'}}
// It is the member It of E; a friend of a template without an instance is not compared.
namespace n43 { template <class T> struct E { template <bool> class It; }; template <class T> template <bool B> class E<T>::It { template <bool> friend class It; int i; public: int f(It<!B> &x) { return x.i; } }; template <class T> struct S { template <class, class> friend struct It; }; S<int> s; E<int>::It<true> a; E<int>::It<false> b; int i = a.f(b); }
namespace n44 { template <class T> struct U { template <bool> friend class It; }; template <class T> struct S { template <class, class> friend struct It; }; S<int> s; }
namespace n45 { template <class T> struct U { template <bool> friend class It; }; template <class T> struct S { template <class, class> friend struct It; }; S<int> s; S<char> t; U<int> u; } // expected-error {{too few template parameters in template redeclaration}}
