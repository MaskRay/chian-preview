// The choice between functions and conversions, and the names of functions.
// RUN: %S/Inputs/compare.sh %s %t
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
extern "C" int printf(const char *, ...);
#define P(x) printf(#x " %d\n", int(x))
void *operator new(size_t n) { void *p = malloc(n); return memset(p, 42, n); } void operator delete(void *p) noexcept { free(p); } void operator delete(void *p, size_t) noexcept { free(p); }
struct A { int i; A *me() { return this; } const A *me() const { return this; } }; struct B : A {}; struct C : B {};
struct ToC { C c; operator C &() { return c; } }; int f(A &) { return 1; } int f(B &) { return 2; } int f(int A::*) { return 3; } int f(int C::*) { return 4; }
struct S { int f(int) { return 1; } int f(char) { return 2; } }; struct R { int f(double) { return 3; } }; struct U : S, R { using S::f; using R::f; int f(char) { return 4; } };
struct Out { int operator<<(char *) { return 1; } int operator<<(const char *const &) { return 2; } }; struct To; struct From { operator To(); }; struct To { int i; To(int x) : i(x) {} To(const From &) : i(1) {} }; From::operator To() { return 2; } int take(const To &t) { return t.i; }
typedef int (*Fn)(); int one() { return 1; } int two() { return 2; } struct Calls { operator Fn() { return one; } operator Fn() const { return two; } };
enum Small { Zero, Max = 1 }; enum Large { Many = 0x80000000 }; int g(int) { return 1; } int g(unsigned) { return 2; } int g(long) { return 3; }
struct NonConst { int n = 0; NonConst() {} NonConst(NonConst &o) : n(o.n + 1) {} NonConst &operator=(NonConst &o) { n = o.n + 10; return *this; } }; struct Holds { NonConst n; };
struct Friend { int i; friend int hidden(Friend f) { return f.i; } }; struct V { int a = 1; }; struct V1 : virtual V {}; struct V2 : virtual V { int a = 2; }; struct V3 : V1, V2 {};
struct Mutable { mutable int i; }; static const Mutable changed = {1}, all[2] = {}; struct Static { static int f() { return 5; } static int i; }; int Static::i; int calls; Static make() { ++calls; return Static(); }
namespace n { extern "C" int shared(int); } extern "C" int shared(int x) { return x; } using n::shared; struct Copies { int i; }; Copies &(Copies::*assign)(const Copies &) = &Copies::operator=;
struct Raw { A a; int i; ~Raw() {} }; char *&unconst(const char *&s) { return const_cast<char *&>(s); }
namespace m { struct N { N() { printf("%s\n", __PRETTY_FUNCTION__); } int *f(void (*)(int), char) const { printf("%s\n", __PRETTY_FUNCTION__); return 0; } static void s(int, ...) { printf("%s\n", __PRETTY_FUNCTION__); } virtual void v() volatile { printf("%s\n", __PRETTY_FUNCTION__); } }; }
struct Three { Three(long) {} Three(unsigned) {} Three(double) {} }; int three(Three) { return 1; } int three(int) { return 2; }
struct Bytes { char *p; operator char *() const { return p; } operator const char *() const { return p + 1; } };
// An rvalue binds to a reference whose type has more qualifiers inside: to a temporary.
namespace related {
typedef const int *P; typedef int *Q; int x = 5; Q q = &x;
int f(const P &) { return 1; } int f(P &&) { return 2; } int g(P &&) { return 1; } int g(const Q &) { return 2; } int h(P &&p) { return *p; }
template <class K> struct Map { int operator[](const K &) { return 1; } int operator[](K &&) { return 2; } };
struct Gives { operator Q() { return q; } };
int run() {
  const P &same = q; P &&copy = static_cast<Q &&>(q); P &&list = {+q}; Map<P> m; int y = 7; q = &y;
  return *same * 1000000 + *copy * 100000 + *list * 10000 + (h(+q) + h(Gives())) * 100 + f(q) * 1000 + f(&x) * 10 + g(&x) + m[&x] + m[q];
}
}
int main() {
  P(related::run()); C c; ToC to; P(f(c)); P(f(to)); int A::*p = &A::i; P(f(p)); U u; P(u.f(1)); P(u.f('a')); P(u.f(1.0)); char s[4]; P(Out() << s); From from; P(take(from)); const Calls calls2{}; P(calls2()); P(Calls().operator Fn()());
  P(g(Zero)); P(g(Many)); int minus = -1; P(minus < Max); Holds h, h2(h); P(h2.n.n); h = h2; P(h.n.n); Friend fr = {6}; P(hidden(fr)); V3 v; P(v.a); P(v.V1::a);
  changed.i = 4; all[1].i = 5; P(changed.i + all[1].i); make().f(); make().i = 3; P(calls); P(shared(7)); Copies x = {1}, y = {2}; (x.*assign)(y); P(x.i);
  A a; P(A(a).me() == &a); P(static_cast<const A &>(a).me() == &a); const int A::*ca = &A::i; int B::*b = &B::i; P(ca == b); Raw *raw = new Raw(); P(raw->i); raw = new Raw[2](); P(raw[1].i); typedef C Pair[2]; delete new Pair; const char *text = "x"; unconst(text) = s; P(text == s);
  int bits = 0x3f800000; P((float &)bits == 1.0f); m::N n; n.f(0, 1); n.s(1); n.v(); P(three(1)); const Bytes bytes{s}; const char *second = bytes; P(second - s);
}
