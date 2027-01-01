// RUN: %S/Inputs/verify.py %s -std=c++20
// An error about a name with a single function shows its type and what differs.
int f(int);
long result(int);
int two(long, int &);
int variadic(int, ...);
void nothrow(int) noexcept;
int overloaded(int);
int overloaded(long);
struct S {
  int m(int) const;
  static int s(int);
};
struct T {};

int (*a)() = f; // expected-error {{with an lvalue of type 'int (int)': different number of parameters (0 vs 1)}}
int (*b)() = &f; // expected-error {{with an rvalue of type 'int (*)(int)': different number of parameters (0 vs 1)}}
int (*c)(int) = result; // expected-error {{with an lvalue of type 'long (int)': different return type ('int' vs 'long')}}
int (*d)(long, int) = two; // expected-error {{with an lvalue of type 'int (long, int &)': type mismatch at 2nd parameter ('int' vs 'int &')}}
int (*e)(int) = variadic; // expected-error {{with an lvalue of type 'int (int, ...)'}}
int (*g)(int) noexcept = f; // expected-error {{with an lvalue of type 'int (int)': different exception specifications}}
void (*h)(long) noexcept = nothrow; // expected-error {{type mismatch at 1st parameter ('long' vs 'int')}}
int (S::*i)(int) = &S::m; // expected-error {{with an rvalue of type 'int (S::*)(int) const': different qualifiers (unqualified vs 'const')}}
int (T::*j)(int) const = &S::m; // expected-error {{with an rvalue of type 'int (S::*)(int) const': different classes ('T' vs 'S')}}
int (*k)() = S::s; // expected-error {{with an lvalue of type 'int (int)': different number of parameters (0 vs 1)}}
int (*l)() = overloaded; // expected-error {{address of overloaded function 'overloaded' does not match required type 'int ()'}}
int (&m)() = f; // expected-error {{cannot bind to a value of unrelated type 'int (int)'}}
int n = f; // expected-error {{cannot initialize a variable of type 'int' with an lvalue of type 'int (int)'}}
T o = f; // expected-error {{no viable conversion from 'int (int)' to 'T'}}
void assign(int (*p)(int), int (*q)()) {
  q = p; // expected-error {{incompatible function pointer types assigning to 'int (*)()' from 'int (*)(int)'}}
  q = f; // expected-error {{from incompatible type 'int (int)': different number of parameters (0 vs 1)}}
}
