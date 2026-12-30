// Vectors in signatures whose type depends on the parameters of a template: names, deduction, overloads.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
typedef float V4 __attribute__((vector_size(16)));
typedef float E4 __attribute__((ext_vector_type(4)));
template <int N> void nothing(float __attribute__((vector_size(N))) *) {}
template <int N> int size(float __attribute__((vector_size(N))) p) { return N + sizeof(p); }
template <class T> T third(T __attribute__((vector_size(16))) * p, T) { return (*p)[2]; }
template <class T> int four(T __attribute__((vector_size(sizeof(T) * 4))) p) { return sizeof(p) + p[3]; }
template <class T, int N> int both(T __attribute__((vector_size(N))) p) { return N + p[0]; }
template <int N> int ext(float __attribute__((ext_vector_type(N))) * p) { return N + p->x; }
template <int N>
int twice(float __attribute__((ext_vector_type(N))) * p, float __attribute__((ext_vector_type(N))) * q) {
  return N + (p == q);
}
template <int N> int next(float __attribute__((ext_vector_type(N + 1))) * p) { return N + p->y; }
template <class T> int of(T __attribute__((ext_vector_type(4))) * p) { return sizeof(T) + p->w; }
// Another one with the same parameters is an overload.
template <class T> int kind(T __attribute__((vector_size(16)))) { return 1; }
template <class T> int kind(T __attribute__((ext_vector_type(4)))) { return 2; }
// In front of a declaration of a function it applies to the result.
#define VECTOR(n) __attribute__((vector_size(n)))
VECTOR(16) float same(V4 v) { return v; }
VECTOR(16) float *pointer(V4 *p) { return p; }
template <int N> VECTOR(N) float filled(float x) { return {x, x}; }
template <class T> struct Of {
  VECTOR(16) T member(T x);
  friend VECTOR(16) T add(Of, T x) { return {x, x + 1}; }
};
template <class T> VECTOR(16) T Of<T>::member(T x) { return {x, x + 2}; }
struct Base {
  virtual VECTOR(16) int get() { return {1, 2, 3, 4}; }
};
struct Derived : Base {
  VECTOR(16) int get() override { return {5, 6, 7, 8}; }
};
int main() {
  V4 v = {1, 2, 3, 4};
  E4 e = {5, 6, 7, 8};
  nothing<16>(&v);
  printf("%d %g %g %d %d\n", size<16>(v), third(&v, 1.f), third<float>(&v, 1), four(v), both<float, 16>(v));
  printf("%d %d %d %d %d\n", ext(&e), ext<4>(&e), twice(&e, &e), next<3>(&e), of(&e));
  printf("%d %d\n", kind(v), kind(e));
  Derived d;
  Base &b = d;
  printf("%g %g %g %g %d\n", same(v)[3], (*pointer(&v))[2], filled<16>(3)[1], filled<8>(4)[1], b.get()[2]);
  printf("%g %g\n", add(Of<float>(), 1)[1], Of<double>().member(2)[1]);
  printf("%d %d %d\n", (int)sizeof(same(v)), (int)sizeof(filled<8>(1)), (int)sizeof(Of<double>().member(1)));
}
