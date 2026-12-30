// Packs that something around them expands. All of it is valid.
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
// expected-no-diagnostics
typedef decltype(sizeof(0)) size_t;
void w(...);
template <class... T> struct V { static constexpr int n = sizeof...(T); };
template <class T> struct S { static constexpr int k = 1; using type = T; T v; };
template <class T, class U> struct P { T a; U b; };
template <class T> concept Any = true;
template <class T, class U> concept Same = __is_same(T, U);
template <class T, class... U> concept OneOf = (Same<T, U> || ...);
template <class... T> void a(T... t) {
  w(t...); w(S<T>::k...); w(sizeof(T)...); w(static_cast<int>(t)...);
  w([t] { return t; }()...); w([&] { return t; }()...); w([x = t] { return x; }()...); w([&](T u) { return u + t; }(t)...);
  w([=]<class Q>(Q q) { return q + t; }(t)...);
  ([&] { T x = t; S<T> y{x}; using A = T; A z = y.v; w(x, z); struct L { T m; void f() { T n; (void)n; } }; L l; w(l.m); }(), ...);
  ([&] { for (T i = 0; i < t; ++i) if (t) return t; else while (t) break; return t; }(), ...);
  ([&] { ([&] { w(t, sizeof(T)); }()); }(), ...);
  auto all = [...xs = t] { return (xs + ... + 0); }; w(all());
  auto ref = [&...xs = t] { return (xs + ... + 0); }; w(ref());
  auto cap = [t...] { return (t + ... + 0); }; w(cap());
  auto cap2 = [&t...] { return (t + ... + 0); }; w(cap2());
  long long arr[] = {(long long)t...}; int arr2[] = {(w(t), 0)...}; (void)arr, (void)arr2;
  w(new T(t)...); w(new S<T>{t}...); w((T *)0 ...); w(alignof(T)...);
  static_assert((sizeof(T) + ... + 0) >= 0);
  if ((t && ...)) w(); while ((t, ..., false)) {}
  V<T...> v1; V<S<T>...> v2; V<P<T, S<T>>...> v3; V<V<T...>, T...> v4; V<T (*)(T)...> v5; V<T[3]...> v6; V<decltype(t)...> v7; w(v1.n, v2.n, v3.n, v4.n, v5.n, v6.n, v7.n);
  V<void(T...)> v8; V<void (*)(T..., ...)> v9; void (*fp)(T...) = 0; w(v8.n, v9.n, fp);
  w(requires { t; }...); w((requires(T q) { q + t; { t } -> Any; typename S<T>::type; requires Any<T>; } && ...));
  w((Any<T> && ...)); w(OneOf<T, T...>...); w(noexcept(T())...); w(__is_same(T, int)...);
  (void)((t = 1), ...); w(({ int zz = 1; zz; }), t...);
  w(P<T, T>{t, t}.a...); w((t ? t : t)...); w(-t...); w(t++...); w((&t)...); w(sizeof t...);
  w([](T... u) { return sizeof...(u); }(t...)); w([](auto... u) { return (u + ... + 0); }(t...));
  w([](T *...u) { return sizeof...(u); }(&t...));
  w([]<class... Q>(Q... q) { return V<Q...>::n + V<T..., Q...>::n; }(t...));
}
template <class... T> struct M : S<T>... { M() : S<T>{T()}... {} M(int, T... t) : S<T>{t}... {} void f(T... t, int = sizeof...(T)) noexcept((noexcept(T()) && ...)) {} int z = sizeof...(T); int bit : sizeof...(T) + 1; enum { e = sizeof...(T) }; template <T... N> struct In {}; template <class... U> struct In2 { V<P<T, U>...> v; }; };
template <int... I> struct Ix { static constexpr int sum = (I + ... + 0); static constexpr int a[] = {I..., 0}; template <class... T> static V<P<S<T>, Ix<I>>...> f(T...); };
template <class... T> struct TT { template <template <T> class... X> struct In {}; template <template <T, int> class ...> struct In2; template <Same<T>... U> void g(U...); };
template <class... T> requires (Any<T> && ...) void r1(T...) requires ((sizeof(T) > 0) && ...) {}
template <Any... T> auto r2(T... t) -> V<T...> { return {}; }
void r3(Any auto... x) { w(x...); }
template <class T, class... U> struct Rec : Rec<U...> { T t; }; template <class T> struct Rec<T> { T t; };
template <class... T> struct Sp; template <class... T> struct Sp<V<T...>> {}; template <class... T, class... U> struct Sp<V<T...>, V<U...>> { V<P<T, U>...> x; };
template <class R, class... A> struct Fn; template <class R, class... A> struct Fn<R(A...)> { R (*f)(A...); R operator()(A... a) const { return f(static_cast<A &&>(a)...); } };
template <class... T> using Al1 = V<T...>; template <class... T> using Al2 = V<Al1<T, T>...>; template <class... T> using Al3 = V<Al1<T...>, T...>;
template <class... T> constexpr int vt = (S<T>::k + ... + 0); template <class... T> constexpr bool vb[] = {(sizeof(T) > 1)..., true};
template <class... T> void ex() { try { } catch (S<V<T...>> &) { } switch (0) { case sizeof...(T): ; } }
template <class... T> decltype(auto) dd(T &&...t) { return w(static_cast<T &&>(t)...); }
template <class... T> auto nest(T... t) { return [=](auto... u) { return [=](auto... v) { return (t + ... + 0) + (u + ... + 0) + (v + ... + 0); }; }; }
template <class... Fs> struct Ov : Fs... { using Fs::operator()...; }; template <class... Fs> Ov(Fs...) -> Ov<Fs...>;
template <class... A> void bodies(A... a) { w([&] { static int q = 0; (void)q; return a; }()...); }
template <size_t... I, class... T> void idx(V<T...>, T... t) { w((I + t)...); ((w(I, t), w(t)), ...); int x[] = {[&] { return I; }()...}; (void)x; }
template <class... T> void deflt(T... t) { auto l = [](auto x = V<T...>::n) {}; w([](T x = T()) { return x; }(t)...); (void)l; }
template <class... T> void explicitly(T... t) { w(t.template f<T>()...); w(t.~T()...); w(t->x...); w(t[0]...); w(T::y...); w(T::template z<T>...); w(typename T::q()...); w(typename T::q{t}...); }
template <template <class> class... X> void ttp() { V<X<int>...> v; w(v.n); w(X<int>::k...); }
template <class... T> struct Fr { template <class... U> friend struct Fr; friend void ff(Fr<T...>); };
template <class... T> void attr(T... t) { [[maybe_unused]] int x = (t + ... + 0); [[assume(true)]]; }
template <int... N> void arrs() { V<int[N]...> v; V<int (*)[N]...> v2; w(sizeof(int[N])...); w(v.n, v2.n); }
template <class... T> int early(T... t) { return [&]() -> int { return (0 + ... + t); }() + [](int n = sizeof...(T)) { return n; }(); }
int main() { a(1, 2L, 3); M<int, long> m; m.f(1, 2); M<int, long> m2(1, 2, 3); w(Ix<1, 2>::sum); ex<int>(); nest(1, 2)(3)(4); Ov o{[](int) {}, [](long) {}}; o(1); w(vt<int, long>); ttp<S>(); arrs<1, 2>(); early(1, 2); deflt(1, 2); r1(1); r2(1, 2); r3(1); idx<0, 1>(V<int, long>(), 1, 2L); dd(1); attr(1); bodies(1, 2); }
template <int... x> struct Ints {}; template <class T, class U> concept C = true;
template <int... xs> int la(int y) { return (w([]<decltype(xs) xx = 1>(auto... ys) { return (ys + ...); }, y) + ...); }
template <int... xs> int lb(int y) { return (w([]<int xx = xs>(auto... ys) { return (ys + ...); }, y) + ...); }
template <int... xs> int lc(int y) { return (w([]<class = Ints<xs>>(auto... ys) { return (ys + ...); }, y) + ...); }
template <class... T> int ld(int y) { return w([](C<T> auto v) { return v; }...); }
template <class... T> int le(int y) { return w([]<C<T> V>(V v) { return v; }...); }
template <class... T> int lf(int y) { return w([](T v) { return v; }...); }
template <class... T> int lg(int y) { return w([](auto v) -> T { return v; }...); }
template <class... T> int lh(int y) { return w([](auto v) requires C<T, int> { return v; }...); }
template <class... T> int li(int y) { return w([](auto v) noexcept(sizeof(T) > 1) { return v; }...); }
template <class... T> int lj(int y) { return w([]<class U>(U v) requires C<T, int> { return v; }...); }
template <class... T> int lk(int y) { return w([]<class U> requires C<T, int> (U v) { return v; }...); }
template <class... T> int ll(int y) { return w([](int v = sizeof(T)) { return v; }...); }
template <class... T> int lm(int y) { return w([]<template <T> class X>(X<1> v) { return v; }...); }
template <class... T> int ln(int y) { return w([](C<T> auto *v, auto &&...u) { return v; }...); }
