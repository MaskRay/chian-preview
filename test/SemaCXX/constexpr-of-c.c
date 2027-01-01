// constexpr of C23: only for variables, whose initializers are constant and fit exactly.
// RUN: %S/Inputs/verify.py %s -std=c23
int run(void);
const int n = 4;
constexpr int a = 3, *null = nullptr;
int array[a], *pointer = null;
const int *address = &a;
static_assert(a == 3 && _Generic(&null, int *const *: 1, default: 0));
constexpr struct S { int a, b[2]; float f; } s = {1, {2, a}, 0.5}, copy = s;
static_assert(copy.b[1] == 3 && copy.f == 0.5);
constexpr char text[] = "abc";
static_assert(text[1] == 'b');
constexpr float half = 0.5, tenth = 0.1f, inf = __builtin_inf();
constexpr unsigned char cut = (unsigned char)300;

constexpr int c1 = run(); // expected-error {{constexpr variable 'c1' must be initialized by a constant expression}}
constexpr int c2 = n; // expected-error {{constexpr variable 'c2' must be initialized by a constant expression}}
constexpr int c3 = 2147483647 + 1; // expected-error {{constexpr variable 'c3' must be initialized by a constant expression}}
constexpr double c4 = 1.0 / 0.0; // expected-error {{constexpr variable 'c4' must be initialized by a constant expression}}
constexpr struct S c5 = {1, {run()}}; // expected-error {{constexpr variable 'c5' must be initialized by a constant expression}}
constexpr int c6; // expected-error {{constexpr variable 'c6' must be initialized by a constant expression}}

constexpr unsigned char e1 = 300; // expected-error {{constexpr initializer evaluates to 300 which is not exactly representable in type 'const unsigned char'}}
constexpr unsigned e2 = -1; // expected-error {{constexpr initializer evaluates to -1 which is not exactly representable in type 'const unsigned int'}}
constexpr float e3 = 0.1; // expected-error {{constexpr initializer evaluates to 1.000000e-01 which is not exactly representable in type 'const float'}}
constexpr float e4 = 16777217; // expected-error {{constexpr initializer evaluates to 16777217 which is not exactly representable in type 'const float'}}
constexpr int e5 = 7.0; // expected-error {{constexpr initializer for type 'const int' is of type 'double'}}
constexpr struct S e6 = {1, {2.0}}; // expected-error {{constexpr initializer for type 'int' is of type 'double'}}
constexpr const int *e7 = &a; // expected-error {{constexpr pointer initializer is not null}}
constexpr auto e8 = "x"; // expected-error {{constexpr pointer initializer is not null}}

struct V { volatile int v; };
constexpr volatile int t1 = 1; // expected-error {{constexpr variable cannot have type 'const volatile int'}}
constexpr _Atomic int t2 = 1; // expected-error {{constexpr variable cannot have type 'const _Atomic(int)'}}
constexpr int *restrict t3 = nullptr; // expected-error {{constexpr variable cannot have type 'int *const restrict'}}
constexpr struct V t4[2] = {}; // expected-error {{constexpr variable cannot have type 'volatile int'}}

constexpr extern int d1 = 1; // expected-error {{cannot combine with previous 'constexpr' declaration specifier}}
constexpr thread_local int d2 = 1; // expected-error {{cannot combine with previous '_Thread_local' declaration specifier}}
typedef constexpr int d3; // expected-error {{typedef cannot be constexpr}}
constexpr int d4(void); // expected-error {{'constexpr' can only be used in variable declarations}}
void d5(constexpr int x); // expected-error {{function parameter cannot be constexpr}}
constexpr struct T { int a; }; // expected-error {{struct cannot be marked constexpr}}

void local(int x) {
  constexpr int b = a + 1;
  static constexpr double d[2] = {b, 2};
  static double e = d[1];
  static_assert(b == 4);
  switch (x) { case b:; }
  constexpr int y = x; // expected-error {{constexpr variable 'y' must be initialized by a constant expression}}
}

void knr(knr_p) // expected-error {{unknown type name 'knr_p'}} expected-error {{expected ';' after top level declarator}}
  int knr_p;
void no_params();
void no_params_def() {}

// A shift by too much is a constant, but not for these.
constexpr int shifted = 1 << 32; // expected-error {{must be initialized by a constant expression}}
constexpr int shifted_back = 8 >> -2; // expected-error {{must be initialized by a constant expression}}
enum { Shifted = 1 << 32 };
