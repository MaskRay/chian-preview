// Values of vectors and complex numbers from lists, statement expressions and ?:, in C and C++, against clang.
// RUN: clang -w %s -o %t.ref && %t.ref > %t.expected
// RUN: lamvil -w -fno-clang -verify %s -o %t.O0 && lamvil -w -fno-clang -verify -O2 %s -o %t.O2
// RUN: lamvil -w -fno-clang -verify -O2 -x c++ -std=c++20 %s -o %t.cxx
// RUN: %t.O0 | diff %t.expected - && %t.O2 | diff %t.expected - && %t.cxx | diff %t.expected -
#ifdef __cplusplus
extern "C"
#endif
int printf(const char *, ...);
typedef float f2 __attribute__((vector_size(8)));
typedef float f8 __attribute__((vector_size(32)));
typedef long l2 __attribute__((vector_size(16)));
typedef unsigned long u2 __attribute__((vector_size(16)));
struct Large { double d[9]; };
#define COMPLEX(c) printf("%g %g\n", (double)__real(c), (double)__imag(c))

// The value of a statement expression lives longer than its variables and temporaries.
static void statementExpressions(float a) {
  f2 v = ({ f2 w = (f2){9.5, 8}; w; }), n = -({ f2 w = (f2){1, a}; w += v; w; });
  f8 l = ({ f8 w = {1, 2, 3, 4, 5, 6, 7, a}; w * w; }) + 1;
  double d = ({ struct Large s = {{1, 2, 3}}; struct Large t = s; t.d[8] = a; t; }).d[8];
  printf("%g %g %g %g %g %g %g\n", v[0], v[1], n[0], n[1], l[0], l[7], d);
}

// The second one is the imaginary part, an extension of clang.
static _Complex double from_two = {1, 2};
static struct { int a; _Complex double c; int b; } in_struct = {1, {2, 3}, 4};
static _Complex int in_array[2] = {{1, 2}, {3}};
static void lists(double d) {
  _Complex double a = {d, 2}, b = {{d}, 3};
  COMPLEX(from_two); COMPLEX(in_struct.c); COMPLEX(in_array[0]); COMPLEX(in_array[1]); COMPLEX(a); COMPLEX(b);
  COMPLEX(((_Complex float){6, 7}));
  printf("%d\n", in_struct.b);
}

// Vectors of the same size, and numbers, get the type of the first vector.
static void conditions(int c, l2 a, u2 b, f2 v) {
  l2 mask = c ? a : a < 0;
  u2 other = (c ? b : a) / 2;
  f2 number = c ? v : 1.5f;
  printf("%ld %ld %lu %g\n", mask[0], mask[1], other[0], number[1]);
}

// A real number becomes a complex one.
static void complexConditions(int c, _Complex double z, _Complex float f, double d) {
  COMPLEX((c ? z : d)); COMPLEX((c ? 3 : z)); COMPLEX((c ? f : d)); COMPLEX((d ?: z));
  z += c ? d : z;
  COMPLEX(z);
  printf("%zu %zu\n", sizeof(c ? f : d), sizeof(c ? 1 : f));
}

// These have type int, also in C++.
static void comparisons(double a, float b) {
  printf("%zu %zu %zu\n", sizeof __builtin_isless(a, b), sizeof __builtin_isgreaterequal(b, b),
         sizeof __builtin_islessgreater(a, a));
  printf("%d %d\n", __builtin_isless(a, b) + 1, __builtin_isgreater(a, __builtin_nan("")));
}

int main() {
  statementExpressions(3);
  comparisons(1, 2);
  lists(5);
  conditions(0, (l2){-1, 2}, (u2){3, 4}, (f2){5, 6});
  conditions(1, (l2){-1, 2}, (u2){3, 4}, (f2){5, 6});
  complexConditions(0, 1 + 2.0i, 3 + 4.0if, 5);
  complexConditions(1, 1 + 2.0i, 3 + 4.0if, 0);
}
