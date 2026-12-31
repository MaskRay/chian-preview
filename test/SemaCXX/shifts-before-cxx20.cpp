// RUN: %S/Inputs/verify.py %s -std=c++17
// Before C++20, constant expressions do not shift negative numbers, or bits out of one with a sign.
enum { Negative = -1 << 1 }; // expected-error {{not an integral constant expression}}
constexpr int out = 3 << 31; // expected-error {{must be initialized by a constant expression}}
constexpr long shift(long a, int b) { return a << b; }
constexpr long shifted = shift(-1, 2); // expected-error {{must be initialized by a constant expression}}
void f(int n) {
  switch (n) {
  case -1 << 3:; // expected-error {{not a constant expression}}
  }
}
static_assert(1 << 31 < 0 && -1u << 4 && 0 << 5 == 0 && shift(1, 63) < 0 && -4 >> 1 == -2);
int at_run_time = -1 << 2;
