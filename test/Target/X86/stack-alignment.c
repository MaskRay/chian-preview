// -mstack-alignment=8 with SSE, as for amdgpu in Linux: functions are entered with a stack pointer that is a multiple of
// 8 or of 16, so that aligned accesses need an aligned frame.
// RUN: lamvil -fno-clang -verify -O0 -mstack-alignment=8 %s -o %t.O0 && %t.O0
// RUN: lamvil -fno-clang -verify -O2 -mstack-alignment=8 %s -o %t.O2 && %t.O2
// RUN: lamvil -fno-clang -O2 -mstack-alignment=8 -S %s -o - | FileCheck %s
#include <stdarg.h>
#include <string.h>
typedef float V __attribute__((vector_size(16)));
#define NOINLINE __attribute__((noinline))
// The stack pointer of NAME_shifted differs by 8 from that of NAME when both are called from one place.
#define SHIFTED(name) __asm__(".text\n.globl " #name "_shifted\n" #name "_shifted: callq " #name "; ret")
int bad;
NOINLINE void opaque(void) { __asm__ volatile("" : : : "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7", "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13", "xmm14", "xmm15"); }
NOINLINE void aligned(void *p) { bad += ((unsigned long)p & 15) != 0; }
V keep(V a), keep_shifted(V a); SHIFTED(keep);
NOINLINE V keep(V a) { opaque(); return a; }
double sum(int n, ...), sum_shifted(int n, ...); SHIFTED(sum);
NOINLINE double sum(int n, ...) { va_list l; va_start(l, n); double s = 0; while (n--) s += va_arg(l, double); va_end(l); return s; }
float vectors(int n, ...), vectors_shifted(int n, ...); SHIFTED(vectors);
NOINLINE float vectors(int n, ...) { va_list l; va_start(l, n); float s = 0; while (n--) { V v = va_arg(l, V); s = s * 2 + v[1]; } va_end(l); return s; }
float object(float x), object_shifted(float x); SHIFTED(object);
NOINLINE float object(float x) { V v = {x, 2, 3, 4}; _Alignas(16) float a[4] = {x}; aligned(&v), aligned(a); opaque(); return v[0] + v[3] + a[0]; }
void copy(char *p, const char *q), copy_shifted(char *p, const char *q); SHIFTED(copy);
NOINLINE void copy(char *p, const char *q) { char t[72]; memcpy(t, q, 72); opaque(); memset(p, 3, 80); memcpy(p, t, 72); }
int dynamic(int n), dynamic_shifted(int n); SHIFTED(dynamic);
NOINLINE int dynamic(int n) { char *a = __builtin_alloca(n); aligned(a); a[n - 1] = 5; opaque(); return a[n - 1]; }
// The loop is vectorized and reads spilled vectors as operands.
#define PARAMETERS signed char *r, const short *a, const unsigned *b, const unsigned long *c
void widths(PARAMETERS), widths_shifted(PARAMETERS); SHIFTED(widths);
// CHECK-LABEL: widths:
// CHECK:       and rsp, -16
// CHECK:       andps xmm{{[0-9]+}}, xmmword ptr [rsp
NOINLINE void widths(signed char *restrict r, const short *restrict a, const unsigned *restrict b, const unsigned long *restrict c) {
  for (int i = 0; i < 96; i++)
    r[i] = (((((1 < a[i] ? 1 : a[i]) >> (b[i] & 31)) ^ 1) + 32) >> 7 | -5) & c[i];
}
#define CHECK(x) if (!(x)) return __LINE__;
int main(void) {
  V a = {1, 2, 3, 4};
  CHECK(keep(a)[2] == 3 && keep_shifted(a)[2] == 3);
  CHECK(sum(3, 1.5, 2.5, 3.0) == 7 && sum_shifted(3, 1.5, 2.5, 3.0) == 7);
  CHECK(vectors(3, a, a, a) == 14 && vectors_shifted(3, a, a, a) == 14);
  CHECK(object(5) == 14 && object_shifted(5) == 14);
  char q[80], p[80]; for (int i = 0; i < 80; i++) q[i] = i * 3;
  copy(p, q); CHECK(!memcmp(p, q, 72) && p[72] == 3); memset(p, 0, 80); copy_shifted(p, q); CHECK(!memcmp(p, q, 72) && p[72] == 3);
  CHECK(dynamic(9) == 5 && dynamic_shifted(9) == 5);
  signed char r[96], t[96]; short x[96]; unsigned y[96]; unsigned long z[96];
  for (int i = 0; i < 96; i++) x[i] = y[i] = z[i] = i;
  widths(r, x, y, z), widths_shifted(t, x, y, z); CHECK(!memcmp(r, t, 96) && r[7] == 3 && r[95] == 91);
  return bad;
}
