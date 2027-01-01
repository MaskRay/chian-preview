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

// As kmalloc() of the Linux kernel: __builtin_return_address does not prevent inlining, and goes if it is not used.
// RUN: lamvil -fno-clang -w -O2 -emit-llvm -S %s -o - | FileCheck %s --check-prefix=INLINED
void *known(long size, void *caller), *other(long size);
static inline __attribute__((always_inline)) void *allocate(long size, int is_traced) {
  void *caller = __builtin_return_address(0);
  if (!__builtin_constant_p(size))
    missing();
  return is_traced ? known(size, caller) : other(size);
}
// INLINED-LABEL: @traced(
// INLINED:       [[CALLER:%.*]] = call ptr @llvm.returnaddress(i32 0)
// INLINED-NEXT:  call ptr @known(i64 40, ptr [[CALLER]])
void *traced(void) { return allocate(40, 1); }
// INLINED-LABEL: @untraced(
// INLINED-NOT:   returnaddress
// INLINED:       call ptr @other(i64 48)
void *untraced(void) { return allocate(48, 0); }
