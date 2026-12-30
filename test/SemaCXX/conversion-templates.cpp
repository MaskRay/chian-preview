// RUN: %S/Inputs/verify.py %s -std=c++17
// Conversion templates of a class and its bases
template<class T> struct P {};
struct A { template<class T> operator T*(); template<class T> operator P<T>(); };
struct B : A { template<class T> operator T*(); template<class T, class U = int> operator P<T>(); };
struct C { template<class T> operator P<T>(); };
struct D : A, C {};
struct E : A { template<class T> operator T(); };
int *p = B();
P<int> q = B();
P<int> r = D(); // ambiguous // expected-error {{conversion from 'D' to 'P<int>' is ambiguous}}
int *s = E();
P<char> t = E();
template<class X> struct F { template<class T> operator T*(); template<class T, class U> operator P<T U::*>(); };
template<class X, class Y> struct G : F<Y> { template<class T> operator T*(); template<class T, class U> operator P<T U::*>();};
int *v = G<int, char>();
P<int A::*> w = G<int, char>();
