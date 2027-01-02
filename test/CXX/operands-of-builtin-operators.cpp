// Builtin operators for classes with several conversions, nullptr, scoped enumerations and lambdas.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
#include <compare>
extern "C" int printf(const char *, ...);
struct Two {
  operator double() const { return 9.5; }
  operator long() const { return 2; }
};
struct Bool {
  bool b;
  operator bool() const { return printf("asked "), b; }
};
enum class C { X, Y };
template <class A, class B> concept Compares = requires(A a, B b) { a <=> b; };
template <class A, class B> concept Equal = requires(A a, B b) { a == b; };
template <class A, class B> concept Subscript = requires(A a, B b) { a[b]; };
template <class A, class B> concept Adds = requires(A a, B b) { a + b; };
template <class A, class B> concept Changes = requires(A &a, B b) { a += b; };
int (&at(bool b, int (&a)[4]))[4] { return b ? a : throw 1; }
// The pointer of a built-in operator is none of std::nullptr_t.
namespace null_pointers {
struct Number { operator long() const { return 0; } };
struct Made { Made(const Number &) {} };
template <class T> int operator+(Made, T) { printf("null "); return 0; }
void run() { printf("%d\n", Number() + nullptr); }
} // namespace null_pointers
// A built-in operator next to functions: for converted operands it is better than a reversed function and a
// specialization of a template, and no built-in operator changes an enumeration.
namespace beside_functions {
struct Any { template <class T> Any(const T &) {} };
struct Number { operator double() const { return 0; } };
enum E { a, b };
bool operator==(int, Any) { printf("function "); return false; }
template <class T> bool operator<(Any, T) { printf("template "); return false; }
bool operator>(E, E) { printf("enum "); return false; }
E &operator|=(E &x, int) { printf("change "); return x; }
void run() {
  Number n;
  E x = a;
  printf("%d %d %d\n", n == 0, n < 1, b > a);
  x |= 1;
  printf("%d\n", x);
}
} // namespace beside_functions
int main() {
  null_pointers::run();
  beside_functions::run();
  int a[4] = {1, 2, 3, 4}, *p = a;
  Two two;
  decltype(nullptr) null = nullptr;
  auto l = [](int) { return 1; };
  printf("%d %d %d %d\n", p[two], two[p], *(p + two), *(two + p));
  p += two;
  printf("%d %d\n", *p, *(p - two));
  printf("%d %d %d\n", null || Bool{true}, null && Bool{true}, Bool{false} || null);
  printf("%d%d%d%d\n", Compares<C, C>, Compares<C, int>, Compares<__int128, C>, Compares<int, long>);
  printf("%d%d%d\n", Subscript<int *, C>, Subscript<C, int *>, Subscript<int *, Two>);
  printf("%d%d%d%d\n", Adds<int, Two>, Adds<Two, Two>, Changes<int, Two>, Changes<int *, Two>);
  printf("%d%d%d\n", Equal<decltype(l), void *>, Equal<decltype(l), int (*)(int)>, Equal<int *, const void *>);
  at(true, a)[1] = 7;
  try {
    printf("%d\n", a[1]);
    at(false, a)[2] = 8;
  } catch (int i) {
    printf("%d %d\n", i, a[2]);
  }
}
