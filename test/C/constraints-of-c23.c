// auto and nullptr in C23.
// RUN: %S/../SemaCXX/Inputs/verify.py %s -std=c23
int i;
auto x = 1, y = 2.0; // expected-error {{'auto' deduced as 'int' in declaration of 'x' and deduced as 'double' in declaration of 'y'}}
auto **pointers = &i; // expected-error {{has incompatible initializer of type 'int *'}}
const auto *to_const = &i;
_Static_assert(_Generic(to_const, const int *: 1));
const auto constant = 1.0f;
_Static_assert(_Generic(&constant, const float *: 1));

void null(int c, int *p) {
  _Static_assert(_Generic(c ? nullptr : p, int *: 1) && _Generic(c ? nullptr : nullptr, typeof(nullptr): 1));
  c ? nullptr : 0; // expected-error {{incompatible}}
  c ? c : nullptr; // expected-error {{incompatible}}
}

// A declaration of a thread-local variable without extern is a definition.
extern thread_local int defined_once;
thread_local int defined_once;
extern thread_local int defined_once;
thread_local int defined_twice;
thread_local int defined_twice; // expected-error {{redefinition of 'defined_twice'}}
thread_local int without_size[]; // expected-error {{needs an explicit size or an initializer}}

// An array is qualified as its elements are.
_Static_assert(_Generic(1 ? (const int (*)[3])&i : (void *)&i, const void *: 1));
