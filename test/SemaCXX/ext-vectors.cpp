// Vectors with names for their elements.
// RUN: %S/Inputs/verify.py %s -std=c++20
typedef int int2 __attribute__((ext_vector_type(2)));
typedef float float4 __attribute__((ext_vector_type(4)));
typedef int int4 __attribute__((ext_vector_type(4)));
typedef short short4 __attribute__((ext_vector_type(4)));
typedef int v4si __attribute__((vector_size(16)));
typedef float v4sf __attribute__((vector_size(16)));
enum E { e1 };
void f(int4 a, float4 b, int2 c, v4si d, int *p, v4sf ff, const int4 k, short4 s) {
  a = b; // expected-error {{assigning to}}
  a = c; // expected-error {{assigning to}}
  b = a; // expected-error {{assigning to}}
  a = p; // expected-error {{assigning to}}
  a ? a : b; // expected-error {{vector operands to the vector conditional must be the same type}}
  a ? c : c; // expected-error {{vector condition type}}
  a ? s : s; // expected-error {{vector condition type}}
  a ? d : d; // expected-error {{cannot mix vectors and extended vectors in a vector conditional}}
  d ? a : a; // expected-error {{cannot mix vectors and extended vectors in a vector conditional}}
  d ? e1 : e1; // expected-error {{enumeration type 'E' is not allowed in a vector conditional}}
  a.xx = c; // expected-error {{vector is not assignable (contains duplicate components)}}
  k.xy = c; // expected-error {{cannot assign to variable 'k' with const-qualified type 'const}}
  a.q; // expected-error {{illegal vector component name 'q'}}
  a.w1; // expected-error {{illegal vector component name '1'}}
  c.xyz; // expected-error {{vector component access exceeds type}}
  c.s2; // expected-error {{vector component access exceeds type}}
  a.xyr; // expected-error {{illegal vector component name 'r'}}
  &a.x; // expected-error {{address of vector element requested}}
  a.xy = b; // expected-error {{assigning to}}
  a.xyz = 1;
  int &r = a.x; // expected-error {{non-const reference cannot bind to vector element}}
  a.x.y; // expected-error {{member reference base type 'int' is not a structure or union}}
  p.x; // expected-error {{member reference base type 'int *' is not a structure or union}}
  (&a)->x = 1;
  int2 l = {1, 2, 3}; // expected-error {{excess elements in vector initializer}}
  int4 m = {c, c}; // expected-error {{cannot initialize a variable of type 'int}}
  a % b; // expected-error {{invalid operands to binary expression}}
  b % b; // expected-error {{invalid operands to binary expression}}
  ~b; // expected-error {{invalid argument type}}
  if (a) {} // expected-error {{value of type}}
  while (d) {} // expected-error {{value of type}}
  a += b;
  a++; // expected-error {{cannot increment value of type}}
  a.xy++; // expected-error {{cannot increment value of type}}
}
template <class T> void g(T a) { a.x = 1; a.zz; a.xy = a.yx; } // expected-error {{vector component access exceeds type}}
void h(int2 a, int4 b) { g(a), g(b); }
typedef int I4 __attribute__((vector_size(16)));
void numbersForIntegers(I4 v, float f) {
  v = v & f; // expected-error {{invalid operands to binary expression}}
  v = 1.0 ^ v; // expected-error {{invalid operands to binary expression}}
  v %= f; // expected-error {{invalid operands to binary expression}}
  v = v + f;
}

// In front of a declarator the attribute applies to the innermost type.
int __attribute__((ext_vector_type(4))) function();
int __attribute__((ext_vector_type(4))) array[2];
static_assert(__is_same(decltype(function()), decltype(array[0] + 0)) && sizeof(array) == 32);
