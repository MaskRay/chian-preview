// Where a function can have a requires-clause behind its declarator.
// RUN: %S/Inputs/verify.py %s -std=c++20
template <class T> concept C = true;
namespace n0 { void f() requires true; } // expected-error {{non-templated function cannot have a requires clause}}
namespace n1 { void f() requires true {} } // expected-error {{non-templated function cannot have a requires clause}}
namespace n2 { void f(int) requires C<int>; } // expected-error {{non-templated function cannot have a requires clause}}
namespace n3 { struct S { void f() requires true; }; } // expected-error {{non-templated function cannot have a requires clause}}
namespace n4 { struct S { void f() requires true {} }; } // expected-error {{non-templated function cannot have a requires clause}}
namespace n5 { struct S { friend void f() requires true; }; } // expected-error {{non-templated function cannot have a requires clause}}
namespace n6 { struct S { friend void f() requires true {} }; } // expected-error {{non-templated function cannot have a requires clause}}
namespace n7 { struct S { S() requires true; ~S() requires true; operator int() requires true; }; } // expected-error 3 {{non-templated function cannot have a requires clause}}
namespace n8 { template <class T> void f() requires true; }
namespace n9 { template <class T> struct S { void f() requires true; }; }
namespace n10 { template <class T> struct S { friend void f() requires true; }; } // expected-error {{non-template friend declaration with a requires clause must be a definition}}
namespace n11 { template <class T> struct S { friend void f() requires true {} }; }
namespace n12 { template <class T> struct S { struct U { void f() requires true; }; }; }
namespace n13 { template <class T> struct S { void f() requires true; }; template <class T> void S<T>::f() requires true {} }
namespace n14 { void f(auto) requires true; }
namespace n15 { void f(C auto) requires true {} }
namespace n16 { template <> void f<int>() requires true; } // expected-error {{explicit specialization cannot have a trailing requires clause unless it declares a function template}} // expected-error {{no function template matches function template specialization 'f'}}
namespace n17 { template <class T> void f(T) requires true; template <> void f<int>(int) requires true; } // expected-error {{explicit specialization cannot have a trailing requires clause unless it declares a function template}}
namespace n18 { template <class T> void f(T) requires true; template <> void f(int) requires true {} } // expected-error {{explicit specialization cannot have a trailing requires clause unless it declares a function template}}
namespace n20 { void f() { void g() requires true; } } // expected-error {{non-templated function cannot have a requires clause}}
namespace n21 { template <class T> void f() { void g() requires true; } } // expected-error {{non-templated function cannot have a requires clause}}
namespace n22 { template <class T> void f() { struct L { void g() requires true {} }; } }
namespace n23 { void f() { struct L { void g() requires true {} }; } } // expected-error {{non-templated function cannot have a requires clause}}
namespace n24 { void f() { struct L { void g(auto) requires true {} }; } } // expected-error {{templates cannot be declared inside of a local class}}
namespace n26 { void f() { auto g = []() requires true {}; } } // expected-error {{non-templated function cannot have a requires clause}}
namespace n27 { void f() { auto g = [](auto) requires true {}; } }
namespace n28 { void f() { auto g = []<class T> requires true () {}; } }
namespace n29 { void f() { auto g = []<class T>() requires true {}; } }
namespace n30 { template <class T> void f() { auto g = []() requires true {}; } }
namespace n31 { void f() { auto g = [](auto) { auto h = []() requires true {}; }; } }
namespace n32 { auto x = []() requires true {}; } // expected-error {{non-templated function cannot have a requires clause}}
namespace n33 { int x requires true; } // expected-error {{trailing requires clause can only be used when declaring a function}}
namespace n34 { typedef void F() requires true; }
namespace n35 { using F = void() requires true; } // expected-error {{expected ';'}}
namespace n36 { void (*p)() requires true; } // expected-error {{trailing requires clause can only be used when declaring a function}}
namespace n37 { void f(void (*p)() requires true); } // expected-error {{trailing requires clause can only be used when declaring a function}}
namespace n38 { void f(void p() requires true); } // expected-error {{trailing requires clause can only be used when declaring a function}}
namespace n40 { auto f() -> int requires true; } // expected-error {{non-templated function cannot have a requires clause}}
namespace n41 { auto f() -> int requires true { return 1; } } // expected-error {{non-templated function cannot have a requires clause}}
namespace n42 { struct S { int a requires true; }; } // expected-error {{trailing requires clause can only be used when declaring a function}}
namespace n43 { struct S { static void f() requires true; }; } // expected-error {{non-templated function cannot have a requires clause}}
namespace n44 { template <class T> struct S { static void f() requires true; int x requires true; }; } // expected-error {{trailing requires clause can only be used when declaring a function}}
namespace n45 { template <class T> struct S { template <class U> void f() requires true; }; }
namespace n46 { template <class T> struct S { void f() requires true, g() requires C<T>; }; }
namespace n47 { template <class T> int v requires true = 1; } // expected-error {{trailing requires clause can only be used when declaring a function}}
namespace n48 { template <class T> struct S { void f() requires true; }; template <> void S<int>::f() requires true; } // expected-error {{explicit specialization cannot have a trailing requires clause unless it declares a function template}}
namespace n49 { template <class T> struct S { void f() requires true; }; template <> void S<int>::f() {} }
namespace n50 { template <class T> struct S {}; template <> struct S<int> { void f() requires true; }; } // expected-error {{non-templated function cannot have a requires clause}}
namespace n51 { template <class T> struct S { virtual void f() requires true; }; } // expected-error {{virtual function cannot have a requires clause}}
namespace n52 { template <class T> struct S { S() requires true = default; S(const S &) requires C<T> = delete; }; }
namespace n53 { struct S { S() requires true = default; }; } // expected-error {{non-templated function cannot have a requires clause}}
namespace n54 { struct S { bool operator==(const S &) const requires true = default; }; } // expected-error {{non-templated function cannot have a requires clause}}
namespace n55 { S(int) requires true -> S<int>; } // expected-error {{expected function body after function declarator}}
namespace n56 { template <class T> struct S { S(T); }; S(int) requires true -> S<int>; } // expected-error {{expected}}
namespace n58 { template <class T> struct S { S(T); }; template <class T> S(T) -> S<T> requires true; }
namespace n59 { template <class T> void (*f(T))(int) requires true; }
namespace n60 { template <class T> void (*f(T) requires true)(int); } // expected-error {{trailing requires clause should be placed outside parentheses}}
namespace n61 { template <class T> auto f(T) -> void (*)(int) requires true; }
namespace n62 { template <class T> auto f(T) -> void (*)(int) requires true { return nullptr; } }
namespace n63 { template <class T> struct S { void (*f())(int) requires true; int g() const & noexcept requires true; }; }
namespace n64 { template <class T> struct S { friend bool operator==(S, S) requires true = default; }; }
namespace n65 { template <class T> struct S { friend bool operator==(S, S) requires true { return true; } }; }
namespace n66 { template <class T> struct S { template <class U> friend void f(U) requires true; }; }
namespace n67 { template <class T> void f(T); struct S { friend void f<int>(int) requires true; }; } // expected-error {{friend specialization cannot have a trailing requires clause unless it declares a function template}}
namespace n68 { template <class T> struct S { static S make() requires true; }; template <class T> S<T> S<T>::make() requires true { return {}; } }
namespace n69 { template <class T> struct S { template <class U> struct I { void f() requires true; }; }; template <> template <class U> struct S<int>::I { void f() requires true; }; }
namespace n70 { template <class T> struct S { template <class U> void f(U) requires true; }; template <> template <class U> void S<int>::f(U) requires true {} }
namespace n74 { namespace N { template <class T> struct S { void f() requires true; }; } template <class T> void N::S<T>::f() requires true {} }
template <class T> constexpr int (*f(T))() requires (sizeof(T) == 1) { return [] { return 1; }; }
template <class T> constexpr int (*f(T))() requires (sizeof(T) == 4) { return [] { return 4; }; }
template <class T> constexpr auto g(T) -> int (*)() requires (sizeof(T) == 1) { return [] { return 1; }; }
template <class T> constexpr auto g(T) -> int (*)() requires (sizeof(T) == 4) { return [] { return 4; }; }
static_assert(f('a')() == 1 && f(1)() == 4 && g('a')() == 1 && g(1)() == 4);
namespace requires_expr {
bool ok1 = requires (int a) { a; (requires { 1; }); requires requires { 1; }; };
template <class... T> bool ok2 = requires (T... ts) { requires true; };
bool e1 = requires () {}; // expected-error {{a requires expression must contain at least one requirement}}
bool e2 = requires (int a, ...) { a; }; // expected-error {{varargs not allowed in requires expression}}
bool e3 = requires (int a = 1) { a; }; // expected-error {{default arguments not allowed for parameters of a requires expression}}
bool e4 = requires (auto a) { a; }; // expected-error {{'auto' not allowed in requires expression parameter}}
bool e5 = requires (decltype(auto) a) { a; }; // expected-error {{'decltype(auto)' not allowed in requires expression parameter}}
bool e6 = requires { requires { 1; }; }; // expected-error {{requires expression in requirement body}}
bool e7 = requires { requires (int i) { i; }; }; // expected-error {{requires expression in requirement body}}
} // namespace requires_expr
// [expr.prim.req.general]/5: an invalid requirement is false in a template, and elsewhere an error.
namespace invalid_requirements {
struct A { int x; void f(); };
template <class T> concept Small = sizeof(T) < 2;
template <class T> concept HasType = requires { typename T::type; };
template <class T> constexpr bool has_y = requires(T t) { t.y; };
template <class T> struct S { static constexpr bool b = requires(T t) { t.y; }; };
template <class T> bool local() { struct L { bool b = requires(T t) { t.y; }; }; return L().b || [] { return requires(T t) { t.y; }; }(); }
void f(auto x) requires requires { x.y; };
void f(...);
static_assert(!HasType<A> && !has_y<A> && !S<A>::b);
static_assert(!requires { requires false; } && !requires { requires HasType<A>; });
static_assert(!requires(A a) { { a.x } -> Small; } && !requires(A a) { { a.f() } noexcept; });
void ok() { f(A()), local<A>(); }
// As in functions, a variable length array is an extension.
constexpr bool has_array = requires(int i) { sizeof(int[i]); };
static_assert(has_array);
template <class T, class U = typename T::type> concept HasDefault = true;
static_assert(!requires { { 1 } -> HasDefault; });
static_assert(requires { { 1 } -> HasDefault; }); // expected-error {{static assertion failed}}
bool e1 = requires { typename A::type; }; // expected-error {{no type named 'type' in}}
bool e2 = requires(A a) { a.y; }; // expected-error {{no member named 'y' in}}
bool e3 = requires(A::type a) { a; }; // expected-error {{no type named 'type' in}}
bool e4 = requires(A a) { { a + 1 } -> Small; }; // expected-error {{invalid operands to binary expression}}
template <> struct S<int> { static constexpr bool b = requires(A t) { t.y; }; }; // expected-error {{no member named 'y' in}}
int e5(A a) { if constexpr (requires { a.y; }) return 1; return 0; } // expected-error {{no member named 'y' in}}
auto e6 = [](A a) { return requires { a.y; }; }; // expected-error {{no member named 'y' in}}
} // namespace invalid_requirements
// [dcl.spec.auto]: a parameter can have the type auto, but not decltype(auto).
namespace decltype_auto {
void ok1(int x = [](int y) -> decltype(auto) { return y; }(1), int z = *new decltype(auto)(1));
void ok2(decltype([](auto x) -> decltype(auto) { return x; }) *);
auto ok3(auto x) -> decltype(auto) { return x; }
int ok = ok3(1);
void e1(decltype(auto) a) { a; } // expected-error {{'decltype(auto)' not allowed in function prototype}}
struct S { void e2(int, decltype(auto)); }; // expected-error {{'decltype(auto)' not allowed in function prototype}}
template <class T> void e3(T, C decltype(auto)); // expected-error {{'decltype(auto)' not allowed in function prototype}}
void e4(decltype(auto) (*)()); // expected-error {{'decltype(auto)' not allowed in function prototype}}
auto e5 = [](decltype(auto) a) { return a; }; // expected-error {{'decltype(auto)' not allowed in lambda parameter}}
} // namespace decltype_auto
