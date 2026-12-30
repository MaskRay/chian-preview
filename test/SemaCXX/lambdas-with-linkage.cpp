// RUN: %S/Inputs/verify.py %s -std=c++20
// Lambdas of classes and inline entities have linkage: another file can define what takes them
template <typename T> int c0(const T &);
struct A { int m; int v = c0([c = m] {}); }; A a{}; A a2 = {3};
template <typename T> int c1(const T &);
struct B { int m; int v = c1([c = m] {}); B(); }; B::B() {}
template <typename T> int c2(const T &);
struct C { int m; int v = c2([this] {return m;}); }; C c;
template <typename T> int c4(const T &);
inline auto l2 = [] { return c4([]{}); };
template <typename T> int c5(const T &); // expected-error {{function 'c5}}
int f(int = c5([] {})); int uf = f();
template <typename T> int c6(const T &);
struct D { int f(int = c6([] {})); }; int df() { return D().f(); }
template <typename T> int c7(const T &);
inline int g() { return c7([] {}); } int gg = g();
template <typename T> int c8(const T &);
template<class T> T tv = c8([] {}); int hh = tv<int>;
template <typename T> int c9(const T &);
inline int iv = c9([] {});
template <typename T> int c10(const T &);
struct E { int k = c10([] {}); }; E e1{};
template <typename T> int c11(const T &);
struct F { static inline int k = c11([] {}); };
template <typename T> int c12(const T &);
template<class T> struct G { T k = c12([] {}); T h() { return c12([] {}); } }; G<int> g1{}; int gh = g1.h();
template <typename T> int c13(const T &);
template<class T> int h(T) { return c13([] {}); } int hh1 = h(1);
template <typename T> int c14(const T &);
struct H { int m; int v = c14([c = m] {}); }; H h1 = {.m = 2}; H *hp = new H{3}; void hf() { static H hs{1}; H hl{2}; }
template <typename T> int c15(const T &); // expected-error {{function 'c15}}
namespace { struct I { int m; int v = c15([c = m] {}); }; I i{}; }
