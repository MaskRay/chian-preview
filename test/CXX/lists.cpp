// Braces as arguments and results, and constructors that a using declaration inherits.
// RUN: %S/Inputs/compare.sh %s %t
#include <initializer_list>
extern "C" int printf(const char *, ...);
struct T { int i, j; T(int i = 0, int j = -1) : i(i), j(j) { printf("T%d,%d ", i, j); } T(const T &o) : i(o.i), j(o.j) { printf("copy%d ", i); } ~T() { printf("~T%d ", i); } T &operator=(const T &o) { i = o.i, j = o.j; printf("= "); return *this; } int operator[](T k) { return i + k.i; } };
struct Pair { int a; double b; }; struct Nested { Pair p; T t; int rest[2]; }; struct Explicit { int i; explicit Explicit(int i) : i(i) {} Explicit(double, int j) : i(j) {} }; struct Move { T t; Move(T &&t) : t(t) {} };
void byValue(T t, int i = 7) { printf("value%d,%d,%d\n", t.i, t.j, i); } void byReference(const T &t) { printf("ref%d\n", t.i); } void byRvalue(T &&t) { printf("rvalue%d\n", t.i); } void aggregate(Pair p, const Nested &n) { printf("%d %g %d %g %d %d\n", p.a, p.b, n.p.a, n.p.b, n.t.i, n.rest[1]); }
int which(int) { return 1; } int which(Pair) { return 2; } int which(const char *, T) { return 3; } int array(const int (&a)[3]) { return a[0] + a[2]; } int scalar(int i, const long &l) { return i + l; } T defaults(T t = {3, 4}, Pair p = {}) { return {t.i, p.a}; } int one(Explicit e) { return e.i; } Pair pair(int i) { return {i, 0.5}; } const T &same(const T &t) { return {t}; }
struct Base { int b; T t; Base(int b, T t = {1}) : b(b), t(t) { printf("Base%d,%d ", b, t.i); } explicit Base(const char *s) : b(s[0]) {} Base(long, T &&t, const T &u) : b(t.i + u.i) {} protected: Base(double d) : b(d) {} };
struct Derived : Base { using Base::Base; int d = b * 2; T u{d}; Derived(const char *s) : Base(1), d(s[1]) {} }; struct Again : Derived { using Derived::Derived; }; struct Other { int o = 5; Other() = default; Other(unsigned char *) {} }; struct Both : Other, Base { using Base::Base; using Other::Other; }; struct Virtual : virtual Base { using Base::Base; int v = b + 1; Virtual() : Base(9) {} }; struct Below : Virtual { Below() : Base(5) {} }; struct Dynamic : Base { using Base::Base; virtual int f() { return b; } };
int sized(const int (&)[2]) { return 2; } int sized(const int (&)[3]) { return 3; } int moved(const Pair &) { return 1; } int moved(Pair &&) { return 2; } enum Byte : unsigned char { low, high }; enum class Scoped : long; int under(char) { return 1; } int under(int) { return 2; } enum Small : char { small }; struct Refs { const T &t; const int &i; }; int refs(const Refs &r) { return r.t.i + r.i; }
struct Defaulted { int i; Defaulted() = default; }; struct Outside { enum E : int; int f(); static const int value = 5; }; enum Outside::E : int { first = 3, second }; int Outside::f() { return second; } constexpr int Outside::value; namespace outer { inline namespace inner { int f(int); } int g(); } int outer::f(int i) { return i + g(); } int outer::g() { return 1; }
struct Two { int first; }; struct Three : Pair, Two {}; struct Call { int operator()() { return 3; } int operator++(int) { return 4; } };
// A list of one function makes a temporary for a reference to a class, and binds a reference to a function to it.
struct Handler { void (*f)(int); int tag; };
void shout(int i) { printf("shout%d ", i); }
void take(Handler &&h) { h.f(h.tag + 1); }
void keep(const Handler &h) { h.f(h.tag + 2); }
void handlers() { Handler h{}; h = {shout}; h.f(1); take({shout}); keep({&shout}); const Handler &r = {shout}; r.f(4); void (&direct)(int) = {shout}; direct(5); printf("\n"); }
// A number is a better match for {1} than a std::initializer_list whose elements need a conversion function or constructor.
namespace numbers_and_lists {
struct FromBool { FromBool(bool) {} };
int f(std::initializer_list<FromBool>) { return 1; }
int f(int) { return 2; }
int g(std::initializer_list<FromBool>) { return 1; }
int g(const int (&)[2]) { return 2; }
int h(std::initializer_list<FromBool>) { return 1; }
int h(const FromBool &) { return 2; }
void test() {
  int i = 0;
  printf("%d %d %d\n", f({i}), g({i, i}), h({i}));
}
} // namespace numbers_and_lists
// T({x, y}) does not copy what the list makes, but the copy of a base can.
namespace copies_of_lists {
struct A {
  int x;
  A(int x, int y = 0) : x(x + y) {}
  A(const A &a, int = 0) : x(a.x + 100) {}
};
struct Moved {
  int x;
  Moved(int, int) : x(1) {}
  Moved(const Moved &) : x(2) {}
  Moved(Moved &&) : x(3) {}
};
struct B : A {
  A member;
  B() : A({1, 2}), member({3, 4}) {}
};
void test() {
  A a({1, 2}), *p = new A({3, 4}), b({a});
  B c;
  printf("%d %d %d %d %d %d\n", a.x, p->x, b.x, Moved({1, 2}).x, c.x, c.member.x);
  delete p;
}
} // namespace copies_of_lists
// .x{1} can call an explicit constructor.
namespace direct_designators {
struct Explicit {
  int n;
  explicit Explicit(int n) : n(n) {}
  Explicit(double) : n(-1) {}
};
struct A { Explicit e; int k = 5; };
void test() {
  A a{.e{3}}, b{.e{4}, .k = 6};
  printf("%d %d %d %d\n", a.e.n, a.k, b.e.n, b.k);
}
} // namespace direct_designators
// The designated value is not that of the base, though it has the class of it.
namespace designators_beside_bases {
struct Base { int n = 1; };
struct A : Base { Base b; int k = 4; };
void test() {
  A a{.b = Base{5}}, *p = new A{.b = Base{6}, .k = 7};
  printf("%d %d %d %d %d %d\n", a.n, a.b.n, a.k, p->n, p->b.n, p->k);
  delete p;
}
} // namespace designators_beside_bases
// {{i}} makes an object of a class, but does not bind a reference to i.
namespace lists_in_lists {
struct A { A(int &) {} };
int f(int &) { return 1; }
int f(A) { return 2; }
void test() {
  int i = 0;
  A a({{i}});
  printf("%d %d\n", f({i}), f({{i}}));
}
} // namespace lists_in_lists
int main() {
  handlers();
  byValue({1, 2}), byValue({3}), byValue({}, {}), byValue({4}, {5}); byReference({6, 7}), byRvalue({8}); aggregate({1, 2.5}, {{3, 4.5}, {5}, {6, 7}}); aggregate({}, {.p = {.a = 1}, .rest = {1, 2}}); aggregate({1}, {{}, 3, {}});
  printf("%d %d %d %d %d %d\n", which({1}), which({1, 2}), which({}, {1}), array({1, 2, 3}), scalar({}, {4}), one({1.0, 5})); T t; t = {5, 6}; printf("%d %d %d\n", t.i, t.j, t[{4}]); T u = defaults(); printf("%d %d\n", u.i, u.j); printf("%d %g %d\n", pair(3).a, pair(4).b, &same(t) == &t); Move m(T(7)); const int (&r)[2] = {3, 4}; const T &x{8}; int &&y = {9}; printf("%d %d %d\n", r[1], x.i, y);
  int *p = new int[3]{1, 2}; Pair *q = new Pair[2]{{1, 2}, {3}}; printf("%d %d %d\n", p[1], p[2], q[1].a); delete[] p, delete[] q; T *o = new T[3]{{1, 2}, 3}; delete[] o; printf("\n");
  { Derived d(4); printf("%d %d\n", d.b, d.d); Derived e(5, {6}), f(1l, T(2), T(3)), g("ab"); printf("%d %d %d\n", e.t.i, f.b, g.d); Again a(7, 8); printf("%d %d\n", a.t.i, a.d); Both b(2), c((unsigned char *)nullptr == nullptr ? 3 : 4, T(1)); printf("%d %d\n", b.o, c.b); } printf("\n");
  { Virtual v(3), w; Below b; printf("%d %d %d\n", v.v, w.v, b.v); Dynamic d(6); Dynamic *p = &d; printf("%d\n", p->f()); } printf("\n");
  printf("%d %d %d %d %d\n", sized({1}), sized({1, 2, 3}), moved({1, 2}), under(small), refs({{1}, {2}})); decltype(nullptr) null = 0; char *pointer = 0; printf("%d %d %d\n", Byte{1}, int(Scoped{7}), pointer == null);
  Outside x1; Three three; three.first = 6; printf("%d %d %d %d %d\n", x1.f(), Outside::second, *&Outside::value, outer::f(2), static_cast<Two &&>(three).first); printf("%d %d\n", (Call())(), (Call())++); if ([[maybe_unused]] auto [a, b] = pair(1); a) printf("%d\n", a);
  numbers_and_lists::test();
  copies_of_lists::test();
  direct_designators::test();
  designators_beside_bases::test();
  lists_in_lists::test();
}
