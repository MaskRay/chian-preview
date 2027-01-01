// Packs, default arguments and types of values in the parameters of templates.
// RUN: %S/Inputs/verify.py %s -std=c++20
// Only C++20 deduces the arguments of a class template that is the type of a parameter.
// RUN: echo 'template <class> struct F {}; template <const F f> struct G {};' > %t.cpp
// RUN: lamvil -fno-clang -std=c++20 -fsyntax-only %t.cpp
// RUN: not lamvil -fno-clang -std=c++17 -fsyntax-only %t.cpp 2>&1 | grep "'F' requires template arguments before C++20"
template <class T = int, class U> struct A1; // expected-error {{template parameter missing a default argument}}
template <class... T, class U> struct A2; // expected-error {{template parameter pack must be the last template parameter}}
template <class... T, class U> void a3(U);
template <class... T = int> struct A4; // expected-error {{template parameter pack cannot have a default argument}}
template <int... N = 1> struct A5; // expected-error {{template parameter pack cannot have a default argument}}
template <template <class> class... N = A4> struct A6; // expected-error {{template parameter pack cannot have a default argument}}
template <class T, class U = int> struct Later;
template <class T = int, class U> struct Later {};
template <class T = long, class U> struct Later; // expected-error {{template parameter redefines default argument}}
Later<> later;
template <class T = int, class U> int v1; // expected-error {{template parameter missing a default argument}}
template <class T, class U = int> extern int v2;
template <class T = int, class U> extern int v2;
template <class T = int, class U = long> int v2 = 1; // expected-error 2 {{template parameter redefines default argument}}
template <class T = int, class U> void f1();
template <class T = int> void f2();
template <class T = int> void f2() {} // expected-error {{template parameter redefines default argument}}
template <class T> struct S {
  template <class U = int> void m();
  template <class U> void n();
  template <class U> struct I;
  template <class U> static int s;
  template <class U = int> friend void fr1(); // expected-error {{default template argument not permitted on a friend template}}
  template <class U = int> friend void fr2() {}
  template <class U = int> friend struct FR3;
};
template <class T> template <class U = int> void S<T>::n() {} // expected-error {{cannot add a default template argument to the definition of a member of a class template}}
template <class T> template <class U = int> struct S<T>::I {}; // expected-error {{cannot add a default template argument to the definition of a member of a class template}}
template <class T> template <class U = int> int S<T>::s = 1; // expected-error {{cannot add a default template argument to the definition of a member of a class template}}
struct P { template <class U> void n(); template <class U> struct I; };
template <class U = int> void P::n() {}
template <class U = int> struct P::I {};
template <class T = int, class U> using AL = T; // expected-error {{template parameter missing a default argument}}
template <class... T, class U> using AL2 = U; // expected-error {{template parameter pack must be the last template parameter}}
template <template <class T = int, class U> class X> struct TT1; // expected-error {{template parameter missing a default argument}}
template <template <class... T, class U> class X> struct TT2; // expected-error {{template parameter pack must be the last template parameter}}
template <class... T> struct Ex { template <T... N, class U> struct B; template <template <T> class... N, class U> struct C; };
template <class T = int, class U> concept Co = true;
template <class... T, class U> concept Co2 = true; // expected-error {{template parameter pack must be the last template parameter}}
template <class... T, class U> int v3; // expected-error {{template parameter pack must be the last template parameter}}
template <class T = int, class... U> struct Ok;
template <class T, class U = T, int N = 3> struct Ok2;
template <class T = int, class U, class V> struct Two; // expected-error 2 {{template parameter missing a default argument}}
auto l1 = []<class T = int, class U>(U) {};
auto l2 = []<class... T, class U>(U) {};
Two<int> two; // expected-error {{too few template arguments for class template 'Two'}}
struct Inc; struct Priv { private: int x; }; struct NonLit { NonLit(); ~NonLit(); int x; }; struct Good { int x; };
template <Inc I> struct Q1; // expected-error {{non-type template parameter has incomplete type 'Inc'}}
template <Priv I> struct Q2; // expected-error {{type 'Priv' of non-type template parameter is not a structural type}}
template <NonLit I> void q3(); // expected-error {{non-type template parameter has non-literal type 'NonLit'}}
template <int &&R> int q4; // expected-error {{non-type template parameter has rvalue reference type 'int &&'}}
template <void V> struct Q5; // expected-error {{non-type template parameter has incomplete type 'void'}}
template <Good g, double d, int &r, Good *p> struct Q6;
template <class T, Inc I> using Q7 = T; // expected-error {{non-type template parameter has incomplete type 'Inc'}}
// The default arguments of all declarations count.
template <class T, class U = int> using Merged = T;
template <class T = long, class U> using Merged = T;
Merged<> merged = 1L;
template <class T, class U = int> extern U merged_variable;
template <class T = int, class U> U merged_variable = 1;
int use_merged = merged_variable<>;

// [temp.arg.nontype]/6: an argument of class type does not point to a string literal or temporary object either.
namespace pointers_in_objects {
struct Pointer { const char *p; };
struct Nested { Pointer a[2]; };
struct Int { const int &r; };
template <auto> struct X {};
constexpr char text[] = "text";
constexpr const int &temporary = 1;
constexpr int variable = 1;
X<Pointer{nullptr}> null;
X<Pointer{text + 1}> array;
X<Int{variable}> reference;
X<Pointer{"text"}> string; // expected-error {{string literal}}
X<Nested{{{nullptr}, {"text"}}}> nested; // expected-error {{string literal}}
X<Int{temporary}> extended; // expected-error {{temporary object}}
template <Pointer> int choose(int);
template <const char *> char choose(int);
template <class T> concept HasString = requires { choose<Pointer{T::text}>(0); };
struct WithString { static constexpr const char *text = "text"; };
struct WithArray { static constexpr char text[] = "text"; };
static_assert(HasString<WithArray> && !HasString<WithString>);
} // namespace pointers_in_objects
