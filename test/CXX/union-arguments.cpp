// Arguments of templates with unions, vectors and complex numbers: which member a union has is a part of the value.
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);
template <class, class> constexpr bool same = false;
template <class T> constexpr bool same<T, T> = true;
template <auto> struct A {};

union U {
  int i, j;
  constexpr U(int i) : i(i) {}
  constexpr U(unsigned j) : j(j) {}
  constexpr U() {}
};
template <U u> struct Passed { using T = A<u>; };
static_assert(!same<A<U(0)>, A<U(0u)>> && !same<A<U(0)>, A<U{}>> && !same<A<U(3)>, A<U(3u)>>);
static_assert(same<Passed<U(3u)>::T, A<U(3u)>> && same<Passed<U(0u)>::T, A<U(0u)>> && same<Passed<U{}>::T, A<U{}>>);
void names(A<U(0)>, A<U(-3)>, A<U(0u)>, A<U(3u)>, A<U{}>) {}

extern const char text[] = "text";
struct Pair { int a, b; };
union V { int i; float f; Pair s; short h[3]; int j; double d; const char *p; };
struct W { int x; V v; union { long q; struct { char r; }; }; };
template <V v> void f() {}
template <W w> const W *g() { return &w; }
template void f<V{}>();
template void f<V{.i = 5}>();
template void f<V{.j = 5}>();
template void f<V{.j = 0}>();
template void f<V{.f = 2.5f}>();
template void f<V{.s = {}}>();
template void f<V{.s = {0, 2}}>();
template void f<V{.h = {1, 0, 3}}>();
template void f<V{.p = text}>();
template const W *g<W{}>();
template const W *g<W{0, {}, {.r = 0}}>();

union Bits { int : 1, a : 5, : 2, b : 3; };
union Empty { int : 1; };
struct Around { Empty e; };
void names(A<Bits{.a = 0}>, A<Bits{.a = 1}>, A<Bits{.b = 0}>, A<Bits{.b = 1}>, A<Empty{}>, A<Around{}>) {}

template <V v> constexpr V id() { return v; }
template <V v, int k> auto read() {
  if constexpr (k == 0)
    return v.s.a * 10 + v.s.b;
  else if constexpr (k == 1)
    return v.d;
  else
    return v.p[1];
}

typedef float F4 __attribute__((vector_size(16)));
typedef int I4 __attribute__((vector_size(16)));
typedef _Complex int CI;
struct X { F4 v; I4 w[2]; CI c; };
template <X x> float sum() { return x.v[1] + x.w[1][2] + __imag__ x.c; }
template <I4 v> constexpr int second(A<v>) { return v[1]; }
static_assert(second(A<I4{1, 2}>()) == 2 && same<A<I4{1, 2}>, A<I4{1, 2, 0, 0}>> && !same<A<I4{1}>, A<I4{2}>>);
template <F4 v> float last() { return v[3]; }
template <CI c> int complex() { return __real__ c * 10 + __imag__ c; }

// Pointers to members: one to the first member is not null.
struct M { int a, b; };
union Q { int M::*p; int i; };
struct Outer { int n; Q q; };
template <Outer o> int which() { return (o.q.p == nullptr) + 2 * (o.q.p == &M::a); }

// Pointers to members of a base, converted to the derived class, are other values than those of the base.
struct Pad { int p; };
struct B : Pad, M { int g() { return a * 10 + b; } };
struct D : Pad, B { int d; } object;
struct Members { int D::*p; int (D::*f)(); };
constexpr int D::*converted = &M::b;
constexpr int B::*down = static_cast<int B::*>(&D::d);
template <auto p> int get() { if constexpr (requires { object.*p; }) return object.*p; else return -1; }
template <int B::*p> int from_base() { return static_cast<B &>(object).*p; }
template <int (D::*f)()> int call() { return (object.*f)(); }
template <Members m> int both() { return object.*m.p * 100 + (object.*m.f)(); }

int main() {
  object.a = 1, object.b = 2, object.d = 3;
  printf("%d %d %d %d\n", get<&M::b>(), get<(int D::*)&M::b>(), get<converted>(), get<(int D::*)&D::d>());
  printf("%d %d %d\n", from_base<down>(), call<(int (D::*)())&B::g>(), both<Members{&M::a, &B::g}>());
  printf("%d %g %c\n", read<V{.s = {1, 2}}, 0>(), read<id<V{.d = 4.5}>(), 1>(), read<V{.p = text}, 2>());
  constexpr W a = {1, {2}, {3}}, b = {1, {.j = 2}, {3}};
  printf("%d %d %d\n", g<a>() == g<W{1, {2}, {3}}>(), g<a>() == g<b>(), g<W{1, {.j = 2}, {.r = 'x'}}>()->r);
  printf("%g %g\n", sum<X{}>(), sum<X{{1, 2}, {{}, {0, 0, 7}}, {0, 5}}>());
  printf("%g %d %d\n", last<F4{1, 2, 3, 4}>(), complex<CI{4, 2}>(), complex<CI{0, 5}>());
  printf("%d %d %d %d\n", which<Outer{}>(), which<Outer{0, {nullptr}}>(), which<Outer{0, {&M::a}}>(), which<Outer{0, {&M::b}}>());
}
