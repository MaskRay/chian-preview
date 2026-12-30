// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
// expected-no-diagnostics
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
