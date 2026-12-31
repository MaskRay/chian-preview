// RUN: %S/Inputs/verify.py %s
// Storage classes in the wrong place
register int a1;     // expected-error {{illegal storage class on file-scoped variable}}
auto int a2;         // expected-error {{illegal storage class on file-scoped variable}}
register int a3(void); // expected-error {{illegal storage class on function}}
_Thread_local auto int a4; // expected-error {{cannot combine with previous '_Thread_local' declaration specifier}} expected-error {{illegal storage class on file-scoped variable}}
int b1(static int x, register int y); // expected-error {{invalid storage class specifier in function declarator}}
int b2(auto int x);          // expected-error {{invalid storage class specifier in function declarator}}
int b3(_Thread_local int x); // expected-error {{'_Thread_local' is only allowed on variable declarations}}
int b4(x, y, z) register int x; extern int y; _Thread_local int z; { // expected-error 2 {{invalid storage class specifier in function declarator}}
  static int c1(void); // expected-error {{function declared in block scope cannot have 'static' storage class}}
  auto int c2 = x;
  register int c3 = y + z;
  return c2 + c3;
}
struct S {
  static int d1; // expected-error {{type name does not allow storage class to be specified}}
  inline int d2; // expected-error {{type name does not allow function specifier to be specified}}
  typedef int d3; // expected-error {{type name does not allow storage class to be specified}}
  _Noreturn int d4; // expected-error {{type name does not allow function specifier to be specified}}
};
int e1(struct S *s) { return s->d1 + s->d2 + s->d3 + s->d4; }
int e2 = _Generic(1, static int: 1, default: 2); // expected-error {{type name does not allow storage class to be specified}}
int e3 = _Generic(1, _Noreturn int: 1, default: 2); // expected-error {{type name does not allow function specifier to be specified}}
_Noreturn void f1(void);
_Noreturn int f2; // expected-error {{'_Noreturn' can only appear on functions}}
typedef _Noreturn void f3(void); // expected-error {{'_Noreturn' can only appear on functions}}
_Noreturn struct f4 { int a; }; // expected-error {{'_Noreturn' can only appear on functions}}
int f5(_Noreturn int x); // expected-error {{'_Noreturn' can only appear on functions}}
int f6 = sizeof(int _Noreturn); // expected-error {{type name does not allow function specifier to be specified}}
int f7(static x); // expected-error {{invalid storage class specifier in function declarator}} expected-error {{type specifier missing, defaults to 'int'}}
int f8(register y); // expected-error {{type specifier missing, defaults to 'int'}}
int f9(const x); // expected-error {{type specifier missing, defaults to 'int'}}
typedef *f10; // expected-error {{type specifier missing, defaults to 'int'}}
