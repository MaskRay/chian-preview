// RUN: %S/Inputs/verify.py %s -std=c++20
// expected-no-diagnostics
template <class T, class U> constexpr bool same = false;
template <class T> constexpr bool same<T, T> = true;

// auto in the type of a pointer chooses a function, and noexcept excludes some.
namespace addresses {
int f(char);
double f(short);
auto (*p)(char) = &f;
auto (&r)(short) = f;
struct S {
  char g(int);
  float g(double);
};
auto (S::*q)(int) = &S::g;
static_assert(same<decltype(p), int (*)(char)> && same<decltype(r), double (&)(short)> &&
              same<decltype(q), char (S::*)(int)>);
inline namespace a { void h() noexcept; }
inline namespace b { void h(); }
void (*n)() noexcept = &h;

template <class T, int N> concept AtLeast = sizeof(T) >= N;
template <class T> struct C {
  static short k() requires (sizeof(T) < 8) && AtLeast<T, 2>;
  static int k() requires AtLeast<T, 2>;
  static long k() requires AtLeast<T, 2> && AtLeast<T, 1>;
};
static_assert(same<decltype(&C<double>::k), long (*)()>);
} // namespace addresses

namespace ranks {
int f(_Complex double);
long f(_Complex long double);
int g(_Complex int);
long g(_Complex long);
_Complex float x;
_Complex short y;
static_assert(same<decltype(f(x)), int> && same<decltype(g(y)), int>);
} // namespace ranks

// Declarations of a function of C are one function, also for the lookup by arguments.
extern "C" void c(int);
enum Color { red };
namespace {
extern "C" void c(int);
void t() { c(red); }
} // namespace

// [over.match.oper]/3: the operators of a class that is being defined.
struct Open {
  int operator-();
  long operator+(int);
  auto f() -> decltype(-*this);
  auto g() -> decltype(*this + 1);
};
static_assert(same<decltype(Open().f()), int> && same<decltype(Open().g()), long>);

// The class around a template that is an argument is associated.
namespace associated {
template <template <class> class> struct C {};
struct M {
  template <class T> struct Z {};
  friend int g(C<Z>);
};
} // namespace associated
int i = g(associated::C<associated::M::Z>());

template <class T> struct G { ~G(); };
namespace destroyed {
template <class T> struct G { ~G(); };
void t(G<int> *p) { p->~G<int>(); }
} // namespace destroyed
void t(destroyed::G<int> *p) { p->~G<int>(); }

namespace atomic {
struct Int { operator int() const; } n;
_Atomic(int) a;
static_assert(same<decltype(a + n), int> && same<decltype(a == n), bool>);
void t() { a += n, a |= n, a <<= n; }
} // namespace atomic

enum E { e };
struct S {
  int i;
  void f();
};
static_assert(__builtin_classify_type(e) == 3 && __builtin_classify_type(true) == 4 &&
              __builtin_classify_type(nullptr) == -1 && __builtin_classify_type(&S::i) == 7 &&
              __builtin_classify_type(&S::f) == 12);
