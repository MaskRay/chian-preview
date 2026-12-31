// RUN: %S/Inputs/verify.py %s -std=c++20
// RUN: %S/Inputs/verify.py %s -std=c++17
// [[noreturn]] in later declarations, and the types of constexpr variables.
void f();
[[noreturn]] void f(); // expected-error {{'noreturn' attribute does not appear on the first declaration}}
[[noreturn]] void g();
void g();
[[noreturn]] void g();
[[noreturn]] void abort();
void h();
__attribute__((noreturn)) void h();
struct S {
  void m();
  [[noreturn]] void n();
};
[[noreturn]] void S::m() { __builtin_abort(); } // expected-error {{'noreturn' attribute does not appear on the first declaration}}
void S::n() { __builtin_abort(); }

struct Volatile { volatile int i; constexpr Volatile() : i() {} };
constexpr Volatile v; // expected-error {{constexpr variable cannot have non-literal type 'const Volatile'}}
constexpr Volatile a[2] = {}; // expected-error {{constexpr variable cannot have non-literal type 'const Volatile}}
struct Member { static constexpr Volatile v{}; }; // expected-error {{constexpr variable cannot have non-literal type 'const Volatile'}}
struct Own {
  int i;
  constexpr Own(int i) : i(i) {}
  static constexpr Own one = 1; // expected-error {{constexpr variable cannot have non-literal type 'const Own'}}
  static const Own two;
};
constexpr Own Own::two = 2;
static_assert(Own::two.i == 2);

struct Template { int i; template <class T> constexpr Template(T t) : i(t) {} };
struct Inheriting : Template { using Template::Template; };
constexpr Inheriting inheriting = 1;
struct Padded { int : 8; int i = 42; };
struct FromPadded : Padded {};
constexpr FromPadded padded;
