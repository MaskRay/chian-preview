// RUN: %S/Inputs/verify.py %s -std=c++14
// Typedefs of the name of a class
struct S {
  typedef struct A {
  } A;
  typedef A A; // expected-error {{redefinition of 'A}}
};
struct S0 {
  typedef struct B B;
};
struct S1 {
  struct C {};
  typedef C D;
  typedef D D; // expected-error {{redefinition of 'D}}
};
struct S4 {
  typedef int I;
  typedef int I; // expected-error {{redefinition of 'I}}
};
struct S5 {
  using J = int;
  using J = int; // expected-error {{redefinition of 'J}}
};
struct Cx {};
typedef Cx Cx;
typedef Cx D2;
typedef D2 D2;
struct S2 {
  typedef S2 S2; // expected-error {{member 'S2' has the same name as its class}}
};
struct S3 {
  struct A;
  typedef A A;
  struct A {};
};
struct S7 {
  typedef struct A *A;
};
template <class T> struct S8 {
  struct A {};
  typedef A A;
};
void ff() {
  struct A {};
  typedef A A;
  typedef A A;
}
