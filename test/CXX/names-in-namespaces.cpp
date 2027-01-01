// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
// Unnamed namespaces for qualified names, functions that hide classes, using-declarations of both.
#include <cstdio>

namespace unnamed {
namespace {
int f(int) { return 1; }
int only(int) { return 2; }
struct S {
  static constexpr int value = 3;
};
namespace inner {
int g() { return 4; }
} // namespace inner
} // namespace
int f(long) { return 5; }
struct S {
  static constexpr int value = 6;
};
// Another one than in the unnamed namespace.
namespace inner {
int g() { return 7; }
} // namespace inner
inline namespace version {
int h(int) { return 8; }
namespace {
int h(...) { return 9; }
int deep(int) { return 1; }
} // namespace
namespace part {
int first() { return 2; }
} // namespace part
} // namespace version
int h(long) { return 3; }
namespace part {
int second() { return 4; }
} // namespace part
int within() { return f(1); }
} // namespace unnamed

namespace hidden {
template <class T> int call(T) { return 1; }
struct call {
  int value = 2;
  call() = default;
  template <class T> call(T) {}
  operator int() const { return 9; }
};
int before(int) { return 3; }
enum before { Before = 4 };
struct Class {
  template <class T> static int member(T) { return 5; }
  struct member {
    template <class T> member(T) {}
    operator int() const { return 9; }
  };
};
} // namespace hidden
using hidden::before;
using hidden::call;

int imported() {
  using hidden::call;
  struct call c;
  enum before b = hidden::Before;
  return call(1) + c.value * 10 + before(1) * 100 + b * 1000;
}

template <int N> struct Result {
  static constexpr int value = N;
};
template <class T> struct Of {
  static constexpr int value = T::value;
};
namespace overloaded {
Result<1> f(double);
Result<2> f(Result<1> *);
} // namespace overloaded
int scopes() {
  using overloaded::f;
  return Of<decltype(f(1.0))>::value + decltype((f)(1L))::value * 10 + Of<decltype(f(nullptr))>::value * 100;
}

// A namespace can name its own member with a using-declaration, which a later declaration redeclares, as gflags'
// DEFINE_string does.
namespace own {
extern int value;
extern int &alias;
using own::alias;
using ::own::value;
int value = 5;
int &alias = value;
} // namespace own
using own::value;

int main() {
  own::alias += 2;
  printf("%d %d\n", own::value, value);
  printf("%d %d %d\n", unnamed::f(1), unnamed::only(1), unnamed::S::value);
  printf("%d %d %d %d\n", unnamed::inner::g(), unnamed::h(1), unnamed::deep(1), unnamed::within());
  printf("%d %d\n", unnamed::version::part::first(), unnamed::part::second());
  printf("%d %d %d %d\n", hidden::call(1), hidden::Class::member(1), imported(), scopes());
}
