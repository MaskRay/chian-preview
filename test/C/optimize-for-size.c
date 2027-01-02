// -Os and -Oz: functions that are called more than once are inlined only if they are small, and loops are not vectorized.
// RUN: lamvil -fno-clang -O2 -S %s -o - | FileCheck %s --check-prefix=SPEED --implicit-check-not='call "mix"'
// RUN: lamvil -fno-clang -Os -S %s -o - | FileCheck %s --check-prefix=SIZE --implicit-check-not=xmm
// RUN: lamvil -fno-clang -O2 -Oz -S %s -o - | FileCheck %s --check-prefix=SIZE --implicit-check-not=xmm
static unsigned mix(unsigned a, unsigned b, unsigned c) {
  a -= c, a ^= c << 4 | c >> 28, c += b;
  b -= a, b ^= a << 6 | a >> 26, a += c;
  c -= b, c ^= b << 8 | b >> 24, b += a;
  a -= c, a ^= c << 16 | c >> 16, c += b;
  return a + b * c;
}
// SIZE-LABEL: two:
// SIZE-COUNT-2: call "mix"
// SIZE-NOT: call
unsigned two(unsigned a, unsigned b) { return mix(a, b, b) ^ mix(b, a, a); }
// SPEED-LABEL: sum:
// SPEED: paddd
int sum(int *p, int n) {
  int s = 0;
  for (int i = 0; i < n; i++)
    s += p[i];
  return s;
}
// A register is saved for a value that only a rare path needs behind a call: a push and a pop are shorter than a store
// and a reload.
// SIZE-LABEL: rare:
// SIZE:       push r
// SIZE-NOT:   ptr [rsp
// SIZE:       ret
int use(int, int);
int rare(int a, int b) {
  int c = use(a, b);
  if (__builtin_expect(c == 7, 0))
    c += use(b, c) * a;
  return c;
}
