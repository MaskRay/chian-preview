// RUN: %S/Inputs/verify.py %s -std=c++20
// Attribute unavailable: what has it cannot be used, but by others that have it
#define NO __attribute__((unavailable))

void f(int);
void f(...) NO;
void g() __attribute__((__unavailable__("use f")));
int v NO;
struct T {
  int m NO, n;
  void h() NO;
  T(int) NO;
  T() = default;
  operator int() NO;
  static int s NO;
};
struct Aggregate {
  int m NO;
};
enum E { E1 NO, E2 };
enum NO N { N1 };
class NO C;
typedef int I NO;
template <class X> struct NO S {};
template <class X> void t(X) NO;
[[gnu::unavailable]] void ignored();
[[clang::unavailable("no")]] void brackets();

void uses(T x, T *p) {
  f(1);
  f(p); // expected-error {{'f' is unavailable}}
  g(); // expected-error {{'g' is unavailable: use f}}
  void (*a)() = &g; // expected-error {{'g' is unavailable: use f}}
  v = 1; // expected-error {{'v' is unavailable}}
  x.m = x.n; // expected-error {{'m' is unavailable}}
  Aggregate y{.m = 1}; // expected-error {{'m' is unavailable}}
  Aggregate z[] = {1}; // expected-error {{'m' is unavailable}}
  Aggregate empty{}, parentheses(1);
  p->h(); // expected-error {{'h' is unavailable}}
  T made(1); // expected-error {{'T' is unavailable}}
  int converted = x; // expected-error {{'operator int' is unavailable}}
  T::s = E1; // expected-error {{'s' is unavailable}} expected-error {{'E1' is unavailable}}
  int e = E2 + sizeof(I); // expected-error {{'I' is unavailable}}
  N n; // expected-error {{'N' is unavailable}}
  e = N1; // expected-error {{'N1' is unavailable}}
  C *c; // expected-error {{'C' is unavailable}}
  S<int> s; // expected-error {{'S<int>' is unavailable}}
  t(1); // expected-error {{'t<int>' is unavailable}}
  ignored(), brackets(); // expected-error {{'brackets' is unavailable: no}}
  int local NO, other NO = local;
  other = 1; // expected-error {{'other' is unavailable}}
}
struct Base : S<char> {}; // expected-error {{'S<char>' is unavailable}}
I result(); // expected-error {{'I' is unavailable}}
void parameter(C &); // expected-error {{'C' is unavailable}}
template <class X> void body(X x) {
  g(); // expected-error {{'g' is unavailable: use f}}
  t(x); // expected-error {{'t<int>' is unavailable}}
}
template void body(int);

// It counts in the deduction of arguments and in constraints.
template <class X> auto can(X x) -> decltype(x.h(), 1) { return 1; }
char *can(...);
char *chosen = can(T());
template <class X> concept HasM = requires(X x) { x.m; };
template <class X> concept HasN = requires(X x) { x.n; };
static_assert(!HasM<T> && HasN<T>);

// Those that have it may use each other.
I result2(C &, S<int> = {}) NO;
I variable NO = v;
typedef C *D NO;
struct Fields {
  C *c NO;
};
struct NO Around {
  C *c;
  I i = v;
  static void m() { g(); }
};
void unavailable_later();
void unavailable_later() NO;
NO void body2(C &) {
  g();
  I i = N1;
  [] { g(); }();
}
void late() { unavailable_later(); } // expected-error {{'unavailable_later' is unavailable}}

// They are not friends of all others.
class Private {
  int i; // expected-note {{here}}
};
NO int access(Private p) { return p.i; } // expected-error {{'i' is a private member of 'Private'}}
