// RUN: %S/Inputs/verify.py %s -std=c++20
// The values and packs in parameters of template template arguments.
template <template <class, class...> class P> struct S1 {}; // expected-error {{template argument for non-type template parameter must be an expression}}
template <template <int> class P> struct S3 {}; // expected-error {{conversion from 'int' to 'int *' is not allowed in a converted constant expression}} expected-error {{non-type parameter of template template parameter cannot be narrowed from type 'int' to 'bool}} expected-error {{non-type parameter of template template parameter cannot be narrowed from type 'int' to 'char}} expected-error {{template argument for template type parameter must be a type}} expected-error {{value of type 'int' is not implicitly convertible to 'E}} expected-error {{value of type 'int' is not implicitly convertible to 'F}} expected-error {{value of type 'int' is not implicitly convertible to 'int &}}
template <template <long> class P> struct S4 {}; // expected-error {{non-type parameter of template template parameter cannot be narrowed from type 'long' to 'int}}
template <template <int *> class P> struct S5 {}; // expected-error {{conversion from 'int *' to 'bool' is not allowed in a converted constant expression}} expected-error {{value of type 'int *' is not implicitly convertible to 'int}}
template <template <auto *> class P> struct S6 {};
template <template <class, int...> class P> struct S7 {}; // expected-error {{template argument for template type parameter must be a type}}
template <template <class T, T *> class P> struct S8 {};
enum E { x };
enum class F { y };
template <template <E> class P> struct S9 {};
template <template <F> class P> struct S10 {}; // expected-error {{value of type 'F' is not implicitly convertible to 'int}}
template <template <class, class, class...> class P> struct S11 {};
template <template <class, class> class P> struct S12 {};
template <template <auto...> class P> struct S13 {}; // expected-error {{template argument for template type parameter must be a type}}
template <class> struct A1 {};
template <class, class> struct A2 {};
template <class, int> struct A3 {};
template <int> struct A4 {};
template <long> struct A5 {};
template <int *> struct A6 {};
template <E> struct A7 {};
template <F> struct A8 {};
template <class, class = int, class = int> struct A9 {};
template <class, class...> struct A10 {};
template <const int *> struct A11 {};
template <char> struct A12 {};
template <bool> struct A13 {};
template <int &> struct A14 {};
template <template <class> class...> struct A16 {};
template <int, class...> struct A17 {};
template <decltype(auto)> struct A18 {};
S1<A1> a1;
S1<A2> a2;
S1<A3> a3;
S1<A9> a4;
S1<A10> a5;
S3<A5> c1;
S3<A6> c2;
S3<A7> c3;
S3<A8> c4;
S3<A12> c5;
S3<A13> c6;
S3<A14> c7;
S3<A18> c8;
S4<A4> d1;
S4<A5> d2;
S5<A4> e1;
S5<A11> e2;
S5<A13> e3;
S6<A6> f1;
S6<A4> f2;
S7<A3> g1;
S7<A1> g2;
S7<A2> g3;
S8<A15> h1; // expected-error {{use of undeclared identifier 'A15}}
S9<A4> i1;
S9<A7> i2;
S10<A4> j1;
S10<A8> j2;
S11<A1> k1; // expected-error {{too many template arguments for class template 'A1}}
S11<A2> k2;
S11<A9> k3;
S11<A10> k4;
S12<A15> l1; // expected-error {{use of undeclared identifier 'A15}}
S13<A4> m1;
S13<A8> m2;
S13<A1> m3;
template <template <class, class> class P> struct W {
  S1<P> a;
  S3<P> c;
  S12<P> d;
  P<int, char> e;
  P<int> f; // expected-error {{too few template arguments for}}
  P<int, 3> g; // expected-error {{template argument for template type parameter must be a type}}
  P<int, int, int> h; // expected-error {{too many template arguments for}}
};
W<A2> w;
