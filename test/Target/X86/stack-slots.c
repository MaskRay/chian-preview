// Values of the direct generator that are never live at once share a slot.
// RUN: clang -w %s -o %t.ref && %t.ref > %t.expected
// RUN: lamvil -w -fno-clang -verify -O1 %s -o %t.O1 && %t.O1 | diff %t.expected -
// RUN: llvm-objdump -d --no-show-raw-insn %t.O1 | FileCheck %s
#include <setjmp.h>
#include <stdio.h>
__attribute__((noinline)) int next(int x) { return x * 7 + 3; }

// Each case has its own variables, and phis that exchange values.
#define CASE(n) \
  case n: { \
    int p = next(a + n), q = next(b), r = next(c); \
    for (int i = next(p) & 3; i >= 0; --i) { \
      int t = p; \
      p = q, q = r, r = t; \
      if (next(i) & 1) \
        p += next(n); \
    } \
    a = q, b = r, c = p; \
    break; \
  }
#define CASES(n) CASE(n) CASE(n + 1) CASE(n + 2) CASE(n + 3) CASE(n + 4) CASE(n + 5) CASE(n + 6) CASE(n + 7)
#define SWITCH(x) switch ((x) & 31) { CASES(0) CASES(8) CASES(16) CASES(24) }

// CHECK-LABEL: <run>:
// CHECK:       subq ${{0x[0-9a-f][0-9a-f]}}, %rsp
// CHECK-LABEL: <again>:
int run(int a, int b, int c) {
  for (int i = 0; i < 100; ++i)
    SWITCH(a ^ i)
  return a ^ b ^ c;
}

// What lives after setjmp keeps its slot until the function returns.
jmp_buf buffer;
int again(int a) {
  int b = next(a), c = next(b), kept = next(c), other = next(kept);
  if (setjmp(buffer))
    return kept + other;
  SWITCH(a)
  printf("%d\n", a ^ b ^ c);
  longjmp(buffer, 1);
}

// In one block, too.
int count;
__attribute__((noinline)) void back(void) {
  if (count++ < 2)
    longjmp(buffer, count);
}
__attribute__((noinline)) int repeat(int a) {
  int kept = next(a), sum = kept + setjmp(buffer);
  int p = next(sum), q = next(p), r = next(q);
  printf("%d\n", sum);
  back();
  return p + q + r;
}

int main(void) {
  printf("%d %d %d %d\n", run(1, 2, 3), run(-9, 4, 77), again(-1), again(6));
  printf("%d\n", repeat(5));
}
