// RUN: %S/Inputs/verify.py %s -std=c++20
// Packs whose length an outer pack gives.
template<class ...T> struct A { template<T ...N> struct B { static constexpr int n = sizeof...(N); }; };
int x = A<int, char>::B<1, 'a'>::n;
template<class ...T> struct A1 { template<T ...N> struct B { static constexpr int n = (N + ... + 0); }; };
int x1 = A1<int, char>::B<1, 'a'>::n;
template<class ...T> struct A2 { template<T ...N, class U> static constexpr int f(U u) { return sizeof(U) + (N + ... + 0); } template <T *...P> struct Q {}; };
static_assert(A2<int, char>::f<1, 'a'>(1.0) == 8 + 1 + 97); static_assert(A2<>::f(1.0) == 8);
int gi; char gc; A2<int, char>::Q<&gi, &gc> q;
A2<int, char>::Q<&gi> q1; // expected-error {{too few template arguments for class template 'Q'}}
A2<>::Q<> q4;
