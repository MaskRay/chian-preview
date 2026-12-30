// ext_vector_type in C, against clang.
// RUN: clang -w %s -o %t.ref && %t.ref > %t.expected
// RUN: lamvil -w -fno-clang -verify %s -o %t.O0 && %t.O0 | diff %t.expected -
// RUN: lamvil -w -fno-clang -verify -O2 %s -o %t.O2 && %t.O2 | diff %t.expected -
int printf(const char *, ...);
typedef int int2 __attribute__((ext_vector_type(2)));
typedef int int4 __attribute__((ext_vector_type(4)));
typedef float float4 __attribute__((ext_vector_type(4)));
void show(int4 v) { printf("%d %d %d %d\n", v[0], v[1], v[2], v[3]); }
int4 global = 7;
int main(void) {
  long long big = 5; int2 a = (int2)big; printf("%d %d\n", a.x, a.y);
  int4 c = {1, -1, 0, 2}, y = {1, 2, 3, 4}, z = 6; show(c ? y : z), show(!c), show(c && y), show(c || 0), show(3), show(global), show(y.wzyx);
  float4 f = 2; f.y = 1; f = f * 1.5f; printf("%g %g\n", f.x, f.y); show(f > 2), show(y.xyxy); y.xz = 0, show(y), y.wx += 5, show(y); int2 t = y.yx = 3; printf("%d %d\n", t.x, t.y); show(y);
  y = 8, show(y);
}
