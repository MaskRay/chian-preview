// A template that a class has hides the one with the same parameters that a using-declaration names.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
#include <cstddef>
#include <cstdio>
struct Base {
  template <class T> static const char *f(T, void *) { return "Base::f"; }
  template <class T, size_t N> static const char *g(T (&)[N]) { return "Base::g"; }
  template <class T> const char *h(T) const { return "Base::h const"; }
  template <class T> static const char *only(T) { return "Base::only"; }
};
template <class X> struct Derived : Base {
  using Base::f, Base::g, Base::h, Base::only;
  template <class A> static const char *f(A, void *) { return "Derived::f"; }
  template <class A, size_t M> static const char *g(A (&)[M]) { return "Derived::g"; }
  template <class T> const char *h(T) { return "Derived::h"; }
  static const char *only(int *) { return "Derived::only"; }
};
int main() {
  int a[3];
  Derived<int> d;
  const Derived<int> c;
  std::printf("%s %s %s %s %s %s\n", d.f(1, a), d.g(a), d.h(1), c.h(1), d.only(1), d.only(a));
}
