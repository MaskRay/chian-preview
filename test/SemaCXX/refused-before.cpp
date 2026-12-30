// RUN: %S/Inputs/verify.py %s -std=c++20
// Valid declarations that were refused, and types of casts
namespace friend_unions {
template<typename T> struct X0 { }; struct X1 { };
struct Y { template<typename T> union X0; template<typename T> friend union X0; union X1; friend union X1; };
}
namespace deleted_destructor {
template<class T> struct A { ~A() = delete; };
template<class T> auto h() -> A<T>;
template<class T> auto i(T) -> T;
template<class T> auto f(T) -> decltype(i(h<T>()));
template<class T> auto f(T) -> void;
auto g() -> void { f(42); }
template<class T> auto q(T) -> decltype((h<T>()));
}
namespace members_with_auto {
template<typename T> struct A { void g(auto); };
template<typename T> void A<T>::g(auto) { }
template<> void A<int>::g(auto) { }
template<> template<typename U> void A<char>::g(U) { }
void f() { A<int>().g(1); A<char>().g(2); }
}
namespace friend_noexcept {
void f() noexcept(true);
struct A { friend void f() noexcept(x); static constexpr bool x = true; void g() noexcept(x); };
void A::g() noexcept {}
}
namespace literals {
template<typename T, T... str> int operator""_x() { return 1; }
void *operator""_x(const char*);
void *a = 123_x;
int b = u8"abc"_x;
}
namespace types_of_casts {
template <class T, class U> constexpr bool same = __is_same(T, U);
struct S { int m; const int c = 1; int &r; } ; S &s(); int i; using L = int &; using R = int &&;
static_assert(same<decltype(static_cast<int&>(i)), int&>);
static_assert(same<decltype(static_cast<int&&>(i)), int&&>);
static_assert(same<decltype(static_cast<const int&>(i)), const int&>);
static_assert(same<decltype(const_cast<int&>(i)), int&>);
static_assert(same<decltype(const_cast<int&&>(i)), int&&>);
static_assert(same<decltype(reinterpret_cast<int&>(i)), int&>);
static_assert(same<decltype(reinterpret_cast<int&&>(i)), int&&>);
static_assert(same<decltype((int&)i), int&>);
static_assert(same<decltype((int&&)i), int&&>);
static_assert(same<decltype(L(i)), int&>);
static_assert(same<decltype(R(i)), int&&>);
static_assert(same<decltype(static_cast<int&>(s().m)), int&>);
static_assert(same<decltype(static_cast<int&&>(s().m)), int&&>);
static_assert(same<decltype(static_cast<int&>(s().r)), int&>);
static_assert(same<decltype(static_cast<int&&>(s().r)), int&&>);
static_assert(same<decltype(static_cast<S&&>(s()).m), int>);
static_assert(same<decltype((static_cast<S&&>(s()).m)), int&&>);
static_assert(same<decltype(static_cast<S&&>(s())), S&&>);
static_assert(same<decltype(i = 1), int&>);
static_assert(same<decltype(++i), int&>);
static_assert(same<decltype(0, i), int&>);
static_assert(same<decltype(true ? i : i), int&>);
static_assert(same<decltype(*&i), int&>);
void f(int p, int &q) {
  static_assert(same<decltype(static_cast<int&&>(p)), int&&>);
  static_assert(same<decltype(static_cast<int&&>(q)), int&&>);
  static_assert(same<decltype(static_cast<int&>(q)), int&>);
  auto l = [=]() { static_assert(same<decltype(static_cast<const int&&>(p)), const int&&>); static_assert(same<decltype(static_cast<const int&>(q)), const int&>); return p + q; };
  auto [a, b] = (int[2]){1, 2};
  static_assert(same<decltype(static_cast<int&&>(a)), int&&>);
  auto x = [](auto &&v) -> decltype(static_cast<decltype(v)>(v)) { return static_cast<decltype(v)>(v); };
  static_assert(same<decltype(x(1)), int&&>); static_assert(same<decltype(x(p)), int&>);
}
}
namespace ellipsis_behind_pack {
template<typename FunctionType> struct Arity;
template<typename R, typename ...Types> struct Arity<R(Types...)> { static const unsigned value = sizeof...(Types); };
template<typename R, typename ...Types> struct Arity<R(Types......)> { static const unsigned value = sizeof...(Types) + 10; };
static_assert(Arity<int(int, int)>::value == 2); static_assert(Arity<int(int, int...)>::value == 12);
}
namespace ellipsis_behind_pack2 {
template <class... T> void f(T......); template <class... T> void g(T... a...); template <class... T> int h(T..., ...);
void k() { f(1, 2); g(1, 2); int (*p)(int, ...) = h<int>; }
template <class R, class... A> R call(R (*)(A......), A...); int printf(const char *, ...); int z = call(printf, (const char *)"");
}
namespace static_members {
struct N { N(const N&); };
template<typename T, typename U> struct X { static T member; };
template<typename T, typename U> T X<T, U>::member;
template<> N X<N, int>::member;
N test() { return X<N, int>::member; }
template<typename T> struct A { template<typename U> static constexpr int f(); template<typename U> struct B; template<typename U> struct B<U*>; };
template<> template<typename U> constexpr int A<short>::f() { return A<long>::f<U>(); }
template<> template<typename U> constexpr int A<long>::f() { return 3; }
static_assert(A<short>::f<int>() == 3);
}
namespace member_templates {
template<class T> struct A { template<class U> void f(U); template<class U> static constexpr int g() { return 0; } };
template<> template<class U> void A<int>::f(U) {}
template<> template<class U> constexpr int A<int>::g() { return 1; }
static_assert(A<int>::g<int>() == 1); static_assert(A<char>::g<int>() == 0);
void k() { A<int>().f(1); }
}
namespace member_templates2 {
template<class T> struct A { template<class U> static constexpr int g(); };
template<> template<class U> constexpr int A<short>::g() { return A<int>::g<U>(); }
template<> template<class U> constexpr int A<int>::g() { return 1; }
static_assert(A<short>::g<int>() == 1);
}
namespace nested_members {
template<class T1> struct C { template<class T2> struct B { template<class T3> void m(T3); void n(); template<class T3> static void o(T3); }; };
template<> template<> template<class T> void C<int>::B<double>::m(T t) { }
template<> template<> void C<int>::B<double>::n() { }
template<> template<> template<class T> void C<int>::B<double>::o(T t) { }
template<> template<> template<> void C<int>::B<double>::o(char t) { }
}
namespace class_members {
template<class T> struct A { template<class U> struct B { static constexpr int y = 0; void h(U); }; template<class U> static constexpr int x = 0; };
template<> template<class U> struct A<int>::B { static constexpr int y = 3; void g(); };
template<> template<class U> struct A<int>::B<U&> { static constexpr int y = 4; };
template<> template<class U> void A<int>::B<U>::g() {}
template<> template<class U> constexpr int A<int>::x = 3;
template<> template<class U> constexpr int A<int>::x<U&> = 4;
static_assert(A<int>::B<int>::y == 3); static_assert(A<int>::B<int&>::y == 4); static_assert(A<char>::B<int>::y == 0);
static_assert(A<int>::x<int> == 3); static_assert(A<int>::x<int&> == 4); static_assert(A<char>::x<int> == 0);
void f(A<int>::B<int> b) { b.g(); }
}
namespace aggregate_with_packs {
template <class... Args> struct S {};
struct T {}; struct U {};
template <class... Args> struct B : S<Args...>, Args... {};
B b{S<T, U>{}};
}
namespace two_packs {
void t4(auto... a, auto... b) { }
void g() { t4<int, int>(1, 2, 4); }
void t5(auto... a, int b) { }
template <class... T> void t6(T... a, int b) { }
void t8(auto... a, const auto &... b) { }
void t9(auto..., int, auto... b) { }
template <class... T, class... U> void t10(T... a, U... b) { }
void h() { t5<int>(1, 2); t6<int>(1, 3); }
}
// expected-no-diagnostics
