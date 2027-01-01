// Constructors that a class inherits, also for a virtual base. Their names contain the class that declares them.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
struct L { int v; L() : v(-1) {} L(int x) : v(x) {} };
struct M { int v; M(int x) : v(x) {} };
struct D : virtual L { using L::L; int d = 7; };
struct E : D { using D::D; int e = 8; };
struct F : virtual M { using M::M; };
struct G : F { using F::F; int g = 9; };
struct H : L { using L::L; M m = 5; };
struct V1 : virtual L { using L::L; int a = 1; };
struct V2 : virtual L { using L::L; int b = 2; };
struct J : V1, V2 { using V1::V1; using V2::V2; };
struct Many {
  int v;
  template <class T> Many(T *p, T x) : v(x + !p) {}
  template <class... T> explicit Many(int x, T &&...) : v(x + sizeof...(T)) {}
};
struct N : Many { using Many::Many; int n = 3; };
struct O : virtual Many { using Many::Many; O() : Many(0) {} int o = 4; };
namespace scope {
template <class T> struct B {
  T t;
  B(T t) : t(t) {}
  B(B<T *> *, int x) : t(x) {}
  struct In { T in; In(T t) : in(t) {} };
};
template <class T> struct C : B<T> { using B<T>::B; T u = 6; };
struct I : B<char>::In { using B<char>::In::In; int i = 7; };
struct J : C<long> { using C<long>::C; int j = 8; };
} // namespace scope
int more() {
  int i = 0;
  N a(&i, 1), b(2, 'a', 2L);
  scope::C<int> c(3), d((scope::B<int *> *)0, 4);
  scope::I e('a');
  scope::J f(5L);
  O g(&i, 6), h(7, 1, 2, 3);
  return a.v + a.n + b.v * 10 + c.t * 100 + d.t * 1000 + d.u * 10000 + e.in + e.i + f.t + f.u + f.j + g.v + h.v * h.o;
}
// Only one of two bases of the same type gets the arguments.
namespace same_types {
struct A { int v; A() : v(1) {} A(int i) : v(i) { printf("A(%d)\n", i); } };
struct V : virtual A {};
struct B : A { using A::A; };
struct C : V, B { using B::B; };
struct D : virtual A { using A::A; };
struct E : D, B { using D::D; };
void print() {
  C c(2);
  E e(3);
  printf("%d %d %d %d\n", c.V::v, c.B::v, e.D::v, e.B::v);
}
} // namespace same_types
int main() {
  same_types::print();
  printf("%d\n", more());
  J j(5);
  printf("%d %d %d\n", j.v, j.a, j.b);
  D d(1); E e(2); F f(3); G g(4); H h(6);
  printf("%d %d %d %d %d %d %d %d %d\n", d.v, d.d, e.v, e.d, e.e, f.v, g.v, g.g, h.v + h.m.v);
}
