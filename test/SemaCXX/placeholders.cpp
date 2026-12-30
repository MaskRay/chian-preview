// Where auto can stand, and what it is for all declarators of a declaration.
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
namespace trailing {
template <class T> concept C = true;
struct S {
  S();
  static int a() -> int; // expected-error {{function with trailing return type must specify return type 'auto', not 'int'}}
  virtual const auto b() -> int; // expected-error {{function with trailing return type must specify return type 'auto', not 'const auto'}}
  int operator()(int) -> int { return 1; } // expected-error {{function with trailing return type must specify return type 'auto', not 'int'}}
  operator int() -> int; // expected-error {{function with trailing return type must specify return type 'auto', not 'int'}}
  friend void fr() -> void; // expected-error {{function with trailing return type must specify return type 'auto', not 'void'}}
  S(int) -> int; // expected-error {{function with trailing return type must specify return type 'auto', not 'void'}}
  ~S() -> void; // expected-error {{function with trailing return type must specify return type 'auto', not 'void'}}
};
int f1() -> int; // expected-error {{function with trailing return type must specify return type 'auto', not 'int'}}
const auto f2() -> int; // expected-error {{function with trailing return type must specify return type 'auto', not 'const auto'}}
auto &f3() -> int; // expected-error {{function with trailing return type must specify return type 'auto', not 'auto &'}}
auto *f4() -> int *; // expected-error {{function with trailing return type must specify return type 'auto', not 'auto *'}}
decltype(auto) f5() -> int; // expected-error {{function with trailing return type must specify return type 'auto', not 'decltype(auto)'}}
C auto f6() -> int; // expected-error {{function with trailing return type must specify return type 'auto', not 'C auto'}}
S f7() -> S; // expected-error {{function with trailing return type must specify return type 'auto', not 'S'}}
int (*p1)() -> int; // expected-error {{function with trailing return type must specify return type 'auto', not 'int'}}
auto (*p2)() -> int;
const auto (*p3)() -> int; // expected-error {{function with trailing return type must specify return type 'auto', not 'const auto'}}
int *(*p4)() -> int *; // expected-error {{function with trailing return type must specify return type 'auto', not 'int *'}}
auto (f8()) -> int; // expected-error {{expected function body after function declarator}}
auto (f9)() -> int;
int (f10)() -> int; // expected-error {{function with trailing return type must specify return type 'auto', not 'int'}}
auto (*f11())() -> int;
auto f12(int g() -> int); // expected-error {{function with trailing return type must specify return type 'auto', not 'int'}}
void f13(auto (*x)() -> int, int (*y)() -> int); // expected-error {{function with trailing return type must specify return type 'auto', not 'int'}}
using A1 = int() -> int; // expected-error {{function with trailing return type must specify return type 'auto', not 'int'}}
using A2 = auto() -> int;
using A3 = auto (*)() -> int;
using A4 = int (*)() -> int; // expected-error {{function with trailing return type must specify return type 'auto', not 'int'}}
template <class T> T f14(T) -> T; // expected-error {{function with trailing return type must specify return type 'auto', not 'T'}}
extern int f16() -> int, f17(); // expected-error {{function with trailing return type must specify return type 'auto', not 'int'}}
auto f18() -> int, f19() -> long, v = 1; // expected-error {{declaration with trailing return type must be the only declaration in its group}}
auto f20(), f21(); // expected-error {{function with deduced return type must be the only declaration in its group}}
static unsigned long f22() -> int { return 1; } // expected-error {{function with trailing return type must specify return type 'auto', not 'unsigned long'}}
auto l = [](int) -> int { return 1; };
void f23() -> void {} // expected-error {{function with trailing return type must specify return type 'auto', not 'void'}}
auto f24() -> auto;
auto f25() -> C auto { return 1; }
int v2 = sizeof(auto() -> int *); // expected-error {{invalid application of 'sizeof' to a function type}}
const char *f27() -> const char *; // expected-error {{function with trailing return type must specify return type 'auto', not 'const char *'}}
long long f28() -> int; // expected-error {{function with trailing return type must specify return type 'auto', not 'long long'}}
void use() { int local() -> int; f1(); f7(); } // expected-error {{function with trailing return type must specify return type 'auto', not 'int'}}
} // namespace trailing

namespace expressions {
typedef int n;
int a;
struct S { S(int); S *operator()(...) const; int n; };
void f() {
  S(a)()->n;
  S(a)(int())->n;
  int g() -> int; // expected-error {{function with trailing return type must specify return type 'auto', not 'int'}}
}
} // namespace expressions

namespace deduced {
template <class T> struct G1 { G1(T); };
template <class T = char> struct G0 { G0(T); G0() {} };
G1 g1(0), g2('c'); // expected-error {{template arguments deduced as 'deduced::G1<int>' in declaration of 'g1' and deduced as 'deduced::G1<char>' in declaration of 'g2'}}
G1 g6(0), g7(1);
auto a1 = 1, a2 = 'c'; // expected-error {{'auto' deduced as 'int' in declaration of 'a1' and deduced as 'char' in declaration of 'a2'}}
auto a3 = 1, *a4 = &a3, a5 = 2L; // expected-error {{'auto' deduced as 'int' in declaration of 'a3' and deduced as 'long' in declaration of 'a5'}}
const auto a6 = 1, &a7 = 'c'; // expected-error {{'auto' deduced as 'int' in declaration of 'a6' and deduced as 'char' in declaration of 'a7'}}
decltype(auto) d1 = 1, d2 = 'c'; // expected-error {{'decltype(auto)' deduced as 'int' in declaration of 'd1' and deduced as 'char' in declaration of 'd2'}}
static G1 g4; // expected-error {{no viable constructor or deduction guide for deduction of template arguments of 'G1'}}
extern G1 g5; // expected-error {{declaration of variable 'g5' with deduced type 'G1' requires an initializer}}
G0 g8, g9(1); // expected-error {{template arguments deduced as 'deduced::G0<}}
extern auto e1; // expected-error {{declaration of variable 'e1' with deduced type 'auto' requires an initializer}}
auto e2; // expected-error {{declaration of variable 'e2' with deduced type 'auto' requires an initializer}}
extern G1 g10(1);
extern const G1 g11; // expected-error {{declaration of variable 'g11' with deduced type 'const G1' requires an initializer}}
struct S {
  static G1 s1; // expected-error {{declaration of variable 's1' with deduced type 'G1' requires an initializer}}
  G1 m; // expected-error {{use of class template 'G1' requires template arguments; argument deduction not allowed in non-static struct member}}
  static inline G1 s2 = 1;
  static inline G1 s3; // expected-error {{declaration of variable 's3' with deduced type 'G1' requires an initializer}}
  G0 m0; // expected-error {{use of class template 'G0' requires template arguments; argument deduction not allowed in non-static struct member}}
  static auto s4; // expected-error {{declaration of variable 's4' with deduced type 'auto' requires an initializer}}
  auto m2; // expected-error {{'auto' not allowed in non-static struct member}}
  static const auto s5 = 1;
  auto m3 = 1; // expected-error {{'auto' not allowed in non-static struct member}}
  static G0 s6; // expected-error {{declaration of variable 's6' with deduced type 'G0' requires an initializer}}
};
void f() {
  G1 x(1), y('c'); // expected-error {{template arguments deduced as 'deduced::G1<int>' in declaration of 'x' and deduced as 'deduced::G1<char>' in declaration of 'y'}}
  auto i = 1, j = 2.0; // expected-error {{'auto' deduced as 'int' in declaration of 'i' and deduced as 'double' in declaration of 'j'}}
  static G1 z; // expected-error {{no viable constructor or deduction guide for deduction of template arguments of 'G1'}}
  extern G1 w; // expected-error {{declaration of variable 'w' with deduced type 'G1' requires an initializer}}
  for (G1 q(1), r(2L);;) {} } // expected-error {{template arguments deduced as 'deduced::G1<int>' in declaration of 'q' and deduced as 'deduced::G1<long>' in declaration of 'r'}}
const G1 c1(1), c2(2L); // expected-error {{template arguments deduced as 'deduced::G1<int>' in declaration of 'c1' and deduced as 'deduced::G1<long>' in declaration of 'c2'}}
template <class T> concept Large = sizeof(T) > 1;
Large auto t1() { return 'a'; } // expected-error {{deduced type 'char' does not satisfy 'Large'}}
Large auto t2() { return 1; }
Large auto t4(int x) { if (x) return 1; return 'c'; } // expected-error {{'auto' in return type deduced as 'char' here but deduced as 'int' in earlier return statement}}
const Large auto &t5() { static char c; return c; } // expected-error {{deduced type 'char' does not satisfy 'Large'}}
Large auto *t6() { static char c; return &c; } // expected-error {{deduced type 'char' does not satisfy 'Large'}}
Large decltype(auto) t7() { return 'c'; } // expected-error {{deduced type 'char' does not satisfy 'Large'}}
auto t8() -> Large auto { return 'c'; } // expected-error {{deduced type 'char' does not satisfy 'Large'}}
Large auto t9() {} // expected-error {{deduced type 'void' does not satisfy 'Large'}}
Large auto t10() { return; } // expected-error {{deduced type 'void' does not satisfy 'Large'}}
template <class T> Large auto t11(T x) { return x; } // expected-error {{deduced type 'char' does not satisfy 'Large'}}
int c = t11('c') + t11(1);
template <class T> struct N { Large auto f(T x) { return x; } }; // expected-error {{deduced type 'char' does not satisfy 'Large'}}
int n = N<char>().f('c');
void lam() { auto m = []() -> Large auto { return 'c'; }; auto k = [](auto x) -> Large auto { return x; }; k('c'); k(1); m(); } // expected-error 2 {{deduced type 'char' does not satisfy 'Large'}}
Large auto nodef();
Large auto t12() { return t12(); } // expected-error {{function 't12' with deduced return type cannot be used before it is defined}}
} // namespace deduced
