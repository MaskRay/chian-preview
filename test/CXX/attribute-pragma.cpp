// RUN: %S/Inputs/compare.sh %s %t
// RUN: lamvil++ -fno-clang -w -c %s -o %t.o && readelf -sW %t.o | FileCheck %s
extern "C" int printf(const char *, ...);
// As libc++ does it: all functions between these have the attributes.
#define PUSH                                                                                                           \
  _Pragma("clang attribute Lib.push(__attribute__((__exclude_from_explicit_instantiation__, __visibility__(\"hidden\"), __abi_tag__(\"v1\"))), apply_to = function)")
#define POP _Pragma("clang attribute Lib.pop")
// The visibility of a namespace ends with it.
// CHECK-DAG: HIDDEN {{.*}} _ZN6hidden6insideEv
// CHECK-DAG: DEFAULT {{.*}} _Z6behindv
namespace __attribute__((visibility("hidden"))) hidden {
int inside() { return 1; }
} // namespace hidden
int behind() { return 2; }
PUSH
// CHECK-DAG: HIDDEN {{.*}} _Z10inline_oneB2v1v
inline int inline_one() { return 1; }
struct S {
  int n;
  S();
  int member() {
    return [] { return 2; }();
  }
  static int s();
  template <class T> int t(T) { return 3; }
  ~S();
  operator int() { return n; }
};
// CHECK-DAG: HIDDEN {{.*}} _ZN1S1sB2v1Ev
int S::s() { return 4; }
S::S() : n(5) {}
S::~S() {}
// The library has no instance of these.
template <class T> struct X {
  int a() { return 6; }
  int b();
};
template <class T> int X<T>::b() { return 7; }
// CHECK-DAG: HIDDEN {{.*}} _ZN1XIiE1bB2v1Ev
extern template struct X<int>;
extern "C" int c() { return 8; }
// One without a name in between, whose attributes come behind it.
#pragma clang attribute push
#pragma clang attribute (__attribute__((noinline)), apply_to = function)
inline int d() { return 9; }
#pragma clang attribute pop
POP
// CHECK-DAG: DEFAULT {{.*}} _Z5afterv
int after() { return 10; }
#pragma clang attribute push(__attribute__((availability(macos, strict, introduced = 10.15))),                         \
                             apply_to = any(function, record))
struct A {};
#pragma clang attribute pop
int main() {
  S s;
  printf("%d %d %d %d %d\n", inline_one(), s.member(), s.s(), s.t(1), int(s));
  printf("%d %d %d %d %d\n", X<int>().a(), X<int>().b(), c(), d(), after());
}
