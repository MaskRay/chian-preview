// popcnt and roundsd where the function may use them.
// RUN: lamvil -fno-clang -march=x86-64-v2 -O2 -S %s -o - | FileCheck %s --check-prefixes=CHECK,O2
// RUN: lamvil -fno-clang -march=x86-64-v2 -O0 -S %s -o - | FileCheck %s
// RUN: lamvil -fno-clang -O2 -S %s -o - | FileCheck %s --check-prefix=BASE --implicit-check-not=popcnt --implicit-check-not=rounds

// CHECK-LABEL: bits:
// CHECK:       popcnt
// O2-LABEL:    bits_of_bytes:
// O2:          movzx [[R:e..]], dil
// O2-NEXT:     popcnt eax, [[R]]
// O2-LABEL:    bits_in_memory:
// O2:          popcnt rax, qword ptr [rdi + 8]
int bits(unsigned x) { return __builtin_popcount(x); }
int bits_of_bytes(int x) { return __builtin_popcount((unsigned char)x); }
int bits_in_memory(unsigned long *x) { return __builtin_popcountl(x[1]); }

// Bit 3 raises no exception for an inexact result, which only rint() has to.
// CHECK-LABEL: round_up:
// CHECK:       roundsd xmm{{.*}}, 10
// CHECK-LABEL: round_down:
// CHECK:       roundss xmm{{.*}}, 9
// CHECK-LABEL: truncate:
// CHECK:       roundsd xmm{{.*}}, 11
// CHECK-LABEL: nearest_even:
// CHECK:       roundsd xmm{{.*}}, 8
// CHECK-LABEL: in_current_mode:
// CHECK:       roundsd xmm{{.*}}, 4
// CHECK-LABEL: without_exception:
// CHECK:       roundsd xmm{{.*}}, 12
double round_up(double x) { return __builtin_ceil(x); }
float round_down(float x) { return __builtin_floorf(x); }
double truncate(double x) { return __builtin_trunc(x); }
double nearest_even(double x) { return __builtin_roundeven(x); }
double in_current_mode(double x) { return __builtin_rint(x); }
double without_exception(double x) { return __builtin_nearbyint(x); }

// CHECK-LABEL: round_x87:
// CHECK:       {{(call|jmp)}} "floorl"
long double round_x87(long double x) { return __builtin_floorl(x); }

// BASE-LABEL: with_target:
// BASE:       roundsd
// BASE-NEXT:  popcnt
__attribute__((target("sse4.1,popcnt"))) double with_target(double x, int n) {
  return __builtin_floor(x) + __builtin_popcount(n);
}
