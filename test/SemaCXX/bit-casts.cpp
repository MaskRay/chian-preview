// RUN: %S/Inputs/verify.py %s -std=c++20
// __builtin_bit_cast needs two complete types of one size
struct I;
extern I &i;
extern int unknown[];
struct C {
  int n;
};
template <class T> struct D {
  T x[4 / sizeof(T)];
};
extern D<char> &d;
void f();
int a = __builtin_bit_cast(int, i);       // expected-error {{incomplete type 'I'}}
int b = __builtin_bit_cast(int, unknown); // expected-error {{incomplete type 'int[]'}}
int c = __builtin_bit_cast(int, f());     // expected-error {{incomplete type 'void'}}
int e = __builtin_bit_cast(int, d);
C g = __builtin_bit_cast(C, 1);
char h = __builtin_bit_cast(char, 1); // expected-error {{size of '__builtin_bit_cast' source type}}
