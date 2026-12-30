// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
// Each element of a pack in a lambda that is expanded.
// expected-no-diagnostics
template <class T, class U> constexpr bool same = false; template <class T> constexpr bool same<T, T> = true;
template <class T, class U> concept C = same<T, U>;
template <class... F> constexpr int sum(F... f) { return (f(1) + ... + 0); }
template <class... T> constexpr int a() { return sum([](auto v) { return int(sizeof(T)) * v; }...); }
static_assert(a<char, short, int>() == 7);
template <class... T> constexpr int b() { return sum([]<class U = T>(int v) { return int(sizeof(U)) * v; }...); }
static_assert(b<char, short, int>() == 7);
template <class... T> constexpr int c() { return (sum([](C<T> auto v) { return int(sizeof(v)); }) + ...); }
static_assert(c<int, int>() == 8);
template <class... T> constexpr int d() { return sum([](auto v) -> T { return v + 255; }...); }
static_assert(d<unsigned char, short, int>() == 512);
template <class... T> constexpr int e() { return sum([](auto v) { return [](auto w) { return int(sizeof(T)) + w; }(v); }...); }
static_assert(e<char, short, int>() == 10);
template <class... T> constexpr int f() { return sum([](int) { struct L { T t; }; return int(sizeof(L)); }...); }
static_assert(f<char, short, int>() == 7);
template <class... T> constexpr int g() { return sum([](int) { enum E : T { x }; return int(sizeof(E)); }...); }
static_assert(g<char, short, int>() == 7);
template <int... I> constexpr int h() { return sum([](int) { enum { x = I }; struct L { constexpr int f() const { return I; } int b : I; }; return int(x) + L().f(); }...); }
static_assert(h<1, 2, 4>() == 14);
template <int... I> constexpr int i() { return sum([](int v) requires (I > 0) { return I * v; }...); }
static_assert(i<1, 2, 4>() == 7);
template <int... I> constexpr int j() { return sum([]<class U>(U v, int w = I) { return w * v; }...); }
static_assert(j<1, 2, 4>() == 7);
template <int... I> constexpr int k() { return sum([]<int J = I>(int v) { return J * v; }...); }
static_assert(k<1, 2, 4>() == 7);
constexpr int l(auto... x) { return sum([]<decltype(x) q = 3>(int v) { return int(sizeof(q)) * v; }...); }
static_assert(l(1, 2, 'c') == 9);
constexpr int m(auto... x) { return (sum([x](auto... y) { return (y + ...) + x; }) + ...); }
static_assert(m(1, 2, 4) == 10);
constexpr int n(auto... x) { return (sum([=](auto y) { return y + x; }) + ...); }
static_assert(n(1, 2, 4) == 10);
constexpr int o(auto... x) { return sum([x](auto y) { return [=](auto z) { return y + x + z; }(1); }...); }
static_assert(o(1, 2, 4) == 13);
template <class... T> constexpr int r() { return (sum([](int) { return []<class U> { return same<T, U>; }.template operator()<int>(); }) + ...); }
static_assert(r<int, char, int>() == 2);
constexpr int s(auto... x) { return (sum([&](auto... y) { return ((y * x) + ...) * x; }) + ...); }
static_assert(s(5) == 25);
template <class... F> constexpr int two(F... f) { return (f(1, 2) + ... + 0); }
constexpr int t(auto... x) { return two([&](auto... y) { return ((y * x) + ...) * x; }...); }
static_assert(t(3, 4) == 77);
constexpr int u(auto... x) { return ((two([=](auto... y) { return ((y * x) + ...); }) * x) + ...); }
static_assert(u(3, 4) == 77);
template <class... T> int cnt(T...) { return 0; }
template <class... T> int a15() { return cnt([] { enum E : T { e }; return e; }()...); }
template <class... T> int a16() { return cnt([] { for (T i = 0; i < 1; ++i) {} }...); }
template <class... T> int a17() { return cnt([] { try { } catch (T) {} }...); }
template <class... T> int a18() { return cnt([] { static_assert(sizeof(T)); using U = T; }...); }
template <class... T> int a19() { return cnt([](auto v) noexcept(sizeof(T) > 1) { return v; }...); }
void w(...);
template <class... T> void v(T... t) { ([&](auto... x) { (w(x, t), ...); }(t, t, 1), ...); }
void x() { cnt(1), a15<int, long>(), a16<int, long>(), a17<int, long>(), a18<int, long>(), a19<int, long>(), v(1, 2, 3); }
