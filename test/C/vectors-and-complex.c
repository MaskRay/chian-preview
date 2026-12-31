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
typedef long double L2 __attribute__((vector_size(32)));
typedef __int128 Q2 __attribute__((vector_size(32)));
struct Large { double d[9]; };
#define COMPLEX(c) printf("%g %g\n", (double)__real(c), (double)__imag(c))

// The value of a statement expression lives longer than its variables and temporaries.
static void statementExpressions(float a) {
  f2 v = ({ f2 w = (f2){9.5, 8}; w; }), n = -({ f2 w = (f2){1, a}; w += v; w; });
  f8 l = ({ f8 w = {1, 2, 3, 4, 5, 6, 7, a}; w * w; }) + 1;
  double d = ({ struct Large s = {{1, 2, 3}}; struct Large t = s; t.d[8] = a; t; }).d[8];
  printf("%g %g %g %g %g %g %g\n", v[0], v[1], n[0], n[1], l[0], l[7], d);
}

// A number of the type of the elements is not promoted; a constant can be a variable.
static int num_calls;
static short next(void) { return ++num_calls; }
static void numbers(unsigned char c, char d, float f) {
  typedef unsigned char u16 __attribute__((vector_size(16)));
  typedef short s8 __attribute__((vector_size(16)));
  const int three = 3;
  const double half = 0.5;
  u16 u = {250, 1};
  s8 s = {-300, 5, 7};
  f2 v = {1, 2};
  u += c, u *= three;
  s -= next(), s <<= next(), s |= d, u <<= num_calls;
  v *= f, v += half;
  printf("%d %d %d %d %d %d %d %g %g\n", u[0], u[1], u[15], s[0], s[1], s[2], num_calls, v[0], v[1]);
}

// The second one is the imaginary part, an extension of clang.
static _Complex double from_two = {1, 2};
static struct { int a; _Complex double c; int b; } in_struct = {1, {2, 3}, 4};
static _Complex int in_array[2] = {{1, 2}, {3}};
static l2 vector_in_braces = {(l2){1, 2}};
static struct { l2 v; } deeper = {{(l2){3, 4}}};
static void lists(double d) {
  l2 v = {5, 6}, w = {v}, x = (l2){(l2){7, 8}};
  printf("%ld %ld %ld %ld\n", vector_in_braces[1], deeper.v[1], w[1], x[1]);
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

// Elements for which the IR has no vectors, also of variables that nothing reads.
static void largeElements(int c, long double a) {
  L2 unused, v = {a, 2}, w = c ? v + v : -v;
  Q2 q = {c, 9}, r = ({ Q2 x = q; x[0] = x[1] * 3; x; }) - q;
  w[0] /= 4;
  printf("%zu %Lg %Lg %d %d\n", sizeof unused, w[0], w[1], (int)r[0], (int)r[1]);
}

// A number as large as the vector has its bits, but a shift has it in every element.
typedef signed char C4 __attribute__((vector_size(4)));
typedef float F1 __attribute__((vector_size(4)));
static void numbersOfTheSize(int s, C4 v, F1 f) {
  C4 a = v + s, b = s - v, c = s << v, d = v == s;
  f += s;
  printf("%d %d %d %d, %d %d, %d %d, %d %d, %d\n", a[0], a[1], a[2], a[3], b[0], b[1], c[0], c[1], d[0], d[1], f[0] == 1);
}

int main() {
  numbersOfTheSize(0x01000203, (C4){3, 2, 1, 4}, (F1){1});
  numbers(9, 64, 1.5f);
  statementExpressions(3);
  largeElements(0, 1.5L);
  largeElements(1, 1.5L);
  comparisons(1, 2);
  lists(5);
  conditions(0, (l2){-1, 2}, (u2){3, 4}, (f2){5, 6});
  conditions(1, (l2){-1, 2}, (u2){3, 4}, (f2){5, 6});
  complexConditions(0, 1 + 2.0i, 3 + 4.0if, 5);
  complexConditions(1, 1 + 2.0i, 3 + 4.0if, 0);
}
