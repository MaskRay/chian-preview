// RUN: %S/Inputs/verify.py %s -std=c++20
// Casts of nullptr and to enumerations, and casts that leave a type as it is.
using Null = decltype(nullptr);
enum E {};
enum L : long {};
enum class C {};
typedef int V __attribute__((vector_size(8)));
struct S {};
void refused(int *p, double d, Null n) {
  (void)(int)n;                      // expected-error {{loses information}}
  (void)(E)n;                        // expected-error {{to}}
  (void)(L)n;                        // expected-error {{to}}
  (void)(double)n;                   // expected-error {{}}
  (void)(V)p;                        // expected-error {{}}
  (void)(L)p;                        // expected-error {{to}}
  (void)reinterpret_cast<int>(n);    // expected-error {{loses information}}
  (void)reinterpret_cast<L>(p);      // expected-error {{to}}
  (void)reinterpret_cast<double>(d); // expected-error {{to}}
  (void)reinterpret_cast<Null>(n);   // expected-error {{to}}
  (void)const_cast<int &&>(1);       // expected-error {{const_cast}}
}
void accepted(int *p, int i, E e, C c, Null n, V v) {
  (void)(long)n, (void)(bool)n, (void)static_cast<bool>(n), (void)reinterpret_cast<long>(n), (void)(int *)n;
  (void)reinterpret_cast<int>(i), (void)reinterpret_cast<E>(e), (void)reinterpret_cast<C>(c);
  (void)reinterpret_cast<int *>(p), (void)(Null)0, (void)static_cast<Null>(0), (void)(V)1L, (void)reinterpret_cast<V>(v);
  (void)const_cast<S &&>(S()), (void)const_cast<int &&>(i), (void)(const int &&)1;
}
struct Double {
  operator double() const;
};
void vectors(V v, double d, int *p, Double x) {
  (void)(double)v; // expected-error {{to}}
  (void)(int *)v;  // expected-error {{to}}
  (void)(V)d;      // expected-error {{to}}
  enum Long : long { Value };
  (void)(V)Value; // expected-error {{to}}
  (void)(long)v;
  (void)p[x];      // expected-error {{}}
  (void)(p + x);   // expected-error {{invalid operands}}
}
