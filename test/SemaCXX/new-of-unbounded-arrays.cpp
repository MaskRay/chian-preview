// RUN: %S/Inputs/verify.py %s -std=c++20
// Only an initializer can give the number of elements that new does not have.
using Unbounded = int[];
int *a = new int[];   // expected-error {{array size must be specified in new expression with no initializer}}
int *b = new (int[]); // expected-error {{array size must be specified in new expression with no initializer}}
auto c = new int[][2]; // expected-error {{array size must be specified in new expression with no initializer}}
int *d = new Unbounded; // expected-error {{}}
int *e = new int[]{1, 2};
auto f = new int[][2]{{1, 2}, {3}};

template <class T> concept New = requires { new T; };
static_assert(New<int[2]> && !New<int[]>);
