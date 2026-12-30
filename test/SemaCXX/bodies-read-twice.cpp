// The body of a template in a header is read once for the template and once for an instance, with trees at the same
// addresses.
// RUN: %S/Inputs/verify.py %s -fnew-frontend
// expected-no-diagnostics
#ifndef HEADER
#define HEADER
#include "bodies-read-twice.cpp"
struct A {
  static Ref<A> create() { return adopt(*new A); }
};
#else
template <class T, class U = T> struct Ref {};
template <class T> Ref<T> adopt(T &) {
  using Same = Ref<T>;
  return Same();
}
#endif
