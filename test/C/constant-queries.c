// The answer of __builtin_constant_p decides the branch that leads to the next one. Linux has assertions that need it.
// RUN: lamvil -fno-clang -verify -O2 -S %s -o - | FileCheck %s
typedef unsigned long Word;
Word slow(int, const Word *);
void fail(void);

static inline _Bool test_bit(int n, const Word *p) {
  return __builtin_constant_p((Word)p != 0) && (Word)p != 0 && __builtin_constant_p(*p) ? *p >> n & 1 : slow(n, p);
}

// CHECK-LABEL: {{^"?}}bits
// CHECK-NOT:   call
// CHECK:       ret
void bits(void) {
  Word map[1];
  map[0] = 0;
  if (!test_bit(7, map))
    map[0] |= 96;
  if (test_bit(5, map))
    map[0] |= 2;
  if (!__builtin_constant_p(map[0]) || map[0] != 98)
    fail();
}

// CHECK-LABEL: {{^"?}}unknown
// CHECK:       call "slow"
// CHECK:       {{call|jmp}} "fail"
void unknown(Word *map) {
  map[0] = slow(1, 0);
  if (test_bit(7, map))
    map[0] = 1;
  if (!__builtin_constant_p(map[0]))
    fail();
}
