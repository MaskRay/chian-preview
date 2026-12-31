// Pointers to arrays and functions of other types, next to those that convert.
// RUN: %S/../SemaCXX/Inputs/verify.py %s -std=gnu17
int five[5], (*to3)[3], (*to4)[4], (*to23)[2][3], (*to24)[2][4], (*open)[], (*open3)[][3];
unsigned (*unsigned3)[3];
const int (*const3)[3], (*const4)[4];
int (*to_const)(const int);
int (*to_int)(int);
int (*to_char)(char);

int (*initial)[10] = &five; // expected-error {{incompatible pointer types initializing 'int (*)[10]' with an expression of type 'int (*)[5]'}}
void sizes(int n, int (*variable)[n]) {
  to3 = to4; // expected-error {{incompatible pointer types assigning to 'int (*)[3]' from 'int (*)[4]'}}
  to23 = to24; // expected-error {{incompatible pointer types assigning to}}
  const4 = to3; // expected-error {{incompatible pointer types assigning to}}
  const3 = to3;
  open = to3, to3 = open, open3 = to23, to23 = open3;
  to3 = variable, variable = to4;
  unsigned3 = (unsigned (*)[3])to3;
}
void elements(void) { to3 = unsigned3; } // expected-error {{incompatible pointer types assigning to 'int (*)[3]' from 'unsigned int (*)[3]'}}
int (*returned(void))[3] { return to4; } // expected-error {{incompatible pointer types returning 'int (*)[4]' from a function with result type 'int (*)[3]'}}
void parameters(void) {
  to_int = to_const;
  to_int = to_char; // expected-error {{incompatible function pointer types assigning to 'int (*)(int)' from 'int (*)(char)'}}
}

#define NORETURN __attribute__((noreturn))
typedef void (*Ends)(void) NORETURN;
typedef void NORETURN (*EndsToo)(void);
typedef void (*Returns)(void);
void returns(void), take(Ends), take_any(Returns);
NORETURN void ends(void);
_Noreturn void standard(void);
struct Both { Ends e; Returns r; };
void functions(int c, Ends *pe, Returns *pr) {
  struct Both b = {ends, ends};
  Ends e = ends, none = 0, cast = (Ends)returns;
  EndsToo too = e;
  e = too;
  b.r = b.e, take(ends), take_any(ends);
  pr = pe, pe = pr;
  (void)(e == b.r);
  e = returns; // expected-error {{incompatible function pointer types assigning to}}
  take(returns); // expected-error {{incompatible function pointer types passing}}
  b.e = b.r; // expected-error {{incompatible function pointer types assigning to}}
  e = c ? ends : returns; // expected-error {{incompatible function pointer types assigning to}}
}
Ends result(void) { return returns; } // expected-error {{incompatible function pointer types returning}}
void places(void (*first)(void) NORETURN, void (*NORETURN second)(void)) {
  void (*array[2])(void) NORETURN = {ends, returns}; // expected-error {{incompatible function pointer types initializing}}
  first = second = ends;
  first = returns; // expected-error {{incompatible function pointer types assigning to}}
  second = returns; // expected-error {{incompatible function pointer types assigning to}}
}
struct Member { void (*p)(void) NORETURN; } member = {returns}; // expected-error {{incompatible function pointer types initializing}}
// All declarations count, and what is known of library functions.
NORETURN void twice(void);
void twice(void);
void abort(void);
void ends(void) { abort(); }
Ends of_twice = twice, of_abort = abort, of_ends = ends;
// A bound of a prototype that is computed from the size of a variable array is not known.
void of_array(int n, int (*c)[sizeof(int[n])], int (*d)[*], char (*e)[sizeof(*(char (*)[n])0)]);
void of_constant(int n, int (*c)[_Alignof(int[n])]);
void bounds(int (*p)[40], char (*q)[3]) {
  of_array(10, p, p, q);
  of_constant(4, p); // expected-error {{incompatible pointer types passing}}
}
