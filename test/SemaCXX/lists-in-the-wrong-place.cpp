// Attributes behind a comma, values of bit-fields without a name, and specializations without template<>.
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
struct CB {
  int : 2 = 1; // expected-error {{anonymous bit-field cannot have a default member initializer}}
  int b, [[]] : 0; // expected-error {{an attribute list cannot appear here}}
  int j, [[]] k; // expected-error {{an attribute list cannot appear here}}
  int : 3 {2}; // expected-error {{anonymous bit-field cannot have a default member initializer}}
  int l, __attribute__((unused)) m;
  int n, [[maybe_unused]] o, [[]] p; // expected-error 2 {{an attribute list cannot appear here}}
  int q, alignas(8) r; // expected-error {{an attribute list cannot appear here}}
  int s : 3 = 1, : 0 = 2, t2; // expected-error {{anonymous bit-field cannot have a default member initializer}}
  [[]] int u, *[[]] v;
  void f(), [[]] g(); // expected-error {{an attribute list cannot appear here}}
};
int a, [[]] b; // expected-error {{an attribute list cannot appear here}}
int e, __attribute__((unused)) f;
void fn() { int g, [[]] h; for (int i = 0, [[]] j = 1;;) {} } // expected-error 2 {{an attribute list cannot appear here}}
typedef int T1, [[]] T2; // expected-error {{an attribute list cannot appear here}}
template <class T> void f0();
void f0<int>(); // expected-error {{template specialization requires 'template<>'}}
void f0<int>() {} // expected-error {{template specialization requires 'template<>'}}
template <class T> int v0;
int v0<int> = 1; // expected-error {{template specialization requires 'template<>'}}
template <class T> struct S0 { void m(); static int s; struct I; template <class U> void mt(); static T st; };
struct S0<int> {}; // expected-error {{template specialization requires 'template<>'}}
struct S0<long>; // expected-error {{template specialization requires 'template<>'}}
void S0<int>::m() {} // expected-error {{out-of-line definition of 'm' does not match any declaration in 'S0}}
int S0<int>::s = 1; // expected-error {{no member named 's' in 'S0}}
struct S0<int>::I {}; // expected-error {{no struct named 'I' in 'S0}}
template <class U> void S0<int>::mt() {} // expected-error {{out-of-line definition of 'mt' does not match any declaration in 'S0}}
template <class T> T g0(T);
int g0<int>(int); // expected-error {{template specialization requires 'template<>'}}
int g0<>(int); // expected-error {{template specialization requires 'template<>'}}
extern int v0<long>; // expected-error {{template specialization requires 'template<>'}}
auto f0<char>() -> void; // expected-error {{template specialization requires 'template<>'}}
class S0<char *> { int i; }; // expected-error {{template specialization requires 'template<>'}}
union S0<char **> { int i; }; // expected-error {{template specialization requires 'template<>'}} // expected-error {{use of 'S0' with tag type that does not match previous declaration}}
