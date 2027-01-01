// The blocks that share the end of another one do not depend on the numbers of symbols.
// RUN: lamvil -fno-clang --target=x86_64-linux-gnu -O2 -ffunction-sections -c %s -o %t.1 && lamvil -fno-clang --target=x86_64-linux-gnu -O2 -ffunction-sections -DFIRST -c %s -o %t.2
// RUN: llvm-objdump -dr -j .text.f - < %t.1 > %t.3 && llvm-objdump -dr -j .text.f - < %t.2 | diff %t.3 -
// RUN: FileCheck %s < %t.3
extern int a, b, c, d, e, g, h;
void use(int *);
#ifdef FIRST
int *first(int i) { return i == 0 ? &h : i == 1 ? &g : i == 2 ? &e : i == 3 ? &d : i == 4 ? &c : i == 5 ? &b : &a; }
#endif
// CHECK-COUNT-1: use
// CHECK-NOT:     use
void f(int x, int *p) {
  switch (x) {
  case 1: p[1] = 1; a = 1; p[20] = 3; use(p); break;
  case 20: p[2] = 1; b = 1; p[20] = 3; use(p); break;
  case 300: p[3] = 1; c = 1; p[20] = 3; use(p); break;
  case 4000: p[4] = 1; d = 1; p[20] = 3; use(p); break;
  case 60: p[5] = 1; e = 1; p[20] = 3; use(p); break;
  case 700: p[6] = 1; g = 1; p[20] = 3; use(p); break;
  case 8000: p[7] = 1; h = 1; p[20] = 3; use(p); break;
  case 50000: p[9] = 7; break;
  default: p[10] = 8; break;
  }
  p[0] = 0;
}
