// Values of vectors from statement expressions, in C and C++, against clang.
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
struct Large { double d[9]; };

// The value of a statement expression lives longer than its variables and temporaries.
static void statementExpressions(float a) {
  f2 v = ({ f2 w = (f2){9.5, 8}; w; }), n = -({ f2 w = (f2){1, a}; w += v; w; });
  f8 l = ({ f8 w = {1, 2, 3, 4, 5, 6, 7, a}; w * w; }) + 1;
  double d = ({ struct Large s = {{1, 2, 3}}; struct Large t = s; t.d[8] = a; t; }).d[8];
  printf("%g %g %g %g %g %g %g\n", v[0], v[1], n[0], n[1], l[0], l[7], d);
}

int main() {
  statementExpressions(3);
}
