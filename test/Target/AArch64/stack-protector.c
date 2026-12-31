// The guard value of macOS is a variable of the C library.
// RUN: lamvil -fno-clang -verify -O0 --target=arm64-apple-macosx15 -fstack-protector-strong -c %s -o %t.O0.o
// RUN: lamvil -fno-clang -verify -O2 --target=arm64-apple-macosx15 -fstack-protector-strong -c %s -o %t.O2.o
// RUN: llvm-nm -u %t.O0.o | FileCheck %s
// RUN: llvm-nm -u %t.O2.o | FileCheck %s
// Its headers see that some protector is on by default.
// RUN: echo __SSP__ | lamvil -fno-clang --target=arm64-apple-macosx15 -E -P -x c - | grep -x 1
// RUN: echo __SSP__ | lamvil -fno-clang --target=arm64-apple-macosx15 -fno-stack-protector -E -P -x c - | grep -x __SSP__
// CHECK:      ___stack_chk_fail
// CHECK-NEXT: ___stack_chk_guard
// CHECK-NEXT: _use
void use(void *);
int escapes(void) {
  int x;
  use(&x);
  return x;
}
