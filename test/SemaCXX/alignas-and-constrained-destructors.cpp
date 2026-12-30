// RUN: %S/Inputs/verify.py %s -std=c++20
// Alignments that are too small, destructors with constraints
template <int N> struct A { ~A() requires(N != 0); ~A() requires(N == 1); }; // expected-error {{destructor of class 'A<1>' is ambiguous}} expected-error {{no viable destructor found for class 'A<0>}}
A<0> a0; A<1> a1; A<2> a2;
template <int N> concept C1 = N > 0; template <int N> concept C2 = N > 1;
extern int calls;
template <int N> struct C { ~C() { calls = 1; } ~C() requires C1<N> { calls = 2; } ~C() requires(C1<N> && C2<N>) = delete; };
C<0> c0; C<1> c1; C<2> c2; // expected-error {{attempt to use a deleted function}}
alignas(1) auto z = 1;  // expected-error {{requested alignment is less than minimum alignment of 4 for type 'int}}
struct alignas(2) S2 { int n; }; struct alignas(2) S4 : S2 {}; // expected-error {{requested alignment is less than minimum alignment of 4 for type 'S2}} expected-error {{requested alignment is less than minimum alignment of 4 for type 'S4}}
template<int N, typename T> void f() { alignas(N) T v; } template void f<1, char>(); template void f<1, int>(); // expected-error {{requested alignment is less than minimum alignment of 4 for type 'int}}
