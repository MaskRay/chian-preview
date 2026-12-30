// Declarations that name parameters of the same function, or give several of them one name.
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
template <class T, class U> constexpr bool same = false;
template <class T> constexpr bool same<T, T> = true;
template <class T, class U> auto add(T a, U b) -> decltype(a + b);
static_assert(same<decltype(add(1, 2.5)), double>);
void array(int n, decltype(n) *, int (&)[sizeof(n)]);
void pointer(int n, void (*)(char n, decltype(n)), decltype(n));
static_assert(same<decltype(pointer), void(int, void (*)(char, char), int)>);
template <class... T> auto count(T... t) -> char (&)[sizeof...(t)];
static_assert(sizeof(count(1, 2, 3)) == 3);
template <class T> int constrained(T t) requires(sizeof(t) == 3);
template <class T> concept Addable = requires(T a, T b) { a + b; };
struct Three { char x[3]; };
static_assert(Addable<int> && !Addable<Three> && sizeof(constrained(Three())) == 4);
struct Members {
  int f(int a, int = sizeof(a)) noexcept(noexcept(a + 1));
  template <class T> void g(T t, int = sizeof(t.x)) noexcept(sizeof(t) > 3) {}
  int in_body(int a) const { return a + m; }
  int m;
};
static_assert(noexcept(Members().f(1)) && !noexcept(Members().g(Three())));
auto lambda = [](char a, auto b) -> decltype(a + b) { return a + b; };
static_assert(same<decltype(lambda(1, 2L)), long>);
// The pack is expanded around the lambda, whose name for it comes later.
template <class... T> void around(T... t) requires requires { ([] { return sizeof(t); }(), ...); } {}
void many(int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, decltype(b) *, decltype(j) *);
static_assert(same<decltype(many), void(int, int, int, int, int, int, int, int, int, int, int *, int *)>);

void twice(int a, int a); // expected-error {{redefinition of parameter 'a'}}
void far(int a, int, int, int, int, int, int, int, int, int a); // expected-error {{redefinition of parameter 'a'}}
void last(int, int, int, int, int, int, int, int, int a, int a); // expected-error {{redefinition of parameter 'a'}}
void body(int a) {
  int a; // expected-error {{redefinition of 'a'}}
}
// One error, not another one for each call.
struct Unnamed {
  void f(int = *); // expected-error {{expected expression}}
};
void uses_unnamed() { Unnamed().f(); }
