// RUN: %S/Inputs/verify.py %s -std=c++20
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
// Packs that nothing expands, and expansions without a pack.
void w(...); template <class... T> struct V {}; template <class T> struct S { static int k; }; template <template<class> class> struct TT {};
template <class... T> void a(T... t) { t; } // expected-error {{expression contains unexpanded parameter pack 't'}}
template <class... T> void b(T... t) { w(t); } // expected-error {{expression contains unexpanded parameter pack 't'}}
template <class... T> void c(T... t) { T x; } // expected-error {{declaration type contains unexpanded parameter pack 'T'}}
template <class... T> void d(T... t) { w(t...), w(S<T>::k...); w(sizeof...(T), sizeof(t)...); int q[] = {t...}; int r[] = {t}; } // expected-error {{initializer contains unexpanded parameter pack 't'}}
template <class... T> void e(T... t) { S<T> x; } // expected-error {{declaration type contains unexpanded parameter pack 'T'}}
template <class... T> void f(T... t) { return t; } // expected-error {{expression contains unexpanded parameter pack 't'}}
template <class... T> void g(T... t) { if (t) w(1); while (t) {} for (T y;;) {} } // expected-error {{declaration type contains unexpanded parameter pack 'T'}} expected-error 2 {{expression contains unexpanded parameter pack 't'}}
template <class... T> void h(T... t) { V<T...> v; V<T> v2; V<S<T>...> v3; } // expected-error {{declaration type contains unexpanded parameter pack 'T'}}
template <class... T> void i(T... t) { ((t), ...); (t + ...); (w(t), ...); (w(t...) , ..., 1); } // expected-error {{pack expansion does not contain any unexpanded parameter packs}}
template <class... T> void j(T... t) { auto l = [&] { return t; }; auto m = [&] { return (t + ...); }; w([&] { return t; }...); w([&] { t; }() ...); } // expected-error {{initializer contains unexpanded parameter pack 't'}}
template <class... T> void k(T... t) { using A = T; typedef S<T> B; struct Q : S<T>... { T z; }; } // expected-error {{data member type contains unexpanded parameter pack 'T'}} expected-error 2 {{declaration type contains unexpanded parameter pack 'T'}}
template <class... T> void l(T... t) { static_assert(sizeof(T) > 1); static_assert((sizeof(T) + ... + 0) > 1); } // expected-error {{static assertion contains unexpanded parameter pack 'T'}}
template <class... T> void m(T... t) { try {} catch (T x) {} } // expected-error {{exception type contains unexpanded parameter pack 'T'}}
template <class... T> void n(T... t) { switch (0) { case sizeof(T): ; } } // expected-error {{expression contains unexpanded parameter pack 'T'}}
template <int... I> void o() { int a[I]; int b[I + 1]; S<int[I]> c; int d = I; int d2(I); int d3{I}; } // expected-error 3 {{declaration type contains unexpanded parameter pack 'I'}} expected-error 3 {{initializer contains unexpanded parameter pack 'I'}}
template <class... T> struct P { T x; S<T> y; void f(T); T g(); using X = T; static_assert(sizeof(T)); friend T; }; // expected-error 2 {{data member type contains unexpanded parameter pack 'T'}} expected-error 3 {{declaration type contains unexpanded parameter pack 'T'}} expected-error {{friend declaration contains unexpanded parameter pack 'T'}} expected-error {{static assertion contains unexpanded parameter pack 'T'}}
template <class... T> struct P2 : S<T> {}; // expected-error {{base type contains unexpanded parameter pack 'T'}}
template <class... T> struct P3 { P3() : a(T()) {} int a; int b = T(); void f() { T(); } int c : sizeof(T); enum { z = sizeof(T) }; }; // expected-error {{bit-field size contains unexpanded parameter pack 'T'}} expected-error {{enumerator value contains unexpanded parameter pack 'T'}} expected-error {{expression contains unexpanded parameter pack 'T'}} expected-error 2 {{initializer contains unexpanded parameter pack 'T'}}
template <class... T> T p(); // expected-error {{declaration type contains unexpanded parameter pack 'T'}}
template <class... T> void q(T); // expected-error {{declaration type contains unexpanded parameter pack 'T'}}
template <class... T> int r = T(); // expected-error {{initializer contains unexpanded parameter pack 'T'}}
template <class... T> using U = T; // expected-error {{declaration type contains unexpanded parameter pack 'T'}}
template <class... T> void s(int = T()); // expected-error {{default argument contains unexpanded parameter pack 'T'}}
template <class... T> requires (T::x) void t1(); // expected-error {{requires clause contains unexpanded parameter pack 'T'}}
template <class... T, class U = T> void u(); // expected-error {{default argument contains unexpanded parameter pack 'T'}}
template <class... T, int U = sizeof(T)> struct u2; // expected-error {{default argument contains unexpanded parameter pack 'T'}} expected-error {{template parameter pack must be the last template parameter}}
template <class... T> struct alignas(T) v1 {}; // expected-error {{expression contains unexpanded parameter pack 'T'}}
template <class... T> void v2(T... t) { w(new int[]{t}); } // expected-error {{expression contains unexpanded parameter pack 't'}}
