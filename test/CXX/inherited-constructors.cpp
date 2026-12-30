// Constructors that a class inherits, also for a virtual base.
// RUN: env LAMVILFLAGS=-fnew-frontend %S/Inputs/compare.sh %s %t output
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
int main() {
  J j(5);
  printf("%d %d %d\n", j.v, j.a, j.b);
  D d(1); E e(2); F f(3); G g(4); H h(6);
  printf("%d %d %d %d %d %d %d %d %d\n", d.v, d.d, e.v, e.d, e.e, f.v, g.v, g.g, h.v + h.m.v);
}
