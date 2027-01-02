// The number of the highest bit is that of bsr.
// RUN: lamvil -fno-clang -verify -O2 -S %s -o - | FileCheck %s
// CHECK-LABEL: highest:
// CHECK:       bsr eax, edi
// CHECK-NEXT:  ret
// CHECK-LABEL: highest_of_64:
// CHECK:       bsr rax, rdi
// CHECK-NEXT:  ret
// CHECK-LABEL: highest_and_leading:
// CHECK:       bsr
// CHECK-NEXT:  xor {{.*}}, 31
int highest(unsigned x) { return 31 - __builtin_clz(x); }
int highest_of_64(unsigned long x) { return 63 ^ __builtin_clzl(x); }
int highest_and_leading(unsigned x) { return (31 - __builtin_clz(x)) * __builtin_clz(x); }
