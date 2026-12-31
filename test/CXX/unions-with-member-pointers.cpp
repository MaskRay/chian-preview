// A null pointer to a member is -1: a union whose first member has one must not keep it below the value of another.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t output
extern "C" int printf(const char *, ...);
struct M { int a, b; };
struct Str { int x; Str(int x) : x(x) {} ~Str() { printf("~%d\n", x); } };
struct WithStr { Str s; int a[2]; };
union U { int M::*p; int k; double d; int bits : 5; short s[4]; struct { short h[3]; int M::*q; } t; };
struct In { U u; int z[2]; };
union Destroyed { int M::*p; WithStr w; ~Destroyed() { w.~WithStr(); } };
union Default { int M::*p; int a[3] = {1}; };
union Constructed { int M::*p; In i; Constructed(int k) : i{{.k = 0}, {k}} {} };

void show(const U &k, const U &d, const U &bits, const U &s, const U &t) {
  printf("%d %g %d %d %d %d %d %d\n", k.k, d.d, bits.bits, s.s[0], s.s[1], s.s[3], t.t.h[1], t.t.q == nullptr);
}

constexpr U make(int i, short v) {
  switch (i) {
  case 0: return {.k = 0};
  case 1: return {.d = 0};
  case 2: return {.bits = 0};
  case 3: return {.s = {v}};
  default: return {.t = {{v}}};
  }
}
U globals[] = {{.k = 0}, {.d = 0}, {.bits = 0}, {.s = {5}}, {.t = {{1}}}};
constexpr U constants[] = {make(0, 5), make(1, 5), make(2, 5), make(3, 5), make(4, 5)};
In in{{.s = {5}}, {1}};
Default def;

__attribute__((noinline)) void locals(int k, short v) {
  U u[] = {{.k = 0}, {.d = 0}, {.bits = 0}, {.s = {v}}, {.t = {{v}}}};
  show(u[0], u[1], u[2], u[3], u[4]);
  Destroyed e{.w = {k, {k}}};
  Constructed c(k);
  Default *h = new Default;
  printf("%d %d %d %d %d %d\n", e.w.a[0], e.w.a[1], c.i.u.k, c.i.z[1], h->a[0], h->a[2]);
}

// In a union inside a union each has a member of its own.
union Inner { int M::*p; int n; int M::*q; };
union Outer { char c; Inner i[2]; Inner j; };
constexpr Outer o1{.i = {{.p = &M::a}, {.n = 3}}}, o2{.j = {.q = &M::a}};
static_assert(o1.i[0].p == &M::a && o1.i[1].n == 3 && o2.j.q == &M::a);

int main() {
  show(globals[0], globals[1], globals[2], globals[3], globals[4]);
  show(constants[0], constants[1], constants[2], constants[3], constants[4]);
  printf("%d %d %d\n", in.u.s[1], in.z[0], def.a[2]);
  locals(4, 7);
  const Outer *volatile p = &o1, *volatile q = &o2;
  printf("%d %d %d\n", p->i[0].p == &M::a, p->i[1].n, q->j.q == &M::a);
}
