// __builtin_cpu_supports and __builtin_cpu_is against clang, which has the same variables of libgcc.
// RUN: rm -rf %t && mkdir %t && cd %t
// RUN: clang %s -o ref && ./ref > expected
// RUN: lamvil -fno-clang %s -o O0 && ./O0 | diff expected -
// RUN: lamvil -fno-clang -O2 -fPIC -shared %s -o run.so && lamvil -fno-clang -O2 -fPIE -pie %s -o O2 && ./O2 | diff expected -
// RUN: lamvil -fno-clang -O2 -c %s -o run.o && llvm-objdump -dr --no-show-raw-insn run.o | FileCheck %s
#include <stdio.h>
#if !__has_builtin(__builtin_cpu_init) || !__has_builtin(__builtin_cpu_supports) || !__has_builtin(__builtin_cpu_is)
#error
#endif
// CHECK-LABEL: <avx2>:
// CHECK:         R_X86_64_PC32 __cpu_model+
// CHECK:         retq
int avx2(void) { return __builtin_cpu_supports("avx2"); }
// CHECK-LABEL: <level>:
// CHECK:         R_X86_64_PC32 __cpu_features2+0x
int level(void) { return __builtin_cpu_supports("x86-64-v3"); }
#define S(x) printf("%s %d\n", x, __builtin_cpu_supports(x))
#define I(x) printf("%s %d\n", x, __builtin_cpu_is(x))
int main(void) {
  __builtin_cpu_init();
  printf("%d %d\n", avx2(), level());
  S("cmov"), S("sse4.2"), S("avx512f"), S("avx512vbmi2"), S("gfni"), S("vpclmulqdq"), S("sha"), S("xsaves"), S("x86-64"), S("avxvnni"), S("unknown");
  I("intel"), I("amd"), I("corei7"), I("amdfam19h"), I("alderlake"), I("znver4");
  if (__builtin_cpu_supports("popcnt"))
    puts("popcnt");
}
