// RUN: %S/Inputs/verify.py %s -std=c++20
// Members of member templates of an instance
template<class T> struct A { template<class U> struct B { void h(U); template<class V> int k(V); static int s; struct N; }; };
template<class T> template<class U> void A<T>::B<U>::h(U) {}
template<> template<class U> void A<int>::B<U>::h(U) { static_assert(sizeof(U) == 1); } // expected-error {{out-of-line definition of 'h' from}}
template<> template<class U> template<class V> int A<int>::B<U>::k(V) { return 7; } // expected-error {{out-of-line definition of 'k' from}}
template<> template<class U> int A<int>::B<U>::s = 5; // expected-error {{out-of-line definition of 's' from}}
