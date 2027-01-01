// Types that name parameters of functions: in names, clang counts the lists of parameters between the two.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
template <class T> int second(T x, decltype(x) y) { return y; }
template <class T> auto result(T x) -> decltype(x + 1) { return x; }
template <class T> auto both(T x, decltype(x) y) -> decltype(x + y) { return y; }
template <class T> int pointer(T f, decltype(f()) (*p)(decltype(f()))) { return 1; }
template <class T> int inner(T x, int (*p)(T y, decltype(x) a, decltype(y) b)) { return 1; }
template <class T> auto trailing(T x) -> decltype(x) (*)(T y, decltype(x), decltype(y)) { return nullptr; }
template <class T> int size(T x, char (*p)[sizeof(x)]) { return 1; }
template <class T> void quiet(T x) noexcept(noexcept(x + 1)) {}
struct M { template <class T> int m(T x, decltype(x) y) const { return 1; } };
template <class T> int twice(T x, decltype(x) y, decltype(y) z) { return 1; }
// The name of a function counts its list, too: in what the function holds, and in its clauses.
template <class F> void apply(F f) { f(); }
template <class T> auto holds(T x) -> decltype(x + 1) { apply([] {}); return x; }
template <class T> requires requires(T t) { t + 1; } void head(T) { apply([] {}); }
template <class T>
void behind(T x) requires requires(const T t) { t + x; static_cast<void (*)(decltype(t), decltype(x))>(nullptr); } {
  apply([] {});
}
template <class T, class U> concept Same = __is_same(T, U);
template <bool> struct S {};
template <class T> void among(T x, S<requires(T t) { { t + x } -> Same<decltype(x + t)>; }> *) { apply([] {}); }
int g() { return 1; }
int h(int) { return 2; }
int main() {
  second(1, 2); result(1); both(1, 2); pointer(g, h == nullptr ? nullptr : h); inner<int>(1, nullptr); trailing(1); size(1, (char (*)[4])nullptr); quiet(1); M().m(1, 2); twice(1, 2, 3);
  holds(1); head(1); behind(1); among(1, nullptr); }

// The name of a member function leaves out __restrict; the type of a pointer to it does not.
struct Restricted {
  void f(int) const __restrict &;
  template <class T> void g(T) volatile __restrict;
};
void Restricted::f(int) const __restrict & {}
template <class T> void Restricted::g(T) volatile __restrict {}
template void Restricted::g(void (Restricted::*)(int) __restrict) volatile __restrict;

// An alias template that does not use an argument: the type of the parameter is adjusted as if it was written.
template <class T, class> using First = T;
template <class> struct Of {};
template <class T> void adjusted1(First<const int, T>);
template <class T> void adjusted1(First<volatile int, T>) {}
template <class T> void adjusted2(First<const int[2], T>);
template <class T> void adjusted2(First<const int[3], T>) {}
template <class T> void adjusted3(First<int(char), T>, const First<int[2], T>, First<int[2], T> *) {}
template <class T> void adjusted4(Of<void(First<const int, T>)>) {}
template void adjusted1<int>(int);
template void adjusted2<int>(const int *);
template void adjusted3<int>(int (*)(char), const int *, int (*)[2]);
template void adjusted4<int>(Of<void(int)>);

// A dependent noexcept-specifier.
template <class T> using Throwing = int (*)(T) noexcept(sizeof(T) > 1);
template <class T> void throwing1(int (*)(T) noexcept(sizeof(T) > 1), int (T::*)(int) const noexcept(T::value)) {}
template <class T> void throwing2(Throwing<T>, Of<Throwing<T>>, Of<Throwing<char>>) {}
template <class T, bool B> void throwing3(T (*)(T) noexcept(B), T (*)(T) noexcept(B)) {}
struct Value {
  static constexpr bool value = false;
};
template void throwing1<Value>(int (*)(Value), int (Value::*)(int) const);
template void throwing2<int>(int (*)(int) noexcept, Of<int (*)(int) noexcept>, Of<int (*)(char)>);
template void throwing3<int, true>(int (*)(int) noexcept, int (*)(int) noexcept);
