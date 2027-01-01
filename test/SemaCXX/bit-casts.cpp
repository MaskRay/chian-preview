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

// [meta.unary.prop]: the classes that are constructed or assigned have to be complete.
namespace incomplete_operands {
struct S; // expected-note 0+{{forward declaration}}
bool a = __is_constructible(S, int);               // expected-error {{incomplete type}}
bool b = __is_constructible(int, S);               // expected-error {{incomplete type}}
bool c = __is_nothrow_constructible(S[2]);         // expected-error {{incomplete type}}
bool d = __is_trivially_assignable(S &, S);        // expected-error {{incomplete type}}
bool e = __is_destructible(S);                     // expected-error {{incomplete type}}
static_assert(__is_constructible(S &, S &) && __is_constructible(S *, S *) && !__is_constructible(int, S *));
static_assert(!__is_constructible(void, int) && !__is_constructible(S[]) && !__is_destructible(S[]));
} // namespace incomplete_operands
