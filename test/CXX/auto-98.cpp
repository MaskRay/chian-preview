// RUN: env CXXFLAGS=-std=c++98 LAMVILFLAGS=-fnew-frontend %S/Inputs/compare.sh %s %t output
// auto is a storage class in front of a type and else a type, also in parameters. clang takes this in C++98.
extern "C" int printf(const char *, ...);
typedef int T;
int global = 1;
int add(auto x, const auto *y) { return x + *y; }
template <int I> int count(auto... x) { return I + sizeof...(x); }
int main() {
  int arr[] = {1, 2, 3}, n = 0;
  for (auto &i : arr)
    n += i;
  auto x = 1L;
  auto int y = 2;
  int auto z = 3;
  auto T t = 4;
  auto *p = &y;
  const auto c = 5;
  auto const d = 6;
  auto f(7);
  static auto s = 9;
  if (auto q = global)
    n += q;
  printf("%d %d %d %d %d %d %d %d %d\n", n, int(sizeof(x)), *p, z, t, c, d, f, s);
  printf("%d %d\n", add(1, &x), count<1>('a', 2));
}
