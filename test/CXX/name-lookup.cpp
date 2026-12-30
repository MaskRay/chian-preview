// Names that using declarations bring into blocks, and those that arguments lead to.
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

int main() {
  printf("blocks %d\n", blocks::run());
  printf("externs %d\n", externs::run());
  printf("types %d\n", types::run());
  printf("operators %d\n", operators::run());
  printf("inherited %d\n", inherited::run());
  printf("orders %d\n", orders::run());
  printf("first_in_parameters %d\n", first_in_parameters::run());
  printf("builtin_names %d\n", builtin_names::run());
}
