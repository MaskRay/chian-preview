// Enumerators behind decltype
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
enum class E { a, b };
enum F { f1 };
E x;
F y;
auto v1 = decltype(x)::a;
auto v2 = decltype(y)::f1;
namespace n {
struct S {
  enum class G { g } m;
  enum H { h } k;
  static E s;
};
S o;
} // namespace n
auto v3 = decltype(n::o.m)::g;
auto v4 = decltype(n::S::k)::h;
auto v5 = decltype(n::S::s)::b;
typedef E E2;
E2 z;
static_assert(decltype(z)::b == E::b && int(decltype(z)::b) == 1);
static_assert(__is_same(decltype(v1), E) && __is_same(decltype(v3), n::S::G));
decltype(n::o)::G v7 = decltype(n::o)::G::g;
int f(E p) {
  E l = decltype(p)::a;
  auto b = decltype(l)::b;
  decltype(l) c = decltype(E())::a;
  enum class L { q } m = decltype(m)::q;
  switch (p) {
  case decltype(p)::a:
    return 1;
  case decltype(l)::b:
    return 2;
  }
}
template <class T> void g(T t) {
  E l = decltype(l)::a;
  auto b = decltype(t)::a, c = decltype(x)::b, d = decltype(T())::b;
}
template void g(E);
decltype(x)::c missing1; // expected-error {{no type named 'c' in 'E'}}
decltype(x) missing2 = decltype(x)::Missing; // expected-error {{no member named 'Missing' in 'E'}}
