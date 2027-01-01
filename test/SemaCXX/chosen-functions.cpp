// RUN: %S/Inputs/verify.py %s -std=c++20
// expected-no-diagnostics
template <class T, class U> constexpr bool same = false;
template <class T> constexpr bool same<T, T> = true;

// auto in the type of a pointer chooses a function, and noexcept excludes some.
namespace addresses {
int f(char);
double f(short);
auto (*p)(char) = &f;
auto (&r)(short) = f;
struct S {
  char g(int);
  float g(double);
};
auto (S::*q)(int) = &S::g;
static_assert(same<decltype(p), int (*)(char)> && same<decltype(r), double (&)(short)> &&
              same<decltype(q), char (S::*)(int)>);
inline namespace a { void h() noexcept; }
inline namespace b { void h(); }
void (*n)() noexcept = &h;

template <class T, int N> concept AtLeast = sizeof(T) >= N;
template <class T> struct C {
  static short k() requires (sizeof(T) < 8) && AtLeast<T, 2>;
  static int k() requires AtLeast<T, 2>;
  static long k() requires AtLeast<T, 2> && AtLeast<T, 1>;
};
static_assert(same<decltype(&C<double>::k), long (*)()>);
} // namespace addresses
