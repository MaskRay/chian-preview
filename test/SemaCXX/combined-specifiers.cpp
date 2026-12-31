// RUN: %S/Inputs/verify.py %s -std=c++20
// Specifiers that do not fit together: the first one counts, and the name is declared
struct S {
  int m;
};
typedef int I;
template <class T> struct V {
  T t;
};
int char a1; // expected-error {{cannot combine with previous 'int' declaration specifier}}
int *p1 = &a1;
S int a2;                 // expected-error {{cannot combine with previous 'type-name' declaration specifier}}
decltype(1) int a3;       // expected-error {{cannot combine with previous '(decltype)' declaration specifier}}
int auto a4 = 1;          // expected-error {{cannot combine with previous 'int' declaration specifier}}
auto auto a5 = 1;         // expected-error {{cannot combine with previous 'auto' declaration specifier}}
signed unsigned b1;       // expected-error {{cannot combine with previous 'signed' declaration specifier}}
short long b2;            // expected-error {{cannot combine with previous 'short' declaration specifier}}
long long long b3;        // expected-error {{cannot combine with previous 'long long' declaration specifier}}
long int long b4;
long long *p4 = &b4;
unsigned double c1; // expected-error {{'double' cannot be signed or unsigned}}
double *q1 = &c1;
unsigned bool c2;         // expected-error {{'bool' cannot be signed or unsigned}}
const S unsigned c3 = {}; // expected-error {{'type-name' cannot be signed or unsigned}}
S long c4;                // expected-error {{'long type-name' is invalid}}
short double c5;          // expected-error {{'short double' is invalid}}
long long double c6;      // expected-error {{'long long double' is invalid}}
_Complex bool c7;         // expected-error {{'_Complex bool' is invalid}}
static extern int d1;     // expected-error {{cannot combine with previous 'static' declaration specifier}}
typedef static int D2;    // expected-error {{cannot combine with previous 'typedef' declaration specifier}}
D2 d2;
constexpr constinit int d3 = 1; // expected-error {{cannot combine with previous 'constexpr' declaration specifier}}
constexpr consteval int d4() {  // expected-error {{cannot combine with previous 'constexpr' declaration specifier}}
  return 1;
}
struct F {
  mutable static int e1;    // expected-error {{cannot combine with previous 'mutable' declaration specifier}}
  static mutable int e2;    // expected-error {{cannot combine with previous 'static' declaration specifier}}
  int char e3;              // expected-error {{cannot combine with previous 'int' declaration specifier}}
  operator int char();      // expected-error {{cannot combine with previous 'int' declaration specifier}}
  operator unsigned bool(); // expected-error {{'bool' cannot be signed or unsigned}}
};
int f(F f) { return f.e3; }

// What such a declaration defines is known.
int enum class E1 { a, b }; // expected-error {{cannot combine with previous 'int' declaration specifier}}
E1 g1 = E1::a;
void g() {
  int enum class E2 { a, b }; // expected-error {{cannot combine with previous 'int' declaration specifier}}
  E2 x = E2::a;
  long enum { c, d }; // expected-error {{'long enum' is invalid}}
  int y = d;
  int struct L { int m; }; // expected-error {{cannot combine with previous 'int' declaration specifier}}
  L z;
  z.m = 1;
  auto int w = 1;
  for (int char i = 0; i < 3; ++i) // expected-error {{cannot combine with previous 'int' declaration specifier}}
    ;
}
template <class T> void h() {
  T int x; // expected-error {{cannot combine with previous 'type-name' declaration specifier}}
  x = 1;
}
V<int char> h1;      // expected-error {{cannot combine with previous 'int' declaration specifier}}
V<unsigned bool> h2; // expected-error {{'bool' cannot be signed or unsigned}}
bool *q2 = &h2.t;
int decltype(1) d1;      // expected-error {{expected unqualified-id}}
unsigned decltype(1) d2; // expected-error {{expected unqualified-id}}
int fc1 = int char(1);      // expected-error {{expected '(' for function-style cast or type construction}}
int fc2 = unsigned long(1); // expected-error {{expected '(' for function-style cast or type construction}}
int fc3 = const int(1);     // expected-error {{expected expression}}
int fc4 = int(1) + unsigned(2);
