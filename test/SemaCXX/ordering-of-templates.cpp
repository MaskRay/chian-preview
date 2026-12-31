// RUN: %S/Inputs/verify.py %s -std=c++23
// Which template is more specialized if parts of its types are not deduced.
template <class T> struct Id { using type = T; };
template <class X, class Enable = void> struct Bar {};

// Nothing says that Id<T *>::type is T *.
template <class X> int a(Bar<X, typename Id<X>::type>);
template <class T> int a(Bar<T *, T *>);
int a1 = a(Bar<int *, int *>()); // expected-error {{call to 'a' is ambiguous}}
int a2 = a(Bar<int, int>());
template <class X> int b(Bar<X, typename Id<X>::type>);
template <class T> long b(Bar<T *, typename Id<T *>::type>);
static_assert(sizeof(b(Bar<int *, int *>())) == 8);
template <class X> int c(X, typename Id<X>::type);
template <class T> long c(T *, T *);
int *p;
static_assert(sizeof(c(p, p)) == 8);
template <class X, class = typename Id<X>::type> int d(X);
template <class T> long d(T *);
static_assert(sizeof(d(p)) == 8);

// Addresses.
int (*a3)(Bar<int *, int *>) = a; // expected-error {{address of overloaded function 'a' is ambiguous}}
int (*a4)(Bar<int, int>) = a;
template <class T> void e(T);
template <class T> void e(T *);
template <class T> void e(T &);
void (*e1)(int *) = e;
void (*e2)(int *) = &e<int>;
void (*e3)(int) = e;
void (*e4)(int &) = e; // expected-error {{address of overloaded function 'e' is ambiguous}}
template <class T> void f(T) requires(sizeof(T) > 1);
template <class T> void f(T) requires(sizeof(T) > 2);
void (*f1)(int) = f; // expected-error {{address of overloaded function 'f' is ambiguous}}
void (*f2)(short) = f;
template <class T> concept Small = sizeof(T) < 9;
template <class T> concept Tiny = Small<T> && sizeof(T) < 3;
template <Small T> void g(T);
template <Tiny T> void g(T);
template <class T> void g(T);
void (*g1)(char) = g;
void (*g2)(long) = g;
template <class T> T h();
template <class T> T *h();
int *(*h1)() = h;
struct S {
  template <class T> void m(T);
  template <class T> void m(T *);
  template <class T> static void s(T);
  template <class T> static void s(T *);
};
void (S::*m1)(int *) = &S::m;
void (*s1)(int *) = &S::s;

// An ambiguous address removes a candidate.
template <class T, class F> decltype(static_cast<void (*)(T)>(F::template f<>), 1) t(int);
template <class T, class F> long t(...);
struct F {
  template <class X> static void f(Bar<X, typename Id<X>::type>);
  template <class T> static void f(Bar<T *, T *>);
};
static_assert(sizeof(t<Bar<int *, int *>, F>(0)) == 8);
static_assert(sizeof(t<Bar<int, int>, F>(0)) == 4);

// Explicit objects.
auto lambda = [](this auto) {};
struct O { void operator()(this auto) {} void n(this auto) {} };
struct O2 { void operator()(this auto) {} void n(this auto) {} };
struct Both : O, O2 { using O::n; using O2::n; };
struct WithLambda : decltype(lambda), O { using decltype(lambda)::operator(); using O::operator(); };
void (*n1)(int) = &Both::n; // expected-error {{address of overloaded function 'n' is ambiguous}}
void (*n2)(int) = &WithLambda::operator();
