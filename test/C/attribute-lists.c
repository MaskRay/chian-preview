// Places where an attribute list can be in C, and where it cannot
// RUN: %S/../SemaCXX/Inputs/verify.py %s -std=c23 -fnew-frontend
[[]] _Static_assert(1); // expected-error {{an attribute list cannot appear here}}
[[]] struct S1; // expected-error {{misplaced attributes; expected attributes here}}
struct [[]] S1;
struct S2 {
  [[]] int a, [[]] b; // expected-error {{an attribute list cannot appear here}}
  int c [[]], __attribute__((unused)) d;
  [[]] struct { int e; }; // expected-error {{an attribute list cannot appear here}}
  int f : 3 [[]]; // expected-error {{an attribute list cannot appear here}}
};
int g1, [[]] g2; // expected-error {{an attribute list cannot appear here}}
const [[]] int g3 = 1; // expected-error {{an attribute list cannot appear here}}
int [[]] const g4 = 1; // expected-error {{an attribute list cannot appear here}}
_Alignas(4) const int g5;
const _Alignas(4) int g6;
struct S3 { _Alignas(4) int a, b; };
[[]] enum E1 { e1 }; // expected-error {{misplaced attributes; expected attributes here}}
typedef [[]] int T1; // expected-error {{an attribute list cannot appear here}}
void f(int n, int *p) {
  p[[]]; // expected-error {{an attribute list cannot appear here}}
  if ([[]] n) {} // expected-error {{an attribute list cannot appear here}}
  [[]] struct S1; // expected-error {{an attribute list cannot appear here}}
  [[]] struct S1 *q;
  int a, [[]] b; // expected-error {{an attribute list cannot appear here}}
  const [[]] int c = 1; // expected-error {{an attribute list cannot appear here}}
  [[]] _Static_assert(1); // expected-error {{an attribute list cannot appear here}}
}
