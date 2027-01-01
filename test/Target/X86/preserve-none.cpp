// Calls of preserve_none functions between code of lamvil and of clang, both ways.
// RUN: rm -rf %t && mkdir %t && cd %t
// RUN: clang++ -O1 -c -DCALLEE %s -o callee.o && clang++ -O1 -c %s -o caller.o
// RUN: lamvil++ -fno-clang -O0 -c -DCALLEE %s -o callee0.o && lamvil++ -fno-clang -O0 -c %s -o caller0.o
// RUN: lamvil++ -fno-clang -O2 -c -DCALLEE %s -o callee2.o -stats 2>&1 | FileCheck %s --check-prefix=STATS --implicit-check-not=select:
// RUN: lamvil++ -fno-clang -O2 -c %s -o caller2.o -stats 2>&1 | FileCheck %s --check-prefix=STATS --implicit-check-not=select:
// RUN: clang++ caller.o callee.o -o x && ./x > expected
// RUN: clang++ caller0.o callee.o -o x && ./x | diff expected - && clang++ caller.o callee0.o -o x && ./x | diff expected -
// RUN: clang++ caller2.o callee.o -o x && ./x | diff expected - && clang++ caller.o callee2.o -o x && ./x | diff expected -
// RUN: llvm-objdump -d --no-show-raw-insn callee2.o | FileCheck %s
// RUN: lamvil++ -fno-clang -O2 -S -emit-llvm -DCALLEE %s -o - | FileCheck %s --check-prefix=LLVM
// STATS: stats
#include <stdio.h>
#define PN __attribute__((preserve_none))
typedef unsigned long Word;
typedef unsigned __int128 Wide;
struct Pair {
  Word a, b;
};
struct Large {
  Word a[4];
};
typedef PN Word Handler(const char *code, Word accumulator, Word *stack);

PN Large mix(Word a, Pair b, double c, int d, Wide e, Large f, Word g);
// More arguments than there are registers.
PN Word many(Word, Word, Word, Word, Word, Word, Word, Word, Word, Word, Word, Word, Word, Word);
extern PN Word (*volatile pointer)(Word, Word, Word, Word, Word, Word, Word, Word, Word, Word, Word);
extern Handler *const handlers[3];
Word normal(Word a, Word b);
Word callPointer(Word a, Word b);

#ifdef CALLEE
PN Large mix(Word a, Pair b, double c, int d, Wide e, Large f, Word g) {
  if (d == 7)
    throw a + g;
  return {{a + b.a, b.b * Word(c), Word(e >> 64) + Word(e), f.a[3] - g}};
}
PN Word many(Word a, Word b, Word c, Word d, Word e, Word f, Word g, Word h, Word i, Word j, Word k, Word l, Word m,
             Word n) {
  return a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * f + 7 * g + 8 * h + 9 * i + 10 * j + 11 * k + 12 * l + 13 * m + 14 * n;
}
PN static Word eleven(Word a, Word b, Word c, Word d, Word e, Word f, Word g, Word h, Word i, Word j, Word k) {
  return a - b + c - d + e - f + g - h + i - j + k;
}
PN Word (*volatile pointer)(Word, Word, Word, Word, Word, Word, Word, Word, Word, Word, Word) = eleven;

// CHECK-LABEL: <add>:
// CHECK-NOT:   push
// CHECK:       jmpq *
// LLVM-LABEL:  define {{.*}}preserve_nonecc i64 @add(
// LLVM:        musttail call preserve_nonecc i64 %
extern "C" PN Word add(const char *code, Word accumulator, Word *stack) {
  accumulator += *stack++;
  [[clang::musttail]] return handlers[*code](code + 1, accumulator, stack);
}
PN static Word call(const char *code, Word accumulator, Word *stack) {
  accumulator = normal(accumulator, *stack);
  [[clang::musttail]] return handlers[*code](code + 1, accumulator, stack);
}
PN static Word stop(const char *, Word accumulator, Word *) { return accumulator; }
Handler *const handlers[3] = {add, call, stop};

int main(int argc, char **) {
  // These stay in registers that normal() has to keep.
  Word v = argc, w = v * 3, x = w ^ 5, y = x * 7;
  for (int i = 0; i != 3; ++i) {
    v += normal(w, x + i);
    w ^= v, x += y, y -= w;
  }
  Word stack[] = {1, 2, 3, 4};
  printf("%lu %lu %lu %lu %lu %lu\n", v, w, x, y, callPointer(v, w), handlers[0]("\0\1\0\2", 5, stack));
}
#else
Word normal(Word a, Word b) {
  const Word c = a * b, d = a ^ b, e = a - b, f = c * d, g = e * 31;
  Word sum = 0;
  for (int i = 5; i != 9; ++i) {
    try {
      const Large r = mix(a, {b, c}, 2.5, i, Wide(f) << 40, {{1, 2, 3, d}}, e);
      sum += r.a[0] + 3 * r.a[1] + 5 * r.a[2] + 7 * r.a[3];
    } catch (Word thrown) {
      sum ^= thrown * c;
    }
    sum += many(g, f, e, d, c, b, a, 1, 2, 3, 4, sum, i, e);
  }
  return sum + a + b + c + d + e + f + g;
}
Word callPointer(Word a, Word b) {
  const Word c = a * b, d = a ^ b, e = a - b, f = c * d, g = e * 31;
  Word sum = 0;
  // The arguments leave four registers for the address and for the values that live on.
  for (int i = 0; i != 3; ++i)
    sum += pointer(a & 1023, b, c ^ 5, d & 1023, e & 1023, f, g & 1023, a + 1, b + 1, c, d);
  return sum + a + b + c + d + e + f + g;
}
#endif
