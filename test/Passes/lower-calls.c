// RUN: lamvil -fno-clang -w -O2 -verify -c %s -o %t.o && llvm-nm -u %t.o | FileCheck %s --allow-empty --implicit-check-not=missing
// As BUILD_BUG_ON of the Linux kernel: __builtin_constant_p(x) is 0 in the end, and then the call is not reached.
void missing(void) __attribute__((error("wrong signs")));
#define SIGNS(x) (2 + (__builtin_constant_p((x) >= 0) && (x) >= 0))
long clamp(long x) {
  long low = -100, high = 100;
  if (!(SIGNS(x) & SIGNS(low) & SIGNS(high)))
    missing();
  return x < low ? low : x > high ? high : x;
}
