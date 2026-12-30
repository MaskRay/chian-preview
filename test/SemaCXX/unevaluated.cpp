// Operands that are not evaluated throw nothing.
// RUN: %S/Inputs/verify.py %s -std=c++20
// expected-no-diagnostics
int f(); int g(int) noexcept; struct S { S(); ~S() noexcept(false); int x; };
static_assert(noexcept(static_cast<decltype(f()) *>(nullptr)));
static_assert(noexcept(sizeof(f())));
static_assert(noexcept(noexcept(f())));
static_assert(noexcept(g(sizeof(S().x))));
template <class T> constexpr int sz = sizeof(T);
static_assert(noexcept(sz<decltype(f())>));
static_assert(noexcept(requires { f(); }));
static_assert(!noexcept(f()));
static_assert(!noexcept(g(f())));
static_assert(!noexcept(S()));
static_assert(noexcept(true ? 1 : throw 1) == false);
static_assert(noexcept([] { throw 1; }));
static_assert(!noexcept([] { throw 1; }()));
static_assert(noexcept(__is_same(decltype(f()), int)));
struct M1 { int a = sizeof(f()); }; static_assert(noexcept(M1()));
struct M2 { int a = f(); }; static_assert(!noexcept(M2()));
template <class T> struct M3 { M3() noexcept(noexcept(T(sizeof(f())))); }; static_assert(noexcept(M3<int>()));
template <class T> constexpr bool q = requires(T t) { { t + sizeof(f()) } noexcept; }; static_assert(q<int>);
template <class T> constexpr bool q2 = requires(T t) { { t + f() } noexcept; }; static_assert(!q2<int>);
struct A2 { A2(A2 &&) noexcept(noexcept(decltype(f())())); }; static_assert(__is_nothrow_constructible(A2, A2 &&));
