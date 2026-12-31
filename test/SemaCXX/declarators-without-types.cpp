// Pointers and references to nothing, and bit-fields without a name.
// RUN: %S/Inputs/verify.py %s -std=c++20
struct A {
  template <class T> A *cast();
  template <class T> void f(T);
  A();
  ~A();
  operator int();
  int m();
};
typedef *P; // expected-error {{a type specifier is required for all declarations}}
typedef &&R; // expected-error {{a type specifier is required for all declarations}}
typedef (*F)(int); // expected-error {{a type specifier is required for all declarations}}
P p;
template *A::cast<char>(); // expected-error {{a type specifier is required for all declarations}} expected-error 0-1 {{explicit instantiation of 'cast' does not refer}}
template <> *A::cast<int>(); // expected-error {{a type specifier is required for all declarations}}
*A::m() { return 0; } // expected-error {{a type specifier is required for all declarations}}
*A::A() {} // expected-error {{invalid constructor declaration}}
*A::~A() {} // expected-error {{invalid destructor declaration}}
*x; // expected-error {{a type specifier is required for all declarations}}
&y = x; // expected-error {{a type specifier is required for all declarations}}
struct B {
  typedef *P; // expected-error {{a type specifier is required for all declarations}}
  *g(); // expected-error {{a type specifier is required for all declarations}}
  *B(); // expected-error {{invalid constructor declaration}}
  *operator int(); // expected-error {{cannot specify any part of a return type in the declaration of a conversion function}}
};
int local() {
  static *x; // expected-error {{a type specifier is required for all declarations}}
  return *x;
}
struct C {
  static int : 3; // expected-error {{declarator requires an identifier}}
  typedef int : 3; // expected-error {{declarator requires an identifier}}
  template <class T> int : 3; // expected-error {{declarator requires an identifier}}
  template <> int : 3; // expected-error {{declarator requires an identifier}}
  const int : 3; // expected-error {{anonymous bit-field cannot have qualifiers}}
  int : 3, a : 4;
  __attribute__((aligned(4))) int : 0;
};
C c;
