// RUN: %S/Inputs/verify.py %s -std=c23 -fnew-frontend
// Attributes of C23 are behind a declarator or in front of the declaration.
struct S {
  int a, [[]] b; // expected-error {{an attribute list cannot appear here}}
  int c, __attribute__((packed)) d;
  int e : 3, [[]] : 0; // expected-error {{an attribute list cannot appear here}}
};
int x, [[]] y; // expected-error {{an attribute list cannot appear here}}
void f(void) {
  int i, [[]] j; // expected-error {{an attribute list cannot appear here}}
  for (int k = 0, [[]] l = 1; k < l; k++) // expected-error {{an attribute list cannot appear here}}
    ;
}
