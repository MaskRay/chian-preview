// RUN: %S/Inputs/verify.py %s -std=c++20
// Initializers of variables with __thread are constant.
static __thread int th1 = 3;
int fn();
static __thread int th2 = fn(); // expected-error {{initializer for thread-local variable must be a constant expression}}
thread_local int th3 = fn();
struct Z {
  Z();
};
__thread Z th4; // expected-error {{initializer for thread-local variable must be a constant expression}}
__thread int th5 = th1; // expected-error {{initializer for thread-local variable must be a constant expression}}
__thread int *th6 = &th5; // expected-error {{initializer for thread-local variable must be a constant expression}}
extern thread_local int th7;
struct CZ {
  constexpr CZ() : x(3) {}
  int x;
};
__thread CZ th8;
struct TL {
  static thread_local int a;
  static __thread int b;
};
thread_local int TL::a = fn();
__thread int TL::b = 3;
void f() {
  static __thread int k = 3;
  static thread_local int m = fn();
}
