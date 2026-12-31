// The builtins for the place of a call, and other library support.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
#include <cstdio>
#include <cstring>
#include <new>

namespace places {
int line(int l = __builtin_LINE()) { return l; }
int outer(int l = line()) { return l; }
const char *fn(const char *f = __builtin_FUNCTION(), const char *file = __builtin_FILE()) {
  return strstr(file, "sl.cpp") ? f : "?";
}
struct A {
  const char *s;
  int l;
  A(const char *p = __builtin_FUNCTION(), int l = __builtin_LINE()) : s(p), l(l) {}
};
struct B {
  A a;
  int m = __builtin_LINE();
  B() {}
  const char *f() { return fn(); }
};
int run() {
  B b;
  A a;
  void *p = __builtin_operator_new(8);
  *(int *)p = 3;
  int v = *__builtin_launder((int *)p);
  __builtin_operator_delete(p);
  printf("%d %d %s %s %d %d %s %d %s %d %s\n", line(), outer(), fn(), a.s, a.l, b.a.l, b.a.s, b.m, b.f(), v,
         __builtin_FILE_NAME());
  return 0;
}
} // namespace places

namespace attributes {
template <class T> [[__nodiscard__, __gnu__::__always_inline__]] inline int f(T) { return 3; }
template <class T> __attribute__((always_inline)) inline int g(T) { return 3; }
template <class T> struct B {
  [[__nodiscard__, __gnu__::__always_inline__]] int h() { return 1; }
  template <class U> __attribute__((always_inline)) int i(U) { return 1; }
  [[gnu::always_inline]] int j();
};
template <class T> int B<T>::j() { return 1; }
int run() { return f(1) + g(1) + B<int>().h() + B<int>().i(1) + B<int>().j() - 9; }
} // namespace attributes

namespace placement {
struct A {
  int a;
  A() : a(3) {}
};
int run() {
  alignas(A) char b[4];
  int *p = ::new ((void *)b) int(4);
  return (new (b) A)->a - 3;
}
} // namespace placement

// __func__ is the function whose body it is in, not one that is declared there or that uses a default argument.
namespace names {
#define SHOW(x) printf("%s ", x)
template <int> struct Size {};
template <int N> int size(Size<N>) { return N; }
void at_file(const char *s = __func__, const char *p = __PRETTY_FUNCTION__) { SHOW(s), SHOW(p); }
template <class T> void of_template(T, const char *s = __func__) { SHOW(s); }
struct Members {
  const char *s = __func__, *p = __PRETTY_FUNCTION__, *t;
  Members() : t(__func__) {}
  static void f(const char *s = __func__) { SHOW(s); }
};
template <class T> auto local(T) {
  struct Local {
    const char *s = __func__, *p = __PRETTY_FUNCTION__;
    Local() {}
    Size<sizeof(__func__)> g(Size<sizeof(__func__)> s) { return s; }
  };
  auto a = []() noexcept(sizeof(__func__) == 6) -> Size<sizeof(__func__)> { return {}; };
  auto b = [](auto) -> Size<sizeof(__PRETTY_FUNCTION__)> { return {}; };
  auto c = [s = __func__] { struct { const char *s = __func__; } inner; SHOW(s), SHOW(inner.s); };
  c();
  printf("%d %d %d %d\n", size(a()), noexcept(a()), size(b(1)), size(Local().g({})));
  return Local();
}
void of_auto(auto, auto x, const auto &...xs) { SHOW(__PRETTY_FUNCTION__); }
void run() {
  Members m;
  at_file(), of_template(1), Members::f(), SHOW(m.s), SHOW(m.p), SHOW(m.t);
  auto l = local(1);
  local('a'), SHOW(l.s), SHOW(l.p);
  [](auto, const char *s = __func__, const char *p = __PRETTY_FUNCTION__) { SHOW(s), SHOW(p); }(1);
  struct Local {
    void f(const char *s = __func__) { SHOW(s); }
  };
  Local().f(), of_auto(1, 'a', 2, 3), [](auto, auto y) { SHOW(__PRETTY_FUNCTION__); }(1, 2);
}
} // namespace names

int main() {
  names::run();
  printf("places %d\n", places::run());
  printf("attributes %d\n", attributes::run());
  printf("placement %d\n", placement::run());
}
