// RUN: lamvil -fno-clang -O2 --target=arm64-apple-macosx15 -c %s -o %t.o && %aarch64-objdump --macho -d --no-show-raw-insn %t.o | FileCheck %s
// RUN: lamvil -fno-clang -O0 --target=arm64-apple-macosx15 -c %s -o %t.o && %aarch64-objdump --macho -d --no-show-raw-insn %t.o | FileCheck %s

// CHECK-LABEL: _up:
// CHECK:       frintp d
// CHECK-LABEL: _down:
// CHECK:       frintm s
// CHECK-LABEL: _toward_zero:
// CHECK:       frintz d
// CHECK-LABEL: _half_away_from_zero:
// CHECK:       frinta d
// CHECK-LABEL: _half_to_even:
// CHECK:       frintn s
// CHECK-LABEL: _in_current_mode:
// CHECK:       frintx d
// CHECK-LABEL: _without_exception:
// CHECK:       frinti s
double up(double x) { return __builtin_ceil(x); }
float down(float x) { return __builtin_floorf(x); }
double toward_zero(double x) { return __builtin_trunc(x); }
double half_away_from_zero(double x) { return __builtin_round(x); }
float half_to_even(float x) { return __builtin_roundevenf(x); }
double in_current_mode(double x) { return __builtin_rint(x); }
float without_exception(float x) { return __builtin_nearbyintf(x); }
