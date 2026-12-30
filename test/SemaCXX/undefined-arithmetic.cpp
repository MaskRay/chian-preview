// Arithmetic without a defined result is no constant expression. What only starts with its value is still folded.
// RUN: %S/Inputs/verify.py %s -std=c++20
// RUN: lamvil++ -fno-clang -std=c++20 -w -DFOLDED -c %s -o %t.o && nm %t.o | FileCheck %s
#ifdef FOLDED
// CHECK-NOT: _GLOBAL__sub_I
constexpr double zero = 0;
double a = 1.0 / 0.0, b = 0.0 / zero, c = __builtin_inf() - __builtin_inf();
#else
constexpr int i1 = 2147483647 + 1; // expected-error {{constexpr variable 'i1' must be initialized by a constant expression}}
constexpr int i2 = 1 / 0; // expected-error {{constexpr variable 'i2' must be initialized by a constant expression}}
constexpr double f1 = 1.0 / 0.0; // expected-error {{constexpr variable 'f1' must be initialized by a constant expression}}
constexpr double divide(double x, double y) { return x / y; }
constexpr double f2 = divide(1, 0); // expected-error {{constexpr variable 'f2' must be initialized by a constant expression}}
constexpr double f3 = __builtin_inf() * 0; // expected-error {{constexpr variable 'f3' must be initialized by a constant expression}}
constexpr double add(double x) { x += 1; return x; }
constexpr double f4 = add(__builtin_nan("")); // expected-error {{constexpr variable 'f4' must be initialized by a constant expression}}
constexpr float f5[] = {1, 1.f / 0}; // expected-error {{constexpr variable 'f5' must be initialized by a constant expression}}
constinit double f6 = 1.0 / 0.0; // expected-error {{variable does not have a constant initializer}}
static_assert(1.0 / 0.0 > 1); // expected-error {{static assertion expression is not an integral constant expression}}
constexpr double g1 = -__builtin_nan(""), g2 = 1e308 * 10, g3 = 1 / __builtin_inf();
static_assert(g1 != g1 && !(g1 < 1) && g2 == __builtin_inf() && g3 == 0);
#endif
