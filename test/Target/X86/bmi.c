// lzcnt and the instructions of BMI and BMI2, and that -S names them.
// RUN: lamvil -fno-clang -verify -O2 -mlzcnt -mbmi -mbmi2 -S %s -o %t.s && FileCheck %s < %t.s
// RUN: lamvil -fno-clang -O2 -mlzcnt -mbmi -mbmi2 -c %s -o %t.1.o && clang -c %t.s -o %t.2.o
// RUN: llvm-objdump -d --no-addresses %t.1.o | grep -v nop | tail -n +3 > %t.expected && llvm-objdump -d --no-addresses %t.2.o | grep -v nop | tail -n +3 | diff %t.expected -

// CHECK-LABEL: shift_left:
// CHECK:       shlx rax, rdi, rsi
// CHECK-LABEL: shift_right:
// CHECK:       shrx eax, dword ptr [rdi + 4], esi
// CHECK-LABEL: shift_signed:
// CHECK:       sarx eax, edi, esi
// CHECK-LABEL: shift_back:
// CHECK:       neg esi
// CHECK-NEXT:  shlx eax, edi, esi
unsigned long shift_left(unsigned long x, int n) { return x << n; }
unsigned shift_right(unsigned *x, int n) { return x[1] >> n; }
int shift_signed(int x, unsigned char n) { return x >> (n & 31); }
unsigned shift_back(unsigned x, int n) { return x << (32 - n); }

// CHECK-LABEL: and_not:
// CHECK:       andn eax, edi, esi
// CHECK-LABEL: and_not_in_memory:
// CHECK:       andn rax, rdi, qword ptr [rsi]
// CHECK-LABEL: without_lowest:
// CHECK:       blsr rax, rdi
int and_not(int x, int y) { return ~x & y; }
long and_not_in_memory(long x, long *y) { return *y & ~x; }
unsigned long without_lowest(unsigned long x) { return x & (x - 1); }

// CHECK-LABEL: leading:
// CHECK:       lzcnt rax, rdi
// CHECK-LABEL: trailing:
// CHECK:       tzcnt eax, edi
// CHECK-LABEL: leading_of_16:
// CHECK:       lzcnt [[N:e..]], e
// CHECK-NEXT:  sub [[N]], 16
int leading(unsigned long x) { return __builtin_clzl(x); }
int trailing(unsigned x) { return __builtin_ctz(x); }
int leading_of_16(unsigned short x) { return __builtin_clzs(x); }
