// RUN: %S/Inputs/verify.py %s -std=c++20
// Variables whose type depends on no parameter of the template are checked before it is instantiated.
struct A { int i; void f(); };
template <class T> void members(int A::*pi, float A::*pf, void (A::*f)(), int (A::*g)(), int T::*open, A a) {
  pi = pf; // expected-error {{assigning to 'int A::*' from incompatible type 'float A::*'}}
  f = g; // expected-error {{assigning to 'void (A::*)()' from incompatible type 'int (A::*)()'}}
  int *p = a.*pi; // expected-error {{cannot initialize a variable of type 'int *'}}
  pi = &A::i, f = &A::f, pf = nullptr;
  open = pi, pi = open;
  int i = a.*pi;
  int T::*local = pi;
}
template <class T> void functions(void (*f)(int), int (*g)(), T (*open)(), void (*other)(T), int (&r)(int)) {
  f = g; // expected-error {{incompatible}}
  int *p = g(); // expected-error {{cannot initialize a variable of type 'int *'}}
  open = g, g = open, other = f, f = other;
  int i = g() + r(1);
}
template <class T, int N> void arrays(int (*a)[3], int (*b)[4], int (*open)[N]) {
  a = b; // expected-error {{incompatible}}
  int local[3], own[N];
  int *p = a; // expected-error {{cannot initialize a variable of type 'int *'}}
  a = &local, a = open, a = &own;
}
template <class T> int value() {
  int A::*const p = &A::i;
  int a[] = {1, 2, sizeof(T)};
  static_assert(sizeof(a) == 3 * sizeof(int));
  return A{1}.*p + a[2];
}
int instance = value<int>();
