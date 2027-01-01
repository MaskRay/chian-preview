// Variables of templates, and names in bases that depend on a parameter.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...); extern "C" int vprintf(const char *, __builtin_va_list);
namespace n0 {
int y = 5; template <class T> T val1 = y; auto &&x1 = val1<int &>; int zero() { return 0; } template <class T> T val2 = zero(); auto &&x2 = val2<int &&>; void run() { x1++; x2++; printf("%d %d\n", y, x2); }
}
namespace n1 {
template <class T> auto twice = [](T x) { return x * 2; }; template <class T> struct H { static constexpr auto add = [](T a, T b) { return a + b; }; inline static auto inc = [](T a) { return a + 1; }; static const int &r; };
int runtime() { return 3; } template <class T> const int &H<T>::r = runtime(); template <class T> auto computed = runtime() + T(1);
struct B { int foo() { return 1; } int only = 7; }; int foo() { return 0; } template <class T> struct C : T { int caller() { return foo() * 10 + this->foo() + T::foo() + this->only; } }; struct DD : C<B> { int go() { return foo() + only; } };
template <class T> struct Outer { struct In { int z = 4; }; struct Der : In { int f() { return this->z; } }; };
static const double a = 1.0; struct S { S(); }; static S s; static const double b = a + 1.0; S::S() { printf("%g\n", b); }
void run() { printf("%d %d %d %d %d %g\n", twice<int>(4), H<int>::add(1, 2), H<int>::inc(3), H<int>::r, computed<int>, computed<double>); C<B> c; DD d; printf("%d %d %d\n", c.caller(), d.go(), Outer<int>::Der().f()); }
}
// A reference to an array, whose bound depends on another parameter.
namespace n2 {
extern const float unbounded[] = {1, 2, 3}; const float two[2] = {7, 8}; void show(int i) { printf("show %d\n", i); }
template <int N, const float (&A)[N + 1]> float f(int i) { return A[i] + N; } template <class T, int N, const T (&A)[N]> struct S { static T g(int i) { return A[i] * N; } };
template <class T, const T (&A)[2]> T h(int i) { return A[i]; } template <class T, void (&F)(T)> void call(T t) { F(t); }
void run() { printf("%g %g %g\n", f<2, unbounded>(2), S<float, 3, unbounded>::g(2), h<float, two>(0)); call<int, show>(4); }
}
// Declared in a class, some with their value, and again outside of it.
namespace n3 {
struct S { template <class T> static constexpr T v = T(3); template <class T> static const int c = sizeof(T); template <class T> static T d; template <class T> static T a[]; template <class T> static const T b{7}; };
template <class T> constexpr T S::v; template <class T> const int S::c; template <class T> T S::d; template <class T> T S::a[3]; template <class T> const T S::b;
template <class U> struct X { template <class T> static constexpr int v = sizeof(T) + sizeof(U); template <class T> static const int c = sizeof(T); template <class T> static T d; }; template <class U> template <class T> constexpr int X<U>::v; template <class U> template <class T> const int X<U>::c; template <class U> template <class T> T X<U>::d;
void run() { const int *p[] = {&S::v<int>, &S::c<char>, &S::d<int>, &S::a<int>[2], &S::b<int>, &X<char>::v<int>, &X<char>::c<int>, &X<char>::d<int>}; for (auto q : p) printf("%d ", *q); printf("%d %d\n", int(sizeof(S::a<int>)), S::v<char>); }
}
// Only functions that nothing uses name these, which are initialized before main all the same. helper() is not used
// otherwise either.
namespace n4 {
int count; inline auto helper() { return ++count * 10; }
template <class T> struct R { static int x; static void touch() { (void)x; } }; template <class T> int R<T>::x = ++count;
template <class T> int v = helper(); template <class B> struct Relation; template <> struct Relation<int> { static void bind() { R<int>::touch(); } };
inline void unused() { (void)v<int>; } static void internal() { R<long>::touch(); }
void run() { printf("%d\n", count); }
}
int main() { n0::run(); n1::run(); n2::run(); n3::run(); n4::run(); }
