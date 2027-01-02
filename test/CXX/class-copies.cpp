// Copies of classes: when there is one, of what, and in which order.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...); extern "C" int vprintf(const char *, __builtin_va_list);
namespace n0 {
int last;
int f(int i) { printf("%d ", i); return i; }
struct A { int _i; A(int i) : _i(f(i)) {} A &memfn(int i, int j) { f(j); return *this; } int operator<<(int i) { return 0; } A &operator=(const A &) { return *this; } A &operator+=(int i) { return *this; } };
struct B { int _i; B() : _i(0) {} B(int i) : _i(f(i)) {} };
int operator>>(A &, int i) { return 0; }
A a(0); A *afn(int i) { f(i); return &a; } A &aref(int i) { f(i); return a; } B b; B bval(int i) { return B(i); } B &bref(int i) { f(i); return b; }
static int si; int *ip(int i) { f(i); return &si; } int &iref(int i) { f(i); return si; } auto pmff(int i) { f(i); return &A::memfn; }
void run() {
  A(1).memfn(f(2), 3).memfn(f(4), 5); printf("a\n"); aref(6).memfn(f(7), 8); printf("b\n"); (aref(9).*pmff(10))(f(11), 12); printf("c\n");
  afn(12)->memfn(f(13), 14); printf("d\n"); (afn(15)->*pmff(16))(f(17), 18); printf("e\n"); aref(19) = A(18); printf("f\n"); iref(21) = f(20); printf("g\n"); aref(23) += f(22); printf("h\n"); bref(25) = bval(24); printf("i\n"); (f(27), b) = bval(26); printf("j\n");
  int ar[4] = {}; int i = 0; ar[i++] = i; printf("%d k\n", ar[0]); afn(20)[f(21) - 21].memfn(f(22), 23); printf("l\n"); ip(24)[f(25) - 25] = 0; printf("m\n"); aref(24) << f(25); printf("n\n"); iref(26) << f(27); printf("o\n"); aref(26) >> f(27); printf("p\n"); iref(28) >> f(29); printf("q\n");
}
}
namespace n1 {
struct A { A() : a(6) { printf("c "); } ~A() { printf("d "); } explicit A(const A &x) : a(x.a) { printf("cc "); } template <typename T> A(const T &x) : a(x.a) { printf("tc "); } int a; };
void run() { A a[2]; { auto [b, c] = a; printf("1\n"); } { auto [b, c]{a}; printf("2\n"); } { auto [b, c](a); printf("3\n"); } }
}
namespace n2 {
struct A { int i; operator int *() { return &i; } operator bool() const { return i; } }; A a; int *g(A &x) { return x; } int *h() { return a; }
void run() { int *p = a; int *q; q = a; int *r(a); int *s = static_cast<int *>(a); int *t = {a}; int *u = (int *)a; printf("%d %d %d %d %d %d %d %d\n", p == &a.i, q == &a.i, r == &a.i, s == &a.i, t == &a.i, u == &a.i, g(a) == &a.i, h() == &a.i); }
}
namespace n3 {
struct S { int a, b; int *me() { return &a; } }; struct D : S { int c; }; S f(S s) { s.a++; return s; }
void v(int n, ...) { __builtin_va_list l; __builtin_va_start(l, n); S s = __builtin_va_arg(l, S); printf("%d %d ", s.a, s.b); __builtin_va_end(l); }
void run() { S s{1, 2}, t{3, 4}; bool c = s.a == 1; S u = c ? s : S{7, 8}; S w = c ? S{7, 8} : t; (c ? s : t).a = 5; S x = (c, s); v(1, s); v(1, (c, t)); printf("%d %d %d %d\n", u.a, w.a, s.a, x.a);
  try { throw s; } catch (S e) { printf("%d ", e.a); } S arr[2] = {s, t}; S *p = new S(s); S q = *p; q = c ? s : t; q = f(s); D d; d.a = 9; S y = d; s = d; S &r = (s = t); r.a++; printf("%d %d %d %d %d %d %d\n", arr[1].a, p->b, q.a, y.a, s.a, S(s).me() == s.me(), (c ? s : S{1, 2}).me() == s.me());
  auto l = [s]() mutable { s.a++; return s; }; printf("%d %d\n", l().a, l().a); const S cs = s; S z(cs); S zz = static_cast<S>(cs); S e = ({ S k = z; k; }); printf("%d %d %d\n", z.a, zz.a, e.a); (void)s; s; S chain = (s = t); q = s = t; S last = (c, s = t); printf("%d %d %d\n", chain.a, q.a, last.a); volatile S vs = {1, 2}; printf("%d\n", vs.a); }
}
namespace n4 {
int n; template <class T> struct Foo { Foo() { n--; printf("c "); } Foo(const Foo &) { n--; printf("cc "); } ~Foo() { n++; printf("d "); } };
struct D {};
void run() { { auto fn = [](const Foo<D> &x) { return (x); }; Foo<D> a; fn(a); printf("%d\n", n); } printf("%d\n", n); }
}
namespace n5 { // A constant variable is the result, too.
struct T { T() { printf("c "); } T(const T &) { printf("cc "); } T(T &&) { printf("mc "); } ~T() { printf("d "); } };
T make() { const T t; return t; }
void run() { { T t = make(); } printf("\n"); }
}
namespace n6 { // A base is copied, as the whole object of a function has its virtual bases at other places.
struct V { int v; V() : v(1) { printf("V "); } V(const V &) { printf("Vc "); } ~V() { printf("~V "); } }; struct B : virtual V { int b; B() : b(2) {} B(const B &o) : V(o), b(o.b) { printf("Bc "); } ~B() { printf("~B "); } };
B make() { return B(); } struct C : B { int c; C() : B(make()), c(3) {} C(int) : C(C()) {} C(const C &o) : B(o), c(o.c) { printf("Cc "); } }; struct D : B { D(bool x) : B{x ? make() : B()} {} }; struct M { B m; M() : m(make()) {} };
struct From { operator B() { return make(); } explicit operator V() { return V(); } }; struct E : B { E() : B(From()) {} }; struct F : V { F() : V(From()) {} };
void run() { { C c; printf("%d %d\n", c.b, c.c); } { C c(1); printf("%d\n", c.c); } { D d(true); printf("\n"); } { M m; printf("\n"); } { E e; printf("%d\n", e.b); } { F f; printf("\n"); } }
}
// Before C++23, a returned variable is an rvalue only for a constructor of the result.
namespace n7 {
struct T { operator int() && { return 1; } operator int() & { return 2; } };
struct U { int i; U(T &&) : i(3) {} U(T &) : i(4) {} };
int scalar(T x) { return x; }
U object(T x) { return x; }
void run() { printf("%d %d\n", scalar(T()), object(T()).i); }
}
// A conditional is no name of a variable, also if its condition is a constant: it is copied.
namespace n8 {
struct T { int i; T(int i) : i(i) {} T(const T &o) : i(o.i) { printf("copy%d ", i); } T(T &&o) : i(o.i) { printf("move%d ", i); } ~T() {} };
T parameter(T x) { return true ? x : x; }
template <bool B> T variable() { T x(2), y(3); return B ? x : y; }
void run() { parameter(1); variable<true>(); variable<false>(); printf("%d\n", (true ? T(4) : T(5)).i); }
}
int main() { n0::run(); n1::run(); n2::run(); n3::run(); n4::run(); n5::run(); n6::run(); n7::run(); n8::run(); }
