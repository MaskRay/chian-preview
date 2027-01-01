// RUN: %S/Inputs/verify.py %s -std=c++20
// The type of the element depends on a parameter: nobody knows its size yet.
template <class T> int f(int n) {
  T a[3][n], b[n][n], d[n][3];
  typename T::x c[2][n];
  typedef T V[n];
  V v, w[2];
  T(*p)[3] = &d[1];
  return sizeof(a) + sizeof(b) + sizeof(c) + sizeof(v) + sizeof(w) + sizeof(*p);
}
struct S { typedef char x; int i; char c[9]; };
int g() { return f<S>(3); }

// A type made from a variable length array is no template argument, so that deduction fails.
namespace vla_arguments {
template <class T> struct X {};
template <class T> int byReference(T &);
char *byReference(...);
template <class T> int forward(T &&);
char *forward(...);
template <class T> int byPointer(T *);
char *byPointer(...);
void test(int n) {
  int a[n], b[2][n];
  char *p = byReference(a);
  p = forward(b);
  p = byPointer(b);
  int i = byPointer(a);
  auto &r = b;
  auto *q = &b;
  X<__typeof__(a)> x; // expected-error {{variably modified type}}
  X<__typeof__(&a)> y; // expected-error {{variably modified type}}
}
} // namespace vla_arguments
