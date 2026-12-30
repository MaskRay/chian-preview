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
int g() { return 1; }
int h(int) { return 2; }
int main() {
  second(1, 2); result(1); both(1, 2); pointer(g, h == nullptr ? nullptr : h); inner<int>(1, nullptr); trailing(1); size(1, (char (*)[4])nullptr); quiet(1); M().m(1, 2); twice(1, 2, 3); }
