// Between brackets, ">" does not end the arguments of a template. Also _Generic with expressions that begin with a
// type. RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
template <int N> struct V {
  static constexpr int v = N;
};
struct S {
  int x, y[2];
};
constexpr int a = 1, b = 0;
template <class T> int known() {
  int sum = V<noexcept(a > b)>::v + V<noexcept(a >> b)>::v + V<noexcept(T() > T())>::v;
  sum += V<_Generic(a > b, bool: 4, default: 5)>::v + V<_Generic(1, int: a > b, default: 5)>::v;
  sum += V<sizeof(int[a > b])>::v + V<alignof(int[a > b])>::v + V<sizeof(__typeof__(a > b))>::v;
  sum += V<__builtin_choose_expr(a > b, 1, 2)>::v + V<__builtin_offsetof(S, y[a > b])>::v;
  sum += V<[n = a > b] { return n > 0; }()>::v + V<__builtin_bit_cast(int, a > b ? 1 : 2)>::v;
  return sum + V<({ a > b; })>::v;
}
template <class T> int selected() { return _Generic(T{}, int: 1, char: 2, default: 3); }
template <class T> constexpr int same = _Generic(T(), T: 1, default: 2);
int main() { printf("%d %d %d %d %d\n", known<int>(), selected<int>(), selected<char>(), selected<long>(), same<int>); }
