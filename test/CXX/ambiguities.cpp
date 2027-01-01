// What could be a declaration or an expression, a type or another name.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
struct T { int v; T(int x = 0) : v(x) {} T(int a, int b) : v(a * 10 + b) {} explicit operator bool() const { return v; } T operator()(int x) { return v + x; } int operator->*(int x) { return v * x; } };
int a, B = 2; struct B { struct C { static int a; }; int m; }; int B::C::a = 4; struct D : ::B::C {}; struct E : B { int n; };
int f(int (*g)(int), int x) { return g(x); } int twice(int x) { return 2 * x; } bool test() { return a++ < 2; }
struct P { struct X { int i; }; }; struct Q : P { int X(); struct X x; }; int Q::X() { struct X y = {6}; return y.i + x.i; }
struct Self { static Self all[2]; int i; }; Self Self::all[2] = {{1}, {2}};
struct Outer { enum Kind { One, Two }; static enum Kind kind; class Inner; class Base { public: int b = 7; }; }; enum Outer::Kind Outer::kind = Two; class Outer::Inner : public Base {};
struct Tags { int (*read)(struct Late *, int); }; static int readLate(struct Late *Late, int i) { return i + !Late; }
namespace { union { int one; float two; }; } union Number { T t; int i; Number(int x) : i(x) {} Number(T x) : t(x) {} };
struct Named { union { int i; T t; }; int j; Named() : t(8), j(9) {} Named(int x) : i(x), j(1) {} };
struct Base { Base(void *p) : self(p) {} virtual ~Base() {} void *self; }; struct Virtual { int v = 3; }; struct Uses : Base, virtual Virtual { Uses() : Base(this) {} int get() { return v + (self == this); } };
int main() {
  T(x); T y(3), z(T(4)); T(*p)(&y); T w((int(B))); printf("%d %d %d %d\n", x.v, z.v, p->v, w.v); int(q)(5); T(q, 1), printf("%d\n", q);
  T h(int(*)(int)); printf("%d %d\n", f(twice, 4), T(y)(5).v); printf("%zu %d\n", sizeof(T(1)), y->*3);
  if (bool(test())) printf("test\n"); while (int(a) < 3) ++a; if (int n = a) printf("%d\n", n); if (bool(t)(a > 1); t) printf("t\n"); for (int i = 0; bool(i < 2); ++i) printf("%d", i); printf("\n");
  E e; e.B::m = 1, e.n = B; printf("%d %d %d\n", ::B::C::a, D::a, e.m + e.n); Q o; o.x.i = 1; printf("%d %d\n", o.X(), Self::all[1].i); Outer::Inner in; printf("%d %d\n", Outer::kind, in.b);
  Tags tags = {readLate}; printf("%d\n", tags.read(nullptr, 1)); one = 5; printf("%d\n", one); union { int u; char c[4]; }; u = 'a'; printf("%c\n", c[0]);
  Number number(3), other(T(4)); printf("%d %d\n", number.i, other.t.v); Named named, second(5); printf("%d %d %d\n", named.t.v, named.j, second.i); Uses uses; printf("%d\n", uses.get());
  y.~T(); (y.T::~T)(); typedef int I; I i = 2; ((i.~I))(); struct Local { int l = 4; } *local = new struct Local; printf("%d\n", local->l); delete local;
  T either = T(3) ?: T(4); printf("%d\n", either.v);
  T pair(int(x1), int(x2)); T called(int (*)(int(x3), int(x4)), int(x5)); printf("%d %d\n", pair(1, 2).v, called(nullptr, 3).v);
  int j = 0, k = 0; 1 ? j : k = 5; (void)(0 ? 1 : k = 6); printf("%d %d\n", j, k); (1 ? j : k) = 7; printf("%d %d\n", j, k);
  int(j), k++; T(j), ++k; T(y)(1), k += 2; for (int(j), k++; k < 20; int(j), k++) ; printf("%d %d\n", j, k); { int(j), k(3); T(y)(1), *p = &y; printf("%d %d\n", k, p->v); }
  auto(y).v; auto(j), k++; auto(p)->v++; auto(j + 1); auto((y)(2)); for (auto(j), k++; auto(y)(0)(0).v > 40;) ; auto (g)(z), (m)(y); auto (n) = m.v + g.v; printf("%d %d %d %d\n", j, k, p->v, n);
}
T pair(int x, int y) { return {x, y}; } T called(int (*)(int, int), int x) { return x; }
