// Names that using declarations bring into blocks, those that arguments lead to, and template parameters of what is
// defined outside of its namespace.
// RUN: %S/Inputs/compare.sh %s %t
extern "C" int printf(const char *, ...);

namespace blocks {
namespace A {
struct ck {
  int a;
};
int v = 5;
enum E { e = 7 };
typedef long lg;
int f() { return 1; }
template <class T> struct Tm {
  T t;
};
} // namespace A
int v = 9, e = 10;
struct ck {};
int f() { return 2; }
template <class T> int g(T) {
  using A::ck;
  using A::e;
  using A::f;
  using A::lg;
  using A::Tm;
  using A::v;
  ck c{3};
  Tm<char> t{1};
  {
    using blocks::v;
    if (v != 9)
      return 1;
  }
  auto l = [] { return v + e; };
  return sizeof(lg) == 8 && v == 5 && e == 7 && f() == 1 && c.a == 3 && t.t && l() == 12 ? 0 : 3;
}
int run() {
  using A::ck;
  using A::e;
  using A::f;
  using A::lg;
  using A::Tm;
  using A::v;
  ck c{3};
  Tm<char> t{1};
  {
    using blocks::v;
    if (v != 9)
      return 1;
  }
  auto l = [] { return v + e; };
  return g(1) + (sizeof(lg) == 8 && v == 5 && e == 7 && f() == 1 && c.a == 3 && t.t && l() == 12 ? 0 : 3);
}
} // namespace blocks

namespace types {
namespace A {
namespace B {
struct ck {
  using type = ck;
};
struct cl {};
} // namespace B
} // namespace A
template <class T, class U> constexpr bool same = __is_same(T, U);
template <class R> int f(int i) {
  switch (i) {
  case 1:
    return 5;
  case 2:
    using A::B::ck;
    using A::B::cl;
    if constexpr (same<R, ck> || same<R, cl>) {
      return 1;
    } else
      return 2;
  }
  return 3;
}
template <class R> int g(int i) {
  using A::B::ck;
  return same<R, ck>;
}
int run() { return f<int>(2) + f<A::B::cl>(2) - 3 + g<int>(1); }
} // namespace types

namespace operators {
template <class T> constexpr T &&fwd(T &t) noexcept { return static_cast<T &&>(t); }
template <class T, class U> constexpr auto eq(T &&t, U &&u) -> decltype(fwd<T>(t) == fwd<U>(u)) {
  return fwd<T>(t) == fwd<U>(u);
}
namespace NS {
template <class C, class T> struct S {
  S(const C *) {}
};
template <class C, class T> bool operator==(const S<C, T> &, const S<C, T> &) { return true; }
} // namespace NS
int run() {
  NS::S<char, int> s("a");
  return !eq(s, s);
}
} // namespace operators

namespace inherited {
struct B {
  int operator<<(int) { return 1; }
  int operator<<(long) { return 2; }
};
struct D : B {
  D() {}
};
int operator<<(B &, char) { return 3; }
template <class T> int operator<<(T &, char *) { return 4; }
int run() {
  D d;
  return (d << 'c') - 3;
}
} // namespace inherited

namespace orders {
template <class T, class U> constexpr bool same = __is_same(T, U);
struct Any {
  template <class T> void operator()(T) const {}
};
struct Pack {
  template <class... T> int operator()(T...) const { return 1; }
};
struct Both : Any, Pack {
  using Any::operator();
  using Pack::operator();
};
template <class T, class = void> struct S {
  static constexpr int v = 0;
};
template <class T> struct S<T, decltype(void(++T()))> {
  static constexpr int v = 1;
};
template <class T> struct S<T, decltype(void(T()++))> {
  static constexpr int v = 2;
};
struct I {
  int operator++(int) { return 1; }
};
struct J {
  int operator++() { return 1; }
};
template <class T> struct Ref {
  T *p;
  Ref(T &x) : p(&x) {}
};
template <class T> Ref<T> ref(T &x) { return x; }
template <class T> struct Conv {
  template <class U, class = decltype(use(*(U *)nullptr))> Conv(const U &) {}
};
struct C {};
struct Other {
  template <class U> Other(const U &) {}
};
int use(Conv<int> &) { return 1; }
int use(Other) { return 2; }
struct P {
  int m;
  int f(int x) { return m + x; }
};
typedef int (P::*F)(int);
typedef int P::*M;
int calls;
decltype(nullptr) null() {
  ++calls;
  return nullptr;
}
template <class T> T none() { return null(); }
int run() {
  static_assert(same<decltype(Both()(1)), void>);
  static_assert(S<I>::v == 2 && S<J>::v == 1);
  int a = 1;
  *ref(a).p = 5;
  printf("%d %d %d\n", a, use(C()), Both()(1, 2));
  int r = !none<F>() + !none<M>() + !none<P *>();
  return r * 10 + calls;
}
} // namespace orders

namespace first_in_parameters {
// The first declaration of a class can be in a list of parameters.
struct V {
  int x;
};
int use(struct Late *p, class Other &q);
struct Late {
  int f(const V &a, const V &color) {
    {
      {
        return a.x + color.x;
      }
    }
  }
  int g(int r, const V &color) { return color.x + r; }
};
class Other {
public:
  int f(int n) { return n; }
  int g(int m, int n) { return m * n; }
};
int use(Late *p, Other &q) { return p->f({1}, {2}) + p->g(3, {4}) + q.f(5) + q.g(6, 7); }
int run() {
  Late l;
  Other o;
  return use(&l, o);
}
} // namespace first_in_parameters

namespace builtin_names {
// __builtin_strchr is that of C, whatever is overloaded here.
extern "C++" {
char *strchr(char *, int) __asm("strchr");
const char *strchr(const char *, int) __asm("strchr");
}
inline char *find(char *s) { return __builtin_strchr(s, 'b'); }
int run() {
  char s[] = "abc";
  return find(s) - s + (strchr(static_cast<const char *>(s), 'c') != nullptr);
}
} // namespace builtin_names

// The declaration of a function in a block hides those of the namespaces of the arguments.
namespace externs {
namespace N {
struct T {};
int g(T, int) { return 1; }
} // namespace N
int g(N::T, float) { return 2; }
int run() {
  int g(N::T, float);
  return g(N::T(), 1);
}
} // namespace externs

// The parameter hides the name of the namespace, but not that of the class.
namespace outside {
struct D { double d; };
template <class T> struct C {
  C();
  int f(T);
  template <class U> int g(U, T);
  struct Inner { int h(T); };
  T t;
};
template <class T> int free(T);
struct S {
  typedef char E;
  template <class T> int own(T);
  template <class T> struct Later;
};
struct E { double d; };
inline namespace in { template <class T> int inlined(T); }
} // namespace outside
template <class D> outside::C<D>::C() : t(D(1.5)) {}
template <class D> int outside::C<D>::f(D d) { return sizeof(D) + d; }
template <class T> template <class D> int outside::C<T>::g(D d, T t) { return sizeof(D) * 10 + sizeof(T) + d + t; }
template <class D> int outside::C<D>::Inner::h(D d) { return sizeof(D) * 100 + d; }
template <class D> int outside::free(D d) { return sizeof(D) * 2 + d; }
template <class D> int outside::S::own(D) { return sizeof(D) * 10 + sizeof(E); }
template <class D> struct outside::S::Later { D d = 7; };
template <class D> int outside::inlined(D d) { return sizeof(D) + d; }

// The functions and objects that a using-declaration names hide a class that is declared after it.
namespace hidden_by_using {
struct A { int f(double) { return 1; } template <class T> static int t(T) { return 2; } int o = 3; };
struct B : A { using A::f; struct f {}; using A::t; enum t {}; using A::o; struct o {}; };
template <class T> struct C : T { using T::f; struct f {}; int run() { return f(1) + this->f(2); } };
template <class T> int use() { return T().f(1) * 10 + T().o; }
int run() { B b; struct B::f c; (void)c; return b.f(1) * 1000 + b.t<int>(1) * 100 + b.o * 10 + C<A>().run() + use<B>() * 10000; }
} // namespace hidden_by_using

// The functions and objects of a scope hide a class that a later using-declaration names.
namespace hide_using {
struct B { struct b { b(int) {} operator int() { return 9; } }; };
struct F { int b(int) { return 2; } };
struct D : B { static int b(int) { return 1; } using B::b; };
struct E : B, F { using F::b; using B::b; };
struct V : B { int b = 3; using B::b; };
template <class T> struct U : T { int run() { return T::b(1) + this->b(1); } };
namespace N { struct b { b(int) {} operator int() { return 9; } }; }
namespace M { int b(int) { return 5; } using N::b; }
int block() { int b = 6; using N::b; struct b s(1); return b + s; }
int run() { struct D::b s(1); return D::b(1) * 10000 + E().b(1) * 1000 + V().b * 100 + U<D>().run() * 10 + M::b(1) + block() + s; }
} // namespace hide_using

// Two namespaces have the same function, and one of them another.
namespace beside_using {
namespace A { int f(long) { return 1; } }
namespace B { using A::f; int f(int) { return 2; } using A::f; }
namespace C { using namespace A; using namespace B; int run() { return f(1) * 10 + f(1L); } }
namespace D { using namespace B; using namespace A; int run() { return f(1) * 10 + f(1L); } }
int run() { return C::run() * 100 + D::run(); }
} // namespace beside_using

// Two using-directives lead to the inline namespace, whose function hides that of the unnamed namespace.
namespace nominated_twice {
namespace { int f(int) { return 1; } }
inline namespace I { int f(long) { return 2; } }
namespace N { using namespace I; using namespace nominated_twice; }
namespace M { using namespace nominated_twice; using namespace I; }
namespace K { using namespace K; namespace { int g() { return 3; } } using namespace N; }
int run() { return N::f(1) * 1000 + M::f(1) * 100 + K::f(1) * 10 + K::g(); }
} // namespace nominated_twice

int main() {
  printf("nominated_twice %d\n", nominated_twice::run());
  printf("beside_using %d\n", beside_using::run());
  printf("hidden_by_using %d\n", hidden_by_using::run());
  printf("hide_using %d\n", hide_using::run());
  printf("blocks %d\n", blocks::run());
  printf("externs %d\n", externs::run());
  printf("types %d\n", types::run());
  printf("operators %d\n", operators::run());
  printf("inherited %d\n", inherited::run());
  printf("orders %d\n", orders::run());
  printf("first_in_parameters %d\n", first_in_parameters::run());
  printf("builtin_names %d\n", builtin_names::run());
  outside::S s;
  outside::C<int> c;
  printf("outside %d %d %d %d ", c.f(1), c.g(short(2), 3), c.t, outside::C<short>::Inner().h(4));
  printf("%d %d %d %d\n", outside::free(5L), s.own(short(6)), outside::S::Later<int>().d, outside::inlined(8));
}
