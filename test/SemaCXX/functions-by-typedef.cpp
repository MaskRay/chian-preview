// Functions that a typedef of their type declares
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
typedef int fn(int, int);
typedef int const_fn(int) const;
template <class T> using of = int(T, T);
fn a;
int a(int x, int y);
int a(int x, int y = 5);
int b(int x, int y = 7);
fn b;
constexpr int c(int, int);
fn a, b;
int calls(int x) { return a(x) + a(x, 1) + b(x); }
int a(int x, int y) { return x - y; }
int b(int, int y) { return y; }
fn a;
struct S {
  int k = 3;
  fn m;
  static fn sm;
  of<int> t;
  virtual fn v;
  const_fn c;
  int over(int);
  fn over;
};
int S::m(int a, int b) { return a - b + k; }
int S::sm(int a, int b) { return a * b; }
int S::t(int a, int b) { return a / b; }
int S::v(int a, int b) { return a ^ b; }
int S::c(int a) const { return a + k; }
int S::over(int) { return 1; }
int S::over(int x, int) { return x; }
struct D : S {
  fn v;
};
int D::v(int a, int b) { return a | b; }
template <class T> struct U {
  T k = 4;
  typedef T own(T);
  own f, w;
  of<T> g;
  static own h;
  friend own fr;
};
template <class T> T U<T>::f(T x) { return x + k; }
template <class T> int U<T>::g(T x, T y) { return x * y + k; }
template <class T> T U<T>::h(T x) { return -x; }
template <> int U<int>::w(int x) { return x * 2; }
int fr(int x) { return x + 1; }
int use(U<int> u) { return u.f(1) + u.g(2, 3) + u.h(4) + u.w(5) + fr(6); }
namespace n {
fn q;
}
int n::q(int x, int y) { return x - y; }
extern "C" fn cf;
extern "C" int cf(int x, int y) { return y - x; }
int block(int x) {
  fn a, late;
  return a(x, 1) + late(x, 2);
}
int late(int x, int y) { return x + y; }

int a(int, int) { return 0; } // expected-error {{redefinition of 'a'}}
int a(int);
int d = a(1, 2, 3); // expected-error {{no matching function for call to 'a'}}
struct R {
  fn m;
  int m(int, int); // expected-error {{class member cannot be redeclared}}
  void f();
  void f(void); // expected-error {{class member cannot be redeclared}}
  int k(int);
  fn s;
};
int R::k(int, int) { return 0; } // expected-error {{out-of-line definition of 'k' does not match any declaration in 'R'}}
int R::s(int, int) const { return 0; } // expected-error {{out-of-line definition of 's' does not match any declaration in 'R'}}
