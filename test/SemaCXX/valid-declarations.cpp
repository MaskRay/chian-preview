// RUN: %S/Inputs/verify.py %s -std=c++20
// Declarations close to those that a rule forbids. expected-no-diagnostics
typedef __SIZE_TYPE__ size_t;
namespace std {
struct destroying_delete_t {};
} // namespace std

namespace exceptions {
int throws();
int nothrow() noexcept;
struct S {
  void f() noexcept(noexcept(g()));
  void h() noexcept(noexcept(k()));
  void g();
  void k() noexcept;
  friend void of_class() noexcept(noexcept(nothrow()));
  friend void of_class() noexcept;
};
void S::f() noexcept(noexcept(g())) {}
void S::h() noexcept(noexcept(k())) {}
typedef void F() noexcept(true);
F of_typedef;
void of_typedef() noexcept(true);
void may() noexcept(false);
void may();
template <class T> struct A {
  void f() noexcept(sizeof(T) > 1);
};
template <class T> void A<T>::f() noexcept(sizeof(T) > 1) {}
template struct A<int>;
struct B {
  virtual void f() noexcept;
  virtual B &g() const;
};
struct C : B {
  void f() noexcept final;
  C &g() const;
};
} // namespace exceptions

namespace names {
namespace n {
enum E { e };
using E::e;
struct X {};
void f(int);
void f(double);
template <class T> void t(T);
} // namespace n
using n::f;
using n::f;
void f(char);
void block() {
  using n::E::e;
  struct t {};
  using n::t;
  {
    using n::X;
    int X = e;
    (void)X;
  }
}
typedef int T;
typedef T T;
using T = int;
struct S;
typedef struct S S;
struct S {};
} // namespace names

namespace operators {
struct A {
  void *operator new(size_t, int = 0);
  void operator delete(A *, std::destroying_delete_t);
  int operator()(int = 1, int = 2);
  A &operator++();
  A operator++(int);
  operator auto() { return 1; }
  explicit operator bool();
};
template <class T> T operator%(T, int);
template <char...> int operator""_t();
int operator""_n(const char16_t *, size_t);
} // namespace operators

namespace members {
struct A {
  void a() const, a(), a() volatile;
  void b() &;
  void b() &&;
  static void c(int);
  void c(int, int);
  static const int d = 1;
  static const bool d2 = true;
  static constexpr int e[] = {1, 2};
  A(const A &) = default;
  A &operator=(A &&) & = default;
};
const int A::d;
union U {
  int a;
  static int s;
  struct {
    int x;
  };
};
struct Flexible {
  int n;
  char d[];
};
struct B {
  int x;
  void f(int);
  enum { e };
};
struct D : B {
  using B::x;
  using B::e;
  using B::f;
  void f(int);
};
} // namespace members

namespace defaults {
void f(int, int = 1);
void f(int = 2, int);
void block() {
  void g(int, int = 7);
  { void g(int, int = 5); }
  void g(int = 5, int);
  extern int v;
  void h(int = sizeof(v));
}
template <class T, class... R> void pack(int = 0, R...);
struct A {
  friend void of_class(A, int = 1) {}
  static int z;
  int m(int = z, int = [] { return 3; }());
};
} // namespace defaults
